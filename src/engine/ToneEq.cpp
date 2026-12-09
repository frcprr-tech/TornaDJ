// TornaDJ — ecualización por curvas (ver ToneEq.h)
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ToneEq.h"
#include <juce_dsp/juce_dsp.h>
#include <algorithm>
#include <complex>
#include <numeric>
#include <vector>

namespace torna::tone
{
namespace
{
constexpr double kQ = 1.41;

struct Coefs { double b0, b1, b2, a1, a2; };

Coefs peaking (double fs, double f0, double db)
{
    const double A = std::pow (10.0, db / 40.0);
    const double w0 = 2.0 * juce::MathConstants<double>::pi * juce::jmin (f0, fs * 0.45) / fs;
    const double alpha = std::sin (w0) / (2.0 * kQ);
    const double c = std::cos (w0);
    const double a0 = 1.0 + alpha / A;
    return { (1.0 + alpha * A) / a0, (-2.0 * c) / a0, (1.0 - alpha * A) / a0, (-2.0 * c) / a0, (1.0 - alpha / A) / a0 };
}

double magDb (const Coefs& k, double fs, double hz)
{
    const double w = 2.0 * juce::MathConstants<double>::pi * hz / fs;
    const std::complex<double> z1 = std::polar (1.0, -w), z2 = std::polar (1.0, -2.0 * w);
    const auto num = k.b0 + k.b1 * z1 + k.b2 * z2;
    const auto den = 1.0 + k.a1 * z1 + k.a2 * z2;
    return 20.0 * std::log10 (std::abs (num / den) + 1e-12);
}

/** Interacción entre bandas: cuánto sube la banda i al subir 1 dB la j. Se invierte para que la curva
    resultante pase de verdad por los valores pedidos en cada centro (las bandas vecinas se solapan). */
struct Interaction
{
    double inv[kBands][kBands] {};
    Interaction()
    {
        double m[kBands][kBands * 2] {};
        const double fs = 48000.0;
        for (int j = 0; j < kBands; ++j)
        {
            const auto k = peaking (fs, kCentres[j], 6.0);
            for (int i = 0; i < kBands; ++i) m[i][j] = magDb (k, fs, kCentres[i]) / 6.0;
        }
        for (int i = 0; i < kBands; ++i) m[i][kBands + i] = 1.0;
        // Gauss-Jordan con pivote parcial
        for (int c = 0; c < kBands; ++c)
        {
            int p = c;
            for (int r = c + 1; r < kBands; ++r) if (std::abs (m[r][c]) > std::abs (m[p][c])) p = r;
            if (p != c) for (int k = 0; k < kBands * 2; ++k) std::swap (m[p][k], m[c][k]);
            const double d = m[c][c];
            for (int k = 0; k < kBands * 2; ++k) m[c][k] /= d;
            for (int r = 0; r < kBands; ++r)
            {
                if (r == c) continue;
                const double f = m[r][c];
                for (int k = 0; k < kBands * 2; ++k) m[r][k] -= f * m[c][k];
            }
        }
        for (int i = 0; i < kBands; ++i) for (int j = 0; j < kBands; ++j) inv[i][j] = m[i][kBands + j];
    }
};
const Interaction& interaction() { static const Interaction t; return t; }
} // namespace

juce::String bandName (int i)
{
    const float f = kCentres[juce::jlimit (0, kBands - 1, i)];
    return f >= 1000.0f ? juce::String ((int) (f / 1000.0f)) + "k" : juce::String (juce::roundToInt (f));
}

bool measureBands (const juce::AudioBuffer<float>& audio, double sr, Bands& out)
{
    out.fill (0.0f);
    const int n = audio.getNumSamples(), chans = audio.getNumChannels();
    constexpr int order = 13, N = 1 << order;
    if (chans <= 0 || n < N * 4 || sr < 8000) return false;
    const float* a = audio.getReadPointer (0);
    const float* b = audio.getReadPointer (chans > 1 ? 1 : 0);
    // nivel de cada ventana: solo cuentan las partes con música (no los silencios ni los fundidos)
    const int frames = n / N;
    std::vector<double> lev ((size_t) frames, 0.0);
    for (int f = 0; f < frames; ++f)
    {
        double s = 0;
        for (int i = f * N, e = i + N; i < e; ++i) { const double x = 0.5 * (a[i] + b[i]); s += x * x; }
        lev[(size_t) f] = 10.0 * std::log10 (s / N + 1e-20);
    }
    auto sorted = lev;
    std::sort (sorted.begin(), sorted.end());
    const double loud = sorted[(size_t) (sorted.size() * 9 / 10)];   // percentil 90
    juce::dsp::FFT fft (order);
    std::vector<float> buf ((size_t) N * 2);
    std::vector<double> acc ((size_t) N / 2, 0.0);
    std::vector<float> win ((size_t) N);
    for (int i = 0; i < N; ++i) win[(size_t) i] = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * i / (N - 1));
    int used = 0;
    const int step = juce::jmax (1, frames / 120);   // como mucho ~120 ventanas: rápido y suficiente
    for (int f = 0; f < frames; f += step)
    {
        if (lev[(size_t) f] < loud - 18.0 || lev[(size_t) f] < -70.0) continue;
        for (int i = 0; i < N; ++i) buf[(size_t) i] = 0.5f * (a[f * N + i] + b[f * N + i]) * win[(size_t) i];
        std::fill (buf.begin() + N, buf.end(), 0.0f);
        fft.performFrequencyOnlyForwardTransform (buf.data());
        for (int k = 1; k < N / 2; ++k) acc[(size_t) k] += (double) buf[(size_t) k] * buf[(size_t) k];
        ++used;
    }
    if (used < 3) return false;
    const double binHz = sr / N;
    double ref = 0;
    for (int i = 0; i < kBands; ++i)
    {
        const double lo = kCentres[i] / std::sqrt (2.0), hi = juce::jmin (kCentres[i] * std::sqrt (2.0), sr / 2.0 - binHz);
        double s = 0;
        for (int k = juce::jmax (1, (int) std::ceil (lo / binHz)); k <= (int) (hi / binHz) && k < N / 2; ++k) s += acc[(size_t) k];
        out[(size_t) i] = (float) (10.0 * std::log10 (s / used + 1e-20));
    }
    for (int i = 3; i <= 7; ++i) ref += out[(size_t) i];
    ref /= 5.0;
    for (auto& v : out) v = (float) juce::jlimit (-60.0, 30.0, v - ref);
    return true;
}

