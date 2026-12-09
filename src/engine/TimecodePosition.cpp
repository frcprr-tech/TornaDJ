// TornaDJ — DVS en modo absoluto
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TimecodePosition.h"

namespace torna
{
const std::vector<TimecodeFormat>& timecodeFormats()
{
    static const std::vector<TimecodeFormat> f {
        { "serato_2a",      "Serato CV02, cara A",            1000, 20, 0x59017,  0x361e4,  712000,  707000 },
        { "serato_2b",      "Serato CV02, cara B",            1000, 20, 0x8f3c6,  0x4f0d8,  922000,  917000 },
        { "serato_cd",      "Serato CD",                      1000, 20, 0xd8b40,  0x34d54,  950000,  940000 },
        { "traktor_a",      "Traktor Scratch, cara A",        2000, 23, 0x134503, 0x041040, 1500000, 1480000 },
        { "traktor_b",      "Traktor Scratch, cara B",        2000, 23, 0x32066c, 0x041040, 2110000, 2090000 },
        { "mixvibes_v2",    "MixVibes V2",                    1300, 20, 0x22c90,  0x00008,  950000,  923000 },
        { "mixvibes_7inch", "MixVibes 7 pulgadas",            1300, 20, 0x22c90,  0x00008,  312000,  310000 } };
    return f;
}

int timecodeFormatIndex (const juce::String& id)
{
    const auto& f = timecodeFormats();
    for (size_t i = 0; i < f.size(); ++i) if (id == f[i].id) return (int) i;
    return -1;
}

static juce::uint32 parity (juce::uint32 x) { x ^= x >> 16; x ^= x >> 8; x ^= x >> 4; x ^= x >> 2; x ^= x >> 1; return x & 1u; }

juce::uint32 timecodeFwd (juce::uint32 code, const TimecodeFormat& f)
{
    // los bits nuevos entran por el más significativo
    const juce::uint32 l = parity (code & (f.taps | 1u));
    return (code >> 1) | (l << (f.bits - 1));
}

juce::uint32 timecodeRev (juce::uint32 code, const TimecodeFormat& f)
{
    const juce::uint32 mask = (1u << f.bits) - 1u;
    const juce::uint32 l = parity (code & ((f.taps >> 1) | (1u << (f.bits - 1))));
    return ((code << 1) & mask) | l;
}

std::unique_ptr<TimecodeLut> TimecodeLut::build (int format)
{
    const auto& all = timecodeFormats();
    if (format < 0 || format >= (int) all.size()) return {};
    const auto& f = all[(size_t) format];
    auto t = std::make_unique<TimecodeLut>();
    t->format = format;
    t->table.assign ((size_t) 1 << f.bits, -1);
    juce::uint32 c = f.seed;
    for (int n = 0; n < f.length; ++n)
    {
        if (t->table[c] >= 0) ++t->collisions;
        t->table[c] = n;
        c = timecodeFwd (c, f);
    }
    return t;
}

void TimecodePosition::reset()
{
    for (int i = 0; i < 4; ++i) { v[(size_t) i] = {}; v[(size_t) i].swap = (i & 1) != 0; v[(size_t) i].polarity = (i & 2) != 0; }
    best = -1; hpPrevL = hpPrevR = hpL = hpR = 0;
}

double TimecodePosition::process (const float* L, const float* R, int n, double sr, bool forwards, const TimecodeLut* lut, float speedFactor)
{
    if (lut == nullptr || L == nullptr || R == nullptr) return -1.0;
    if (! v[0].init && ! v[1].init) reset();
    const auto& f = timecodeFormats()[(size_t) lut->format];
    const juce::uint32 mask = (1u << f.bits) - 1u;
    const float hpA = std::exp (-2.0f * kPi * 20.0f / (float) sr);
    for (int i = 0; i < n; ++i)
    {
        const float l = hpA * (hpL + L[i] - hpPrevL); hpPrevL = L[i]; hpL = l;
        const float r = hpA * (hpR + R[i] - hpPrevR); hpPrevR = R[i]; hpR = r;
        for (auto& x : v)
        {
            const float prim = x.swap ? r : l, sec = x.swap ? l : r;
            x.sinceBit += 1.0;
            const bool pos = sec > 0.0f;
            if (! x.init) { x.secPositive = pos; x.init = true; continue; }
            if (pos == x.secPositive) continue;
            x.secPositive = pos;
            // la otra señal cruza por cero: la principal está en su pico; se lee un bit por ciclo
            if ((prim > 0.0f) != ! x.polarity) continue;
            const float m = std::abs (prim);
            const juce::uint32 b = m > x.ref ? 1u : 0u;
            if (forwards)
            {
                x.timecode = timecodeFwd (x.timecode, f);
                x.bitstream = (x.bitstream >> 1) | (b << (f.bits - 1));
            }
            else
            {
                x.timecode = timecodeRev (x.timecode, f);
                x.bitstream = ((x.bitstream << 1) & mask) | b;
            }
            if (x.timecode == x.bitstream) ++x.valid;
            else { x.timecode = x.bitstream; x.valid = 0; }
            x.ref += (m - x.ref) / 128.0f;      // nivel de referencia: media de los picos
            x.sinceBit = 0;
        }
    }
    best = 0;
    for (int k = 1; k < 4; ++k) if (v[(size_t) k].valid > v[(size_t) best].valid) best = k;
    const auto& x = v[(size_t) best];
    if (x.valid <= 24) return -1.0;
    int cyc = lut->lookup (x.bitstream);
    if (cyc >= 0 && ! forwards) cyc -= f.bits - 1;   // hacia atrás, el número reconocido empieza bits-1 ciclos más adelante
    if (cyc < 0 || cyc > f.safe) return -1.0;
    // posición del último bit + lo que ha girado desde entonces
    const double cps = f.resolution * (double) speedFactor;
    const double sinceSec = x.sinceBit / sr;
    return cyc / cps + (forwards ? sinceSec : -sinceSec);
}
} // namespace torna
