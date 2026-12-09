// TornaDJ — estructura de las canciones por frases
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Structure.h"

namespace torna::structure
{
juce::String name (int k)
{
    static const char* n[] = { "Intro", "Estrofa", "Subida", "Coro", "Puente", "Outro" };
    return juce::String::fromUTF8 (n[juce::jlimit (0, (int) Section::Count - 1, k)]);
}

juce::String encode (const std::vector<Section>& v)
{
    juce::StringArray a;
    for (auto& s : v) a.add (juce::String (s.start, 2) + ":" + juce::String (s.end, 2) + ":" + juce::String (s.kind));
    return a.joinIntoString (",");
}

std::vector<Section> decode (const juce::String& t)
{
    std::vector<Section> v;
    for (auto& item : juce::StringArray::fromTokens (t, ",", ""))
    {
        auto p = juce::StringArray::fromTokens (item, ":", "");
        if (p.size() == 3) v.push_back ({ p[0].getDoubleValue(), p[1].getDoubleValue(), juce::jlimit (0, (int) Section::Count - 1, p[2].getIntValue()) });
    }
    return v;
}

double nextDownbeat (double bpm, double firstBeat, double t)
{
    if (bpm <= 0) return t;
    const double bar = 4.0 * 60.0 / bpm;
    const double k = std::ceil ((t - firstBeat) / bar - 1.0e-6);
    return firstBeat + juce::jmax (0.0, k) * bar;
}

std::vector<Section> detect (const float* x, int64_t n, double sr, double bpm, double firstBeat)
{
    std::vector<Section> out;
    if (bpm < 50 || bpm > 250 || n <= 0 || sr <= 0) return out;
    const double bar = 4.0 * 60.0 / bpm;
    const double dur = (double) n / sr;
    if (dur < bar * 16) return out;
    // 1) volumen, graves y agudos por compás
    struct Bar { float rms = 0, low = 0, high = 0; };
    std::vector<Bar> bars;
    float lp = 0, prev = 0;
    const float aLow = 1.0f - std::exp (-2.0f * kPi * 150.0f / (float) sr);
    double t0 = std::fmod (firstBeat, bar);
    if (t0 < 0) t0 += bar;
    for (double t = t0; t + bar <= dur; t += bar)
    {
        const int64_t a = (int64_t) (t * sr), b = juce::jmin (n, (int64_t) ((t + bar) * sr));
        double s = 0, sl = 0, sh = 0;
        for (int64_t i = a; i < b; ++i)
        {
            const float v = x[i];
            lp += (v - lp) * aLow;
            const float hi = v - prev; prev = v;
            s += v * v; sl += lp * lp; sh += hi * hi;
        }
        const double m = (double) juce::jmax<int64_t> (1, b - a);
        bars.push_back ({ (float) std::sqrt (s / m), (float) std::sqrt (sl / m), (float) std::sqrt (sh / m) });
    }
    const int nb = (int) bars.size();
    if (nb < 16) return out;
    // 2) frases de 8 compases: nivel medio
    const int phraseBars = 8;
    const int np = (nb + phraseBars - 1) / phraseBars;
    std::vector<float> level ((size_t) np), lows ((size_t) np);
    for (int p = 0; p < np; ++p)
    {
        double s = 0, l = 0; int k = 0;
        for (int b = p * phraseBars; b < juce::jmin (nb, (p + 1) * phraseBars); ++b) { s += bars[(size_t) b].rms; l += bars[(size_t) b].low; ++k; }
        level[(size_t) p] = (float) (20.0 * std::log10 (1.0e-6 + s / juce::jmax (1, k)));
        lows[(size_t) p] = (float) (20.0 * std::log10 (1.0e-6 + l / juce::jmax (1, k)));
    }
    // rango robusto (percentiles 10-90): el silencio del final o un golpe suelto no lo deforman
    auto sorted = level; std::sort (sorted.begin(), sorted.end());
    const float lo = sorted[(size_t) ((sorted.size() - 1) * 10 / 100)], hi = sorted[(size_t) ((sorted.size() - 1) * 90 / 100)];
    const float span = juce::jmax (3.0f, hi - lo);
    const float lowMax = *std::max_element (lows.begin(), lows.end());
    auto norm = [&] (int p) { return (level[(size_t) p] - lo) / span; };
    // 3) se agrupan frases vecinas parecidas (diferencia menor que 1/4 del rango)
    std::vector<std::pair<int, int>> groups;   // [primera frase, última+1)
    int gs = 0;
    for (int p = 1; p <= np; ++p)
    {
        bool cut = p == np;
        if (! cut)
        {
            double mean = 0; for (int q = gs; q < p; ++q) mean += norm (q); mean /= (p - gs);
            cut = std::abs (norm (p) - mean) > 0.3 || (lows[(size_t) p] < lowMax - 9.0f) != (lows[(size_t) (p - 1)] < lowMax - 9.0f);
        }
        if (cut) { groups.push_back ({ gs, p }); gs = p; }
    }
    // 4) nombres
    const double barT0 = t0;
    for (size_t g = 0; g < groups.size(); ++g)
    {
        const auto [a, b] = groups[g];
        double m = 0; for (int q = a; q < b; ++q) m += juce::jlimit (-0.5f, 1.5f, norm (q)); m /= (b - a);
        const bool noBass = lows[(size_t) a] < lowMax - 9.0f;
        Section s;
        s.start = g == 0 ? 0.0 : barT0 + a * phraseBars * bar;
        s.end = g + 1 == groups.size() ? dur : barT0 + b * phraseBars * bar;
        if (g == 0 && m < 0.6) s.kind = Section::Intro;
        else if (g + 1 == groups.size() && m < 0.75) s.kind = Section::Outro;
        else if (m >= 0.72) s.kind = Section::Chorus;
        else if (noBass || m < 0.35) s.kind = Section::Break;
        else s.kind = Section::Verse;
        out.push_back (s);
    }
    // una parte media justo antes de un coro, y más corta, es la subida
    for (size_t i = 0; i + 1 < out.size(); ++i)
        if (out[i + 1].kind == Section::Chorus && (out[i].kind == Section::Verse || out[i].kind == Section::Break)
            && out[i].end - out[i].start <= bar * phraseBars * 1.01 && i > 0)
            out[i].kind = Section::Build;
    return out;
}

double phraseMixStart (const std::vector<Section>& s, double bpm, double firstBeat, double endAt, double fade)
{
    if (bpm <= 0) return -1;
    const double phrase = 32.0 * 60.0 / bpm;           // 8 compases
    const double latest = endAt - fade;
    // el outro, si deja sitio para la mezcla y no está demasiado lejos del final
    for (auto& sec : s)
        if (sec.kind == Section::Outro && sec.start <= latest && sec.start >= latest - 2.0 * phrase) return sec.start;
    // el último cambio de frase que permite terminar antes del final
    const double k = std::floor ((latest - firstBeat) / phrase);
    const double t = firstBeat + k * phrase;
    return t > 0 && t >= latest - phrase ? t : -1;
}
} // namespace torna::structure