Bands correction (const Bands& song, const Bands& target, const Bands& offset, const Settings& s)
{
    Bands want {};
    for (int i = 0; i < kBands; ++i)
    {
        double d = (double) target[(size_t) i] + offset[(size_t) i] - song[(size_t) i];
        // zona muerta: lo que ya está cerca se deja como está (respeta el carácter de la canción)
        if (std::abs (d) <= s.deadzoneDb) d = 0;
        else d -= std::copysign ((double) s.deadzoneDb, d);
        // la banda de 16 kHz y la de 31 Hz se corrigen con más cuidado (ruido de cinta, retumbe)
        const double edge = (i == 0 || i == kBands - 1) ? 0.6 : 1.0;
        const double oct = std::log2 (kCentres[i] / 1000.0);
        want[(size_t) i] = (float) (d * s.strength * edge + s.tiltDb * oct / 4.0);
    }
    // suavizado entre bandas vecinas (sin picos estrechos)
    Bands sm {};
    for (int i = 0; i < kBands; ++i)
    {
        const float l = want[(size_t) juce::jmax (0, i - 1)], r = want[(size_t) juce::jmin (kBands - 1, i + 1)];
        sm[(size_t) i] = 0.25f * l + 0.5f * want[(size_t) i] + 0.25f * r;
    }
    for (auto& v : sm) v = juce::jlimit (-s.limitDb, s.limitDb, v);
    return sm;
}

Bands average (const std::vector<Bands>& v)
{
    Bands o {};
    if (v.empty()) return o;
    for (const auto& b : v) for (int i = 0; i < kBands; ++i) o[(size_t) i] += b[(size_t) i];
    for (auto& x : o) x /= (float) v.size();
    return o;
}

float responseDb (const Bands& g, float hz, double fs)
{
    const auto& it = interaction();
    double sum = 0;
    for (int j = 0; j < kBands; ++j)
    {
        double gj = 0;
        for (int i = 0; i < kBands; ++i) gj += it.inv[j][i] * g[(size_t) i];
        if (std::abs (gj) < 1e-4) continue;
        sum += magDb (peaking (fs, kCentres[j], gj), fs, hz);
    }
    return (float) sum;
}

// ------------------------------------------------------------------------------------------------- GraphicEq
void GraphicEq::prepare (double s) { sr = s; designed = false; reset(); }
void GraphicEq::reset() { for (auto& q : f) q.zl1 = q.zl2 = q.zr1 = q.zr2 = 0; current.fill (0); designed = false; }
bool GraphicEq::isFlat() const
{
    for (int i = 0; i < kBands; ++i) if (std::abs (current[(size_t) i]) > 0.01f || std::abs (target[(size_t) i]) > 0.01f) return false;
    return true;
}

void GraphicEq::design()
{
    const auto& it = interaction();
    for (int j = 0; j < kBands; ++j)
    {
        double gj = 0;
        for (int i = 0; i < kBands; ++i) gj += it.inv[j][i] * current[(size_t) i];
        gj = juce::jlimit (-12.0, 12.0, gj);
        const auto k = peaking (sr, kCentres[j], gj);
        auto& q = f[(size_t) j];
        q.b0 = (float) k.b0; q.b1 = (float) k.b1; q.b2 = (float) k.b2; q.a1 = (float) k.a1; q.a2 = (float) k.a2;
    }
    designed = true;
}

void GraphicEq::process (float* L, float* R, int n)
{
    if (isFlat()) return;
    for (int start = 0; start < n; start += 32)
    {
        const int m = juce::jmin (32, n - start);
        bool moved = ! designed;
        for (int i = 0; i < kBands; ++i)
        {
            float& c = current[(size_t) i];
            const float t = target[(size_t) i];
            if (std::abs (t - c) > 1e-3f)
            {
                // ~0,4 s para un cambio de 4 dB: sin clics ni «bombeo»
                const float stepDb = (float) (320.0 / sr);
                c += juce::jlimit (-stepDb, stepDb, t - c);
                moved = true;
            }
        }
        if (moved) design();
        for (auto& q : f)
        {
            float* l = L + start; float* r = R + start;
            for (int i = 0; i < m; ++i)
            {
                const float xl = l[i];
                const float yl = q.b0 * xl + q.zl1;
                q.zl1 = q.b1 * xl - q.a1 * yl + q.zl2;
                q.zl2 = q.b2 * xl - q.a2 * yl;
                l[i] = yl;
                const float xr = r[i];
                const float yr = q.b0 * xr + q.zr1;
                q.zr1 = q.b1 * xr - q.a1 * yr + q.zr2;
                q.zr2 = q.b2 * xr - q.a2 * yr;
                r[i] = yr;
            }
        }
    }
    // evitar números desnormales cuando la música se calla
    for (auto& q : f)
    {
        for (float* z : { &q.zl1, &q.zl2, &q.zr1, &q.zr2 }) if (std::abs (*z) < 1e-20f) *z = 0;
    }
}

void GraphicEq::processBuffer (juce::AudioBuffer<float>& b)
{
    current = target;
    design();
    float* L = b.getWritePointer (0);
    float* R = b.getWritePointer (b.getNumChannels() > 1 ? 1 : 0);
    if (b.getNumChannels() > 1) process (L, R, b.getNumSamples());
    else
    {
        std::vector<float> tmp ((size_t) b.getNumSamples());
        process (L, tmp.data(), b.getNumSamples());
    }
}

// ------------------------------------------------------------------------------------------- pico real
namespace
{
/** Filtro de interpolación ×4 (48 coeficientes, 12 por fase), como el de la norma ITU-R BS.1770-4. */
struct Interp
{
    float h[4][12] {};
    Interp()
    {
        // fase p: valor en i + p/4 a partir de x[i-5] … x[i+6] (sinc con ventana de Blackman de ±6 muestras)
        const double pi = juce::MathConstants<double>::pi;
        for (int p = 0; p < 4; ++p)
        {
            double sum = 0;
            for (int kk = 0; kk < 12; ++kk)
            {
                const double u = p / 4.0 - (double) (kk - 5);
                const double sinc = std::abs (u) < 1e-9 ? 1.0 : std::sin (pi * u) / (pi * u);
                const double w = std::abs (u) >= 6.0 ? 0.0 : 0.42 + 0.5 * std::cos (pi * u / 6.0) + 0.08 * std::cos (2.0 * pi * u / 6.0);
                h[p][kk] = (float) (sinc * w);
                sum += h[p][kk];
            }
            for (float& v : h[p]) v = (float) (v / sum);
        }
    }
};
const Interp& interp() { static const Interp i; return i; }

/** Pico (lineal) de cada muestra contando los picos entre ella y la siguiente. */
void peakEnvelope (const float* x, int n, std::vector<float>& env)
{
    const auto& ip = interp();
    for (int i = 0; i < n; ++i)
    {
        float pk = std::abs (x[i]);
        if (i >= 5 && i + 6 < n)
            for (int p = 1; p < 4; ++p)
            {
                float s = 0;
                for (int k = 0; k < 12; ++k) s += ip.h[p][k] * x[i - 5 + k];
                pk = std::max (pk, std::abs (s));
            }
        env[(size_t) i] = std::max (env[(size_t) i], pk);
    }
}
} // namespace

float truePeakDb (const juce::AudioBuffer<float>& b, double)
{
    const int n = b.getNumSamples();
    std::vector<float> env ((size_t) n, 0.0f);
    for (int c = 0; c < b.getNumChannels(); ++c) peakEnvelope (b.getReadPointer (c), n, env);
    const float pk = env.empty() ? 0.0f : *std::max_element (env.begin(), env.end());
    return 20.0f * std::log10 (pk + 1e-9f);
}

void truePeakLimit (juce::AudioBuffer<float>& b, double sr, float ceilingDb)
{
    const int n = b.getNumSamples();
    if (n == 0) return;
    const float ceil = juce::Decibels::decibelsToGain (ceilingDb);
    for (int pass = 0; pass < 3; ++pass)
    {
        std::vector<float> env ((size_t) n, 0.0f);
        for (int c = 0; c < b.getNumChannels(); ++c) peakEnvelope (b.getReadPointer (c), n, env);
        if (*std::max_element (env.begin(), env.end()) <= ceil) return;
        const float margin = pass == 0 ? 1.0f : 0.985f;   // si quedó algún pico por redondeo, un poco más
        std::vector<float> req ((size_t) n);
        for (int i = 0; i < n; ++i) req[(size_t) i] = env[(size_t) i] > ceil * margin ? ceil * margin / env[(size_t) i] : 1.0f;
        const int L = juce::jmax (8, (int) (0.005 * sr));
        // mínimo hacia delante (anticipación) con una cola de mínimos
        std::vector<float> s ((size_t) n);
        std::vector<int> dq ((size_t) n); int qh = 0, qt = 0;
        for (int i = n - 1; i >= 0; --i)
        {
            while (qt > qh && req[(size_t) dq[(size_t) qt - 1]] >= req[(size_t) i]) --qt;
            dq[(size_t) qt++] = i;
            while (dq[(size_t) qh] > i + L) ++qh;
            s[(size_t) i] = req[(size_t) dq[(size_t) qh]];
        }
        // media móvil de L+1 muestras hacia atrás: la ganancia baja en rampa y llega justo al pico
        std::vector<float> g ((size_t) n);
        double acc = 0;
        for (int i = 0; i < n; ++i)
        {
            acc += s[(size_t) i];
            if (i - L - 1 >= 0) acc -= s[(size_t) (i - L - 1)];
            g[(size_t) i] = (float) (acc / (double) juce::jmin (i + 1, L + 1));
            g[(size_t) i] = std::min (g[(size_t) i], s[(size_t) i]);
        }
        // liberación suave (80 ms)
        const float rel = 1.0f - std::exp (-1.0f / (float) (0.08 * sr));
        float e = 1.0f;
        for (int i = 0; i < n; ++i)
        {
            e = std::min (g[(size_t) i], e + (1.0f - e) * rel);
            g[(size_t) i] = e;
        }
        for (int c = 0; c < b.getNumChannels(); ++c)
        {
            float* x = b.getWritePointer (c);
            for (int i = 0; i < n; ++i) x[i] *= g[(size_t) i];
        }
    }
}
} // namespace torna::tone
