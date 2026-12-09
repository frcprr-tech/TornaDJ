// TornaDJ — taller de restauración (ver Restore.h)
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Restore.h"
#include "Analyzer.h"
#include "ToneEq.h"
#include <juce_dsp/juce_dsp.h>
#include <algorithm>
#include <cmath>
#include <complex>
#include <numeric>
#include <random>

namespace torna::restore
{
namespace
{
juce::String U (const char* s) { return juce::String::fromUTF8 (s); }
constexpr double kPi = juce::MathConstants<double>::pi;

int pow2Above (int n) { int p = 1; while (p < n) p <<= 1; return p; }
int orderOf (int n) { int o = 0; while ((1 << o) < n) ++o; return o; }

void ensureStereo (juce::AudioBuffer<float>& a)
{
    if (a.getNumChannels() >= 2) return;
    juce::AudioBuffer<float> s (2, a.getNumSamples());
    s.copyFrom (0, 0, a, 0, 0, a.getNumSamples());
    s.copyFrom (1, 0, a, 0, 0, a.getNumSamples());
    a = std::move (s);
}

// ------------------------------------------------------------------------------- filtro de fase lineal
/** Aplica una respuesta de amplitud (dB en función de Hz) con un filtro FIR de fase lineal (sin desfase
    entre graves y agudos). La duración no cambia. */
void applyResponse (juce::AudioBuffer<float>& a, double sr, const std::function<double (double)>& dbAt, int taps = 8192)
{
    const int n = a.getNumSamples();
    if (n == 0) return;
    taps = juce::jlimit (512, 32768, (int) (taps * sr / 44100.0)) | 1;
    const int M = pow2Above (taps);
    // núcleo: respuesta muestreada → impulso centrado → ventana de Blackman
    {
    }
    const int F = M * 2, fo = orderOf (F);
    juce::dsp::FFT fft (fo);
    std::vector<float> spec ((size_t) F * 2, 0.0f);
    for (int k = 0; k <= F / 2; ++k)
    {
        const double g = std::pow (10.0, dbAt (k * sr / F) / 20.0);
        spec[(size_t) k * 2] = (float) g; spec[(size_t) k * 2 + 1] = 0.0f;
    }
    fft.performRealOnlyInverseTransform (spec.data());
    std::vector<float> h ((size_t) taps);
    const int half = taps / 2;
    for (int i = 0; i < taps; ++i)
    {
        const int src = (i - half + F) % F;
        const double w = 0.42 - 0.5 * std::cos (2 * kPi * i / (taps - 1)) + 0.08 * std::cos (4 * kPi * i / (taps - 1));
        h[(size_t) i] = (float) (spec[(size_t) src] * w);
    }
    // núcleo en frecuencia (complejo, formato de JUCE: real/imag intercalados)
    std::vector<std::complex<float>> H ((size_t) F);
    {
        std::vector<float> t ((size_t) F * 2, 0.0f);
        std::copy (h.begin(), h.end(), t.begin());
        fft.performRealOnlyForwardTransform (t.data());
        for (int k = 0; k < F; ++k) H[(size_t) k] = { t[(size_t) k * 2], t[(size_t) k * 2 + 1] };
    }
    const int L = F - taps + 1;   // muestras nuevas por bloque (solapar y sumar)
    for (int c = 0; c < a.getNumChannels(); ++c)
    {
        float* x = a.getWritePointer (c);
        std::vector<float> out ((size_t) n + (size_t) taps, 0.0f);
        std::vector<float> t ((size_t) F * 2);
        for (int s = 0; s < n; s += L)
        {
            std::fill (t.begin(), t.end(), 0.0f);
            const int m = juce::jmin (L, n - s);
            std::copy (x + s, x + s + m, t.begin());
            fft.performRealOnlyForwardTransform (t.data());
            for (int k = 0; k < F; ++k)
            {
                const std::complex<float> v (t[(size_t) k * 2], t[(size_t) k * 2 + 1]);
                const auto r = v * H[(size_t) k];
                t[(size_t) k * 2] = r.real(); t[(size_t) k * 2 + 1] = r.imag();
            }
            fft.performRealOnlyInverseTransform (t.data());
            for (int i = 0; i < m + taps - 1 && s + i < (int) out.size(); ++i) out[(size_t) (s + i)] += t[(size_t) i];
        }
        for (int i = 0; i < n; ++i) x[i] = out[(size_t) (i + half)];
    }
}

// ----------------------------------------------------------------------------------------- AR (Burg)
/** Coeficientes c[0..p] (c[0] = 1) del filtro de error de predicción: e[n] = Σ c_k x[n−k]. */
std::vector<double> burg (const float* x, int n, int p)
{
    std::vector<double> c { 1.0 };
    if (n <= p * 2) { c.resize ((size_t) p + 1, 0.0); return c; }
    std::vector<double> f (x, x + n), b (x, x + n);
    for (int m = 0; m < p; ++m)
    {
        double num = 0, den = 0;
        for (int i = m + 1; i < n; ++i) { num += f[(size_t) i] * b[(size_t) i - 1]; den += f[(size_t) i] * f[(size_t) i] + b[(size_t) i - 1] * b[(size_t) i - 1]; }
        const double k = den > 1e-30 ? -2.0 * num / den : 0.0;
        std::vector<double> nc ((size_t) m + 2, 0.0);
        c.push_back (0.0);
        for (int i = 0; i <= m + 1; ++i) nc[(size_t) i] = c[(size_t) i] + k * c[(size_t) (m + 1 - i)];
        c = nc;
        for (int i = n - 1; i >= m + 1; --i)
        {
            const double fi = f[(size_t) i];
            f[(size_t) i] = fi + k * b[(size_t) i - 1];
            b[(size_t) i] = b[(size_t) i - 1] + k * fi;
        }
    }
    return c;
}

/** Interpolación por mínimos cuadrados con el modelo AR (LSAR, Janssen/Vaseghi): calcula las muestras desconocidas
    `u` (índices crecientes dentro de x) para que el error de predicción sea mínimo con las conocidas de alrededor.
    La matriz es simétrica y en banda (ancho p): Cholesky en banda. */
bool lsarSolve (float* x, int len, const std::vector<int>& u, const std::vector<double>& c)
{
    const int p = (int) c.size() - 1, G = (int) u.size();
    if (G <= 0 || u.front() - p < 0 || u.back() + p >= len) return false;
    std::vector<double> r ((size_t) p + 1, 0.0);
    for (int l = 0; l <= p; ++l) for (int k = 0; k + l <= p; ++k) r[(size_t) l] += c[(size_t) k] * c[(size_t) (k + l)];
    std::vector<char> unknown ((size_t) (u.back() - u.front() + 1 + 2 * p), 0);
    const int base = u.front() - p;
    for (int q : u) unknown[(size_t) (q - base)] = 1;
    const int bw = p;
    auto M = [&] (int i, int j) { const int d = std::abs (u[(size_t) i] - u[(size_t) j]); return d <= p ? r[(size_t) d] + (d == 0 ? r[0] * 1e-9 : 0.0) : 0.0; };
    std::vector<double> rhs ((size_t) G, 0.0);
    for (int i = 0; i < G; ++i)
    {
        const int q0 = u[(size_t) i];
        double s = 0;
        for (int m = q0 - p; m <= q0 + p; ++m)
            if (! unknown[(size_t) (m - base)]) s += r[(size_t) std::abs (q0 - m)] * x[m];
        rhs[(size_t) i] = -s;
    }
    std::vector<double> Lm ((size_t) G * (size_t) (bw + 1), 0.0);   // L[i][i-d] en Lm[i*(bw+1)+d]
    auto Lget = [&] (int i, int j) { return i - j <= bw ? Lm[(size_t) i * (bw + 1) + (size_t) (i - j)] : 0.0; };
    for (int i = 0; i < G; ++i)
        for (int j = juce::jmax (0, i - bw); j <= i; ++j)
        {
            double s = M (i, j);
            for (int k = juce::jmax (0, i - bw); k < j; ++k) s -= Lget (i, k) * Lget (j, k);
            if (i == j) { if (s <= 0) return false; Lm[(size_t) i * (bw + 1)] = std::sqrt (s); }
            else Lm[(size_t) i * (bw + 1) + (size_t) (i - j)] = s / Lm[(size_t) j * (bw + 1)];
        }
    std::vector<double> y ((size_t) G);
    for (int i = 0; i < G; ++i)
    {
        double s = rhs[(size_t) i];
        for (int k = juce::jmax (0, i - bw); k < i; ++k) s -= Lget (i, k) * y[(size_t) k];
        y[(size_t) i] = s / Lm[(size_t) i * (bw + 1)];
    }
    for (int i = G - 1; i >= 0; --i)
    {
        double s = y[(size_t) i];
        for (int k = i + 1; k <= juce::jmin (G - 1, i + bw); ++k) s -= Lget (k, i) * rhs[(size_t) k];
        rhs[(size_t) i] = s / Lm[(size_t) i * (bw + 1)];
    }
    for (int i = 0; i < G; ++i) if (! std::isfinite (rhs[(size_t) i])) return false;
    for (int i = 0; i < G; ++i) x[u[(size_t) i]] = (float) juce::jlimit (-4.0, 4.0, rhs[(size_t) i]);
    return true;
}

bool lsarFill (float* x, int len, int g0, int g1, const std::vector<double>& c)
{
    std::vector<int> u;
    for (int i = g0; i < g1; ++i) u.push_back (i);
    return lsarSolve (x, len, u, c);
}

int arOrder (double sr) { return juce::jlimit (16, 64, (int) std::lround (32.0 * sr / 44100.0)); }

// ------------------------------------------------------------------------- remuestreo (sinc con ventana)
struct SincTable
{
    static constexpr int kTaps = 16, kPhases = 512;   // 16 a cada lado
    std::vector<float> t;
    double cutoff = 1;
    explicit SincTable (double fc) : t ((size_t) (kPhases + 1) * (2 * kTaps)), cutoff (fc)
    {
        for (int ph = 0; ph <= kPhases; ++ph)
        {
            const double frac = (double) ph / kPhases;
            double sum = 0;
            for (int k = 0; k < 2 * kTaps; ++k)
            {
                const double x = (k - (kTaps - 1)) - frac;
                const double s = std::abs (x) < 1e-9 ? fc : std::sin (kPi * fc * x) / (kPi * x);
                const double u = x / kTaps;
                const double w = std::abs (u) >= 1 ? 0 : 0.42 + 0.5 * std::cos (kPi * u) + 0.08 * std::cos (2 * kPi * u);
                t[(size_t) ph * (2 * kTaps) + (size_t) k] = (float) (s * w);
                sum += s * w;
            }
            for (int k = 0; k < 2 * kTaps; ++k) t[(size_t) ph * (2 * kTaps) + (size_t) k] = (float) (t[(size_t) ph * (2 * kTaps) + (size_t) k] / sum);
        }
    }
    float at (const float* x, int n, double pos) const
    {
        const int i = (int) std::floor (pos);
        const double frac = pos - i;
        const int ph = (int) std::lround (frac * kPhases);
        const float* k = t.data() + (size_t) ph * (2 * kTaps);
        float s = 0;
        const int base = i - (kTaps - 1);
        if (base >= 0 && base + 2 * kTaps <= n) { for (int j = 0; j < 2 * kTaps; ++j) s += k[j] * x[base + j]; }
        else for (int j = 0; j < 2 * kTaps; ++j) { const int q = base + j; if (q >= 0 && q < n) s += k[j] * x[q]; }
        return s;
    }
};

/** Remuestrea con un paso variable: rate(pos) = cuántas muestras de entrada avanza cada muestra de salida. */
void resample (juce::AudioBuffer<float>& a, const std::function<double (double)>& rate, double cutoff)
{
    const int n = a.getNumSamples();
    if (n < 2) return;
    SincTable tab (cutoff);
    std::vector<double> positions;
    positions.reserve ((size_t) (n * 1.2) + 16);
    for (double pos = 0; pos < n - 1; pos += juce::jlimit (0.25, 4.0, rate (pos))) positions.push_back (pos);
    juce::AudioBuffer<float> out (a.getNumChannels(), (int) positions.size());
    for (int c = 0; c < a.getNumChannels(); ++c)
    {
        const float* x = a.getReadPointer (c);
        float* y = out.getWritePointer (c);
        for (size_t i = 0; i < positions.size(); ++i) y[i] = tab.at (x, n, positions[i]);
    }
    a = std::move (out);
}

/** Retardo fraccionario (positivo = más tarde) de un canal. */
void fractionalDelay (float* x, int n, double delay)
{
    std::vector<float> src (x, x + n);
    SincTable tab (0.98);
    for (int i = 0; i < n; ++i) x[i] = tab.at (src.data(), n, i - delay);
}

// --------------------------------------------------------------------------------------------- STFT
struct Stft
{
    int N, hop, order;
    std::vector<float> win;
    explicit Stft (double sr) : N (sr > 70000 ? 4096 : 2048), hop (N / 4), order (orderOf (N)), win ((size_t) N)
    {
        for (int i = 0; i < N; ++i) win[(size_t) i] = (float) std::sqrt (0.5 - 0.5 * std::cos (2 * kPi * i / N));   // raíz de Hann periódica
    }
};

double expint (double x)   // E1(x)
{
    if (x <= 0) return 30.0;
    if (x < 1.0)
    {
        const double g = 0.5772156649;
        return -g - std::log (x) + x - x * x / 4.0 + x * x * x / 18.0 - x * x * x * x / 96.0;
    }
    return std::exp (-x) / x * (x * x + 2.334733 * x + 0.250621) / (x * x + 3.330657 * x + 1.681534);
}

float rmsDb (const float* x, int n)
{
    double s = 0; for (int i = 0; i < n; ++i) s += (double) x[i] * x[i];
    return (float) (10.0 * std::log10 (s / juce::jmax (1, n) + 1e-20));
}
} // namespace

// =================================================================================== ajustes y presets
const std::vector<PhonoCurve>& phonoCurves()
{
    static const std::vector<PhonoCurve> v = {
        { "RIAA (discos de 1955 en adelante)", 500.5f, 50.05f, 13.7f },
        { "Columbia LP (1948-1955)", 500.0f, 100.0f, 16.0f },
        { "AES (1951-1954)", 400.0f, 0.0f, 12.0f },
        { "NAB (1949-1955)", 500.0f, 0.0f, 16.0f },
        { "Decca FFRR (1949-1955)", 500.0f, 100.0f, 11.0f },
        { "78 RPM: EMI / HMV", 250.0f, 0.0f, 0.0f },
        { "78 RPM: Victor y la mayoría de EE. UU. (1938-)", 500.0f, 0.0f, 0.0f },
        { "78 RPM: Decca (1934-1949)", 400.0f, 0.0f, 5.0f },
        { "78 RPM: Columbia (1938-)", 300.0f, 0.0f, 10.0f },
        { "78 RPM: acústico (antes de 1925, sin curva)", 0.0f, 0.0f, 0.0f } };
    return v;
}

static double curveDb (const PhonoCurve& c, double hz)
{
    // respuesta de reproducción: subida de graves por debajo de «turnover» (hasta «shelf») y caída de agudos
    if (hz < 1) hz = 1;
    double db = 0;
    if (c.turnoverHz > 0)
    {
        const double sh = c.shelfHz > 0 ? c.shelfHz : 20.0;
        db += 10.0 * std::log10 (1.0 + std::pow (c.turnoverHz / hz, 2.0)) - 10.0 * std::log10 (1.0 + std::pow (sh / hz, 2.0)) * (c.shelfHz > 0 ? 1.0 : 0.0);
    }
    if (c.rolloffDb > 0)
    {
        const double f3 = 10000.0 / std::sqrt (std::pow (10.0, c.rolloffDb / 10.0) - 1.0);
        db -= 10.0 * std::log10 (1.0 + std::pow (hz / f3, 2.0));
    }
    return db;
}

juce::var Settings::toVar() const
{
    auto* o = new juce::DynamicObject();
    o->setProperty ("version", 1);
    o->setProperty ("phonoMode", phonoMode); o->setProperty ("phonoCurve", phonoCurve);
    o->setProperty ("dolby", dolby); o->setProperty ("dolbyLevel", dolbyLevelDb);
    o->setProperty ("azimuth", azimuth); o->setProperty ("mono", mono); o->setProperty ("balance", balance); o->setProperty ("dc", dc);
    o->setProperty ("declip", declip); o->setProperty ("clipLevel", clipLevel);
    o->setProperty ("declick", declick); o->setProperty ("clickSens", clickSens); o->setProperty ("clickMaxMs", clickMaxMs);
    o->setProperty ("decrackle", decrackle); o->setProperty ("crackle", crackle);
    o->setProperty ("hum", hum); o->setProperty ("humBase", humBase); o->setProperty ("humHarmonics", humHarmonics); o->setProperty ("humAmount", humAmount);
    o->setProperty ("rumble", rumble); o->setProperty ("rumbleHz", rumbleHz);
    o->setProperty ("denoise", denoise); o->setProperty ("noiseReduction", noiseReductionDb); o->setProperty ("noiseSmoothing", noiseSmoothing);
    o->setProperty ("noiseSensitivity", noiseSensitivity);
    if (! noiseProfile.empty())
    {
        juce::MemoryBlock mb (noiseProfile.data(), noiseProfile.size() * sizeof (float));
        o->setProperty ("noiseProfile", mb.toBase64Encoding()); o->setProperty ("noiseProfileRate", noiseProfileRate);
    }
    juce::Array<juce::var> regs;
    for (const auto& r : regions) { auto* ro = new juce::DynamicObject(); ro->setProperty ("t0", r.t0); ro->setProperty ("t1", r.t1); ro->setProperty ("f0", r.f0); ro->setProperty ("f1", r.f1); regs.add (juce::var (ro)); }
    o->setProperty ("regions", regs);
    o->setProperty ("speedCents", speedCents); o->setProperty ("wowFlutter", wowFlutter); o->setProperty ("wowAmount", wowAmount);
    o->setProperty ("normalize", normalize); o->setProperty ("targetLufs", targetLufs); o->setProperty ("limiter", limiter); o->setProperty ("ceiling", ceilingDb);
    return juce::var (o);
}

Settings Settings::fromVar (const juce::var& v)
{
    Settings s;
    auto f = [&] (const char* k, float def) { return v.hasProperty (k) ? (float) (double) v[k] : def; };
    auto i = [&] (const char* k, int def) { return v.hasProperty (k) ? (int) v[k] : def; };
    auto b = [&] (const char* k, bool def) { return v.hasProperty (k) ? (bool) v[k] : def; };
    s.phonoMode = i ("phonoMode", 0); s.phonoCurve = juce::jlimit (0, (int) phonoCurves().size() - 1, i ("phonoCurve", 0));
    s.dolby = i ("dolby", 0); s.dolbyLevelDb = f ("dolbyLevel", -15);
    s.azimuth = b ("azimuth", false); s.mono = i ("mono", 0); s.balance = b ("balance", false); s.dc = b ("dc", true);
    s.declip = b ("declip", false); s.clipLevel = f ("clipLevel", 0);
    s.declick = b ("declick", true); s.clickSens = f ("clickSens", 50); s.clickMaxMs = f ("clickMaxMs", 3);
    s.decrackle = b ("decrackle", false); s.crackle = f ("crackle", 40);
    s.hum = b ("hum", false); s.humBase = i ("humBase", 0); s.humHarmonics = i ("humHarmonics", 12); s.humAmount = f ("humAmount", 100);
    s.rumble = b ("rumble", false); s.rumbleHz = f ("rumbleHz", 22);
    s.denoise = b ("denoise", false); s.noiseReductionDb = f ("noiseReduction", 12); s.noiseSmoothing = f ("noiseSmoothing", 60);
    s.noiseSensitivity = f ("noiseSensitivity", 0);
    if (v.hasProperty ("noiseProfile"))
    {
        juce::MemoryBlock mb;
        if (mb.fromBase64Encoding (v["noiseProfile"].toString()))
        {
            s.noiseProfile.resize (mb.getSize() / sizeof (float));
            std::memcpy (s.noiseProfile.data(), mb.getData(), s.noiseProfile.size() * sizeof (float));
            s.noiseProfileRate = (double) v["noiseProfileRate"];
        }
    }
    if (auto* arr = v["regions"].getArray())
        for (const auto& r : *arr) s.regions.push_back ({ (double) r["t0"], (double) r["t1"], (float) (double) r["f0"], (float) (double) r["f1"] });
    s.speedCents = f ("speedCents", 0); s.wowFlutter = b ("wowFlutter", false); s.wowAmount = f ("wowAmount", 100);
    s.normalize = b ("normalize", true); s.targetLufs = f ("targetLufs", -14); s.limiter = b ("limiter", true); s.ceilingDb = f ("ceiling", -1);
    return s;
}

std::vector<Preset> builtInPresets()
{
    std::vector<Preset> v;
    Settings s;
    s.declick = true; s.clickSens = 40; s.rumble = true; s.rumbleHz = 20;
    v.push_back ({ U ("Vinilo en buen estado"), s });
    s.clickSens = 65; s.decrackle = true; s.crackle = 45; s.hum = true; s.denoise = true; s.noiseReductionDb = 9;
    v.push_back ({ U ("Vinilo gastado (clics y fritura)"), s });
    Settings c;
    c.declick = false; c.denoise = true; c.noiseReductionDb = 12; c.azimuth = true; c.hum = true;
    v.push_back ({ U ("Casete (soplido)"), c });
    c.noiseReductionDb = 15; c.wowFlutter = true; c.dolby = 0;
    v.push_back ({ U ("Casete gastado (soplido y lloro)"), c });
    Settings m;
    m.phonoMode = 1; m.phonoCurve = 6; m.mono = 2; m.declick = true; m.clickSens = 75; m.clickMaxMs = 5; m.decrackle = true; m.crackle = 60;
    m.rumble = true; m.rumbleHz = 40; m.denoise = true; m.noiseReductionDb = 10;
    v.push_back ({ U ("Disco de 78 RPM"), m });
    Settings r;
    r.declick = true; r.clickSens = 45; r.hum = true; r.denoise = true; r.noiseReductionDb = 8;
    v.push_back ({ U ("MP3 viejo pasado de disco o casete"), r });
    // CD: lo normal es que esté perfecto (no hace falta restaurarlo). Si un CD rayado dejó saltos o clics al copiarlo,
    // basta con quitar los clics; nada de fritura ni reducción de ruido, que en un CD no hay
    Settings cd;
    cd.declick = true; cd.clickSens = 50; cd.decrackle = false; cd.denoise = false; cd.hum = false; cd.rumble = false; cd.normalize = false; cd.limiter = false;
    v.push_back ({ U ("CD con rayones (clics o saltos al copiarlo)"), cd });
    return v;
}

juce::String Report::text() const
{
    juce::StringArray l;
    if (clippedRuns > 0) l.add (juce::String (clippedRuns) + U (" picos saturados reconstruidos"));
    if (clicks > 0) l.add (juce::String (clicks) + U (" clics reparados"));
    if (crackles > 0) l.add (juce::String (crackles) + U (" chasquidos de fritura reparados"));
    if (humHz > 0) l.add (U ("Zumbido de ") + juce::String (humHz, 2) + U (" Hz quitado (") + juce::String (humHarmonics) + U (" armónicos)"));
    if (noiseBeforeDb < 0 && noiseAfterDb < 0) l.add (U ("Ruido de fondo: de ") + juce::String (noiseBeforeDb, 1) + U (" a ") + juce::String (noiseAfterDb, 1) + U (" dB"));
    if (std::abs (speedCents) > 0.5f) l.add (U ("Velocidad corregida ") + juce::String (speedCents, 1) + U (" cents"));
    if (wowPeakPct > 0) l.add (U ("Lloro y trémolo corregidos (variación máxima medida: ") + juce::String (wowPeakPct, 2) + U (" %)"));
    if (std::abs (azimuthUs) > 0.5f) l.add (U ("Canales alineados (desfase de ") + juce::String (azimuthUs, 1) + U (" µs)"));
    l.addArray (notes);
    return l.joinIntoString ("\n");
}

// ========================================================================================== entrada
void removeDc (juce::AudioBuffer<float>& a, double sr)
{
    // paso alto de 2.º orden a 5 Hz (quita la continua y los infrasonidos del motor)
    const double w = std::tan (kPi * 5.0 / sr), q = 0.7071;
    const double norm = 1.0 / (1.0 + w / q + w * w);
    const double b0 = norm, b1 = -2 * norm, b2 = norm, a1 = 2 * (w * w - 1) * norm, a2 = (1 - w / q + w * w) * norm;
    for (int c = 0; c < a.getNumChannels(); ++c)
    {
        float* x = a.getWritePointer (c);
        double mean = 0; for (int i = 0; i < a.getNumSamples(); ++i) mean += x[i];
        mean /= juce::jmax (1, a.getNumSamples());
        double z1 = 0, z2 = 0;
        for (int i = 0; i < a.getNumSamples(); ++i)
        {
            const double in = x[i] - mean;
            const double y = b0 * in + z1;
            z1 = b1 * in - a1 * y + z2;
            z2 = b2 * in - a2 * y;
            x[i] = (float) y;
        }
    }
}

void phonoEq (juce::AudioBuffer<float>& a, double sr, int mode, int curve)
{
    if (mode == 0) return;
    const auto& c = phonoCurves()[(size_t) juce::jlimit (0, (int) phonoCurves().size() - 1, curve)];
    const auto& riaa = phonoCurves()[0];
    const double ref = curveDb (c, 1000.0) - (mode == 2 ? curveDb (riaa, 1000.0) : 0.0);
    applyResponse (a, sr, [&] (double hz)
    {
        double db = curveDb (c, hz);
        if (mode == 2) db -= curveDb (riaa, hz);   // el preamplificador ya aplicó la RIAA: se cambia por la curva del disco
        return juce::jlimit (-40.0, 30.0, db - ref);
    });
}

void dolbyDecode (juce::AudioBuffer<float>& a, double sr, int type, float levelDb)
{
    if (type == 0) return;
    // Aproximación del decodificador: expansor de agudos de banda deslizante. Con señal débil (relativa al nivel
    // Dolby) baja los agudos hasta 10 dB (B) o 20 dB (C, dos etapas); con señal fuerte casi no actúa.
    const int stages = type == 2 ? 2 : 1;
    for (int c = 0; c < a.getNumChannels(); ++c)
    {
        float* x = a.getWritePointer (c);
        const int n = a.getNumSamples();
        for (int st = 0; st < stages; ++st)
        {
            // cadena de control: paso alto a 1,5 kHz (2.ª etapa del C: 3 kHz) y envolvente (ataque 1 ms, caída 60 ms)
            const double fcSide = st == 0 ? 1500.0 : 3000.0;
            const double w = std::tan (kPi * fcSide / sr), q = 0.7071;
            const double norm = 1.0 / (1.0 + w / q + w * w);
            const double hb0 = norm, hb1 = -2 * norm, hb2 = norm, ha1 = 2 * (w * w - 1) * norm, ha2 = (1 - w / q + w * w) * norm;
            double sz1 = 0, sz2 = 0, env = 0;
            const double att = 1.0 - std::exp (-1.0 / (0.001 * sr)), rel = 1.0 - std::exp (-1.0 / (0.06 * sr));
            double fb0 = 1, fb1 = 0, fb2 = 0, fa1 = 0, fa2 = 0, z1 = 0, z2 = 0;
            for (int i = 0; i < n; ++i)
            {
                const double side = hb0 * x[i] + sz1;
                sz1 = hb1 * x[i] - ha1 * side + sz2;
                sz2 = hb2 * x[i] - ha2 * side;
                const double r = std::abs (side);
                env += (r > env ? att : rel) * (r - env);
                if ((i & 31) == 0)
                {
                    const double lev = 20.0 * std::log10 (env + 1e-9) - levelDb;          // dB respecto al nivel Dolby
                    const double cut = 10.0 / (1.0 + std::exp ((lev + 25.0) / 5.0));      // 10 dB con señal débil, ~0 con fuerte
                    const double fc = juce::jlimit (400.0, 8000.0, 500.0 * std::pow (2.0, (lev + 40.0) / 8.0)) * (st == 0 ? 1.0 : 1.6);
                    // estante de agudos (RBJ) con ganancia −cut en fc
                    const double A = std::pow (10.0, -cut / 40.0), w0 = 2 * kPi * juce::jmin (fc, sr * 0.45) / sr;
                    const double cs = std::cos (w0), al = std::sin (w0) / 2.0 * std::sqrt (2.0), sa = 2 * std::sqrt (A) * al;
                    const double a0 = (A + 1) - (A - 1) * cs + sa;
                    fb0 = A * ((A + 1) + (A - 1) * cs + sa) / a0; fb1 = -2 * A * ((A - 1) + (A + 1) * cs) / a0;
                    fb2 = A * ((A + 1) + (A - 1) * cs - sa) / a0; fa1 = 2 * ((A - 1) - (A + 1) * cs) / a0; fa2 = ((A + 1) - (A - 1) * cs - sa) / a0;
                }
                const double in = x[i];
                const double y = fb0 * in + z1;
                z1 = fb1 * in - fa1 * y + z2;
                z2 = fb2 * in - fa2 * y;
                x[i] = (float) y;
            }
        }
    }
}

float alignAzimuth (juce::AudioBuffer<float>& a, double sr, bool apply)
{
    if (a.getNumChannels() < 2) return 0;
    const int n = a.getNumSamples();
    // banda de 2 a 9 kHz: ahí se nota el azimut (los graves casi no se desfasan)
    juce::AudioBuffer<float> hp;
    hp.makeCopyOf (a);
    applyResponse (hp, sr, [] (double hz) { return (hz < 2000 || hz > 9000) ? -60.0 : 0.0; }, 1024);
    const int maxLag = juce::jmax (4, (int) (0.0012 * sr));
    const int block = (int) (0.4 * sr), stride = (int) (1.5 * sr);
    std::vector<double> lags;
    const float* L = hp.getReadPointer (0); const float* R = hp.getReadPointer (1);
    for (int s = maxLag; s + block + maxLag < n; s += stride)
    {
        double eL = 0, eR = 0;
        for (int i = s; i < s + block; ++i) { eL += (double) L[i] * L[i]; eR += (double) R[i] * R[i]; }
        if (eL < 1e-6 * block || eR < 1e-6 * block) continue;
        double best = -2; int bi = 0;
        std::vector<double> cc ((size_t) (2 * maxLag + 1));
        for (int d = -maxLag; d <= maxLag; ++d)
        {
            double s2 = 0;
            for (int i = s; i < s + block; ++i) s2 += (double) L[i] * R[i + d];
            const double v = s2 / std::sqrt (eL * eR);
            cc[(size_t) (d + maxLag)] = v;
            if (v > best) { best = v; bi = d; }
        }
        if (best < 0.5 || bi == -maxLag || bi == maxLag) continue;
        const double y0 = cc[(size_t) (bi + maxLag - 1)], y1 = cc[(size_t) (bi + maxLag)], y2 = cc[(size_t) (bi + maxLag + 1)];
        const double den = y0 - 2 * y1 + y2;
        lags.push_back (bi + (std::abs (den) > 1e-12 ? 0.5 * (y0 - y2) / den : 0.0));
    }
    if (lags.size() < 4) return 0;
    std::nth_element (lags.begin(), lags.begin() + (long) lags.size() / 2, lags.end());
    const double lag = lags[lags.size() / 2];   // el canal derecho va «lag» muestras tarde
    if (std::abs (lag) < 0.05) return 0;
    if (apply)
    {
        fractionalDelay (a.getWritePointer (0), n, lag * 0.5);
        fractionalDelay (a.getWritePointer (1), n, -lag * 0.5);
    }
    return (float) (lag / sr * 1e6);
}

void toMono (juce::AudioBuffer<float>& a, double sr, int mode, juce::StringArray& notes)
{
    if (mode == 0 || a.getNumChannels() < 2) return;
    const int n = a.getNumSamples();
    float* L = a.getWritePointer (0); float* R = a.getWritePointer (1);
    // ruido de cada canal: energía de agudos (> 6 kHz) en las partes más tranquilas
    auto noiseOf = [&] (const float* x)
    {
        const int fr = juce::jmax (1, (int) (0.05 * sr));
        std::vector<double> e;
        double prev = 0;
        for (int s = 0; s + fr < n; s += fr)
        {
            double acc = 0;
            for (int i = s; i < s + fr; ++i) { const double d = x[i] - prev; prev = x[i]; acc += d * d; }
            e.push_back (acc / fr);
        }
        if (e.empty()) return 1e-9;
        std::sort (e.begin(), e.end());
        return e[e.size() / 10] + 1e-12;
    };
    const double nL = noiseOf (L), nR = noiseOf (R);
    double cxy = 0, cxx = 0, cyy = 0;
    for (int i = 0; i < n; i += 4) { cxy += (double) L[i] * R[i]; cxx += (double) L[i] * L[i]; cyy += (double) R[i] * R[i]; }
    const double corr = cxy / std::sqrt (cxx * cyy + 1e-20);
    int m = mode;
    if (m == 3) m = corr > 0.85 ? 1 : 0;
    if (m == 0) { notes.add (U ("Mono automático: los canales son distintos (estéreo de verdad), se dejaron así")); return; }
    if (m == 2)
    {
        const bool useLeft = nL <= nR;
        const float* src = useLeft ? L : R;
        std::vector<float> c (src, src + n);
        for (int i = 0; i < n; ++i) L[i] = R[i] = c[(size_t) i];
        notes.add (useLeft ? U ("Mono: se usó el canal izquierdo (el más limpio)") : U ("Mono: se usó el canal derecho (el más limpio)"));
        return;
    }
    // suma ponderada: pesa más el canal con menos ruido
    const double wL = 1.0 / nL, wR = 1.0 / nR, sw = wL + wR;
    for (int i = 0; i < n; ++i) { const float v = (float) ((L[i] * wL + R[i] * wR) / sw); L[i] = R[i] = v; }
    notes.add (U ("Mono: suma de los dos canales (el ruido baja)"));
}

void balanceChannels (juce::AudioBuffer<float>& a)
{
    if (a.getNumChannels() < 2) return;
    const float l = a.getRMSLevel (0, 0, a.getNumSamples()), r = a.getRMSLevel (1, 0, a.getNumSamples());
    if (l < 1e-6f || r < 1e-6f) return;
    const float m = std::sqrt (l * r);
    a.applyGain (0, 0, a.getNumSamples(), m / l);
    a.applyGain (1, 0, a.getNumSamples(), m / r);
}

// ========================================================================================= reparación
int declip (juce::AudioBuffer<float>& a, double sr, float level)
{
    int runs = 0;
    const int p = juce::jmin (80, arOrder (sr) * 3 / 2);   // los picos saturados suelen ser graves (bombo, bajo)
    const int maxRun = (int) (0.010 * sr);
    for (int c = 0; c < a.getNumChannels(); ++c)
    {
        float* x = a.getWritePointer (c);
        const int n = a.getNumSamples();
        float lev = level;
        if (lev <= 0)
        {
            float mx = 0; for (int i = 0; i < n; ++i) mx = std::max (mx, std::abs (x[i]));
            int at = 0; for (int i = 0; i < n; ++i) if (std::abs (x[i]) >= mx * 0.999f) ++at;
            if (at < 20) continue;   // sin saturación de verdad
            lev = mx * 0.999f;
        }
        std::vector<std::pair<int, int>> gaps;
        for (int i = 0; i < n;)
        {
            if (std::abs (x[i]) >= lev)
            {
                int j = i; while (j < n && std::abs (x[j]) >= lev) ++j;
                if (j - i >= 2 && j - i <= maxRun) gaps.push_back ({ i, j });
                i = j;
            }
            else ++i;
        }
        for (const auto& [g0, g1] : gaps)
        {
            const int ctx = juce::jmax (8 * p, 1024);
            const int s0 = juce::jmax (0, g0 - ctx), s1 = juce::jmin (n, g1 + ctx);
            if (g0 - p < s0 || g1 + p > s1) continue;
            std::vector<float> seg (x + s0, x + s1);
            // modelo con el contexto sano (sin la zona saturada)
            std::vector<float> fit;
            fit.insert (fit.end(), x + s0, x + g0);
            fit.insert (fit.end(), x + g1, x + s1);
            const auto cf = burg (fit.data(), (int) fit.size(), p);
            // mínimos cuadrados con restricción: lo que salga por debajo del nivel de recorte se fija en ese nivel
            // (estaba por encima) y se vuelve a calcular el resto (conjunto activo, hasta 6 vueltas)
            std::vector<float> sgn;
            for (int i = g0; i < g1; ++i) sgn.push_back (x[i] >= 0 ? 1.0f : -1.0f);
            std::vector<int> u;
            for (int i = g0; i < g1; ++i) u.push_back (i - s0);
            bool ok = false;
            for (int it = 0; it < 6 && ! u.empty(); ++it)
            {
                if (! lsarSolve (seg.data(), (int) seg.size(), u, cf)) break;
                ok = true;
                std::vector<int> keep;
                for (int q : u)
                {
                    const float sg = sgn[(size_t) (q + s0 - g0)];
                    if (seg[(size_t) q] * sg < lev) seg[(size_t) q] = sg * lev;   // pasa a «conocida»
                    else keep.push_back (q);
                }
                if (keep.size() == u.size()) break;
                u = keep;
            }
            if (ok)
            {
                for (int i = g0; i < g1; ++i) x[i] = seg[(size_t) (i - s0)];
                ++runs;
            }
        }
    }
    return runs;
}

/** Detección de clics (sin tocar el audio): los huecos [inicio, fin) que el reparador rellenaría. */
std::vector<std::pair<int, int>> findClicks (const juce::AudioBuffer<float>& a, double sr, float sens, float maxMs, bool crackle,
                                             const Cancel& cancel, double* musicFloor)
{
    const int n = a.getNumSamples();
    const int C = a.getNumChannels();
    const int p = arOrder (sr);
    const int B = juce::jmax (2048, (int) (4096 * sr / 44100.0));
    const int maxGap = juce::jmax (2, (int) (maxMs * 0.001 * sr));
    double k = crackle ? 6.5 - 3.5 * juce::jlimit (0.0f, 100.0f, sens) / 100.0 : 10.0 - 6.5 * juce::jlimit (0.0f, 100.0f, sens) / 100.0;
    if (musicFloor != nullptr) *musicFloor = 0;
    if (n < 4 * B) return {};
    {
        // 1) por canal: error de predicción del modelo AR y el nivel «normal» de ese error en cada muestra
        std::vector<std::vector<float>> E ((size_t) C), LV ((size_t) C);
        const int W = juce::jmax (8, (int) (0.005 * sr)), gd = juce::jmax (4, (int) (0.002 * sr));
        for (int c = 0; c < C; ++c)
        {
            const float* x = a.getReadPointer (c);
            auto& e = E[(size_t) c];
            e.assign ((size_t) n, 0.0f);
            for (int s = 0; s < n; s += B)
            {
                if (cancel && cancel()) return {};
                const int w0 = juce::jmax (0, s - p), w1 = juce::jmin (n, s + B);
                const auto cf = burg (x + w0, w1 - w0, p);
                for (int i = juce::jmax (s, p); i < w1; ++i)
                {
                    double v = 0;
                    for (int q = 0; q <= p; ++q) v += cf[(size_t) q] * x[i - q];
                    e[(size_t) i] = (float) v;
                }
            }
            // nivel: el robusto del bloque y el de cada lado (5 ms, dejando 2 ms en medio). Un clic tiene silencio
            // a los dos lados; un golpe de batería o un platillo no: el lado donde suena sube el umbral y no se toca
            std::vector<double> csum ((size_t) n + 1, 0.0);
            for (int i = 0; i < n; ++i) csum[(size_t) i + 1] = csum[(size_t) i] + std::abs (e[(size_t) i]);
            auto meanAbs = [&] (int l0, int l1) { l0 = juce::jlimit (0, n, l0); l1 = juce::jlimit (0, n, l1); return l1 > l0 ? (csum[(size_t) l1] - csum[(size_t) l0]) / (l1 - l0) : 0.0; };
            auto& lv = LV[(size_t) c];
            lv.assign ((size_t) n, 1.0f);
            for (int s = 0; s < n; s += B)
            {
                const int s1 = juce::jmin (n, s + B);
                std::vector<float> ab;
                ab.reserve ((size_t) (s1 - s));
                for (int i = s; i < s1; ++i) ab.push_back (std::abs (e[(size_t) i]));
                std::nth_element (ab.begin(), ab.begin() + (long) ab.size() / 2, ab.end());
                const double sigB = 1.4826 * ab[ab.size() / 2] + 1e-9;
                for (int i = s; i < s1; ++i)
                {
                    const double side = std::max (meanAbs (i - gd - W, i - gd), meanAbs (i + gd, i + gd + W));
                    // y nunca menos que -86 dBFS: en el silencio digital del principio o del final, el ruido
                    // diminuto (−100 dB) no se confunde con clics (un clic tiene que poder oírse)
                    lv[(size_t) i] = (float) std::max ({ 0.6 * sigB, 1.25 * side, 5.0e-5 });
                }
            }
        }

        // 2) el «suelo de la música»: cada grabación tiene golpes (púas de guitarra, platillos, consonantes) que el
        //    modelo no predice bien. Por debajo de cierto umbral, el número de «clics» se dispara de golpe: eso ya
        //    es música, no defectos (medido en canciones reales: de 7 a 147 «clics» al bajar el umbral de 7 a 6,5).
        //    Nunca se baja de ese suelo, aunque la sensibilidad lo pida: así no se estropea la música.
        {
            std::vector<float> peaks;
            const int join = juce::jmax (8, (int) (0.001 * sr));
            float cur = 0; int lastHot = -1000000;
            for (int i = 0; i < n; ++i)
            {
                float r = 0;
                for (int c = 0; c < C; ++c) r = std::max (r, std::abs (E[(size_t) c][(size_t) i]) / LV[(size_t) c][(size_t) i]);
                if (r > 4.0f)
                {
                    if (i - lastHot > join && cur > 0) { peaks.push_back (cur); cur = 0; }
                    cur = std::max (cur, r); lastHot = i;
                }
            }
            if (cur > 0) peaks.push_back (cur);
            std::sort (peaks.begin(), peaks.end(), std::greater<float>());
            auto count = [&] (double kk) { return (double) (std::upper_bound (peaks.begin(), peaks.end(), (float) kk, std::greater<float>()) - peaks.begin()); };
            const double minutes = n / sr / 60.0;
            double floorK = 0;
            // se mira cuántos «clics» nuevos aparecen en cada escalón de 0,25: los defectos de verdad (clics, fritura)
            // aparecen poco a poco; la música, de golpe (un escalón con muchos más que los anteriores)
            auto step = [&] (double kk) { return count (kk) - count (kk + 0.25); };
            for (double kk = 11.0; kk >= 4.0; kk -= 0.25)
            {
                const double d = step (kk), prev = (step (kk + 0.25) + step (kk + 0.5) + step (kk + 0.75)) / 3.0;
                if (d >= 15.0 * minutes && d > 2.5 * prev + 5.0) { floorK = kk; break; }
            }
            if (musicFloor != nullptr) *musicFloor = floorK;
            if (floorK > 0) k = std::max (k, floorK + 0.5);
        }

        // 3) marcar lo que pasa del umbral; el clic dura mientras su envolvente siga por encima del nivel normal
        //    (la cola de un rayón se ve poco en el error de predicción, pero sí en la envolvente)
        std::vector<char> mark ((size_t) n, 0);
        for (int c = 0; c < C; ++c)
        {
            if (cancel && cancel()) return {};
            const auto& e = E[(size_t) c];
            const auto& lv = LV[(size_t) c];
            std::vector<double> csq ((size_t) n + 1, 0.0);
            for (int i = 0; i < n; ++i) csq[(size_t) i + 1] = csq[(size_t) i] + (double) e[(size_t) i] * e[(size_t) i];
            const int hw = 4;   // envolvente: valor eficaz de 9 muestras
            auto envAt = [&] (int i) { const int l0 = juce::jmax (0, i - hw), l1 = juce::jmin (n, i + hw + 1); return std::sqrt ((csq[(size_t) l1] - csq[(size_t) l0]) / (l1 - l0)); };
            for (int i = 0; i < n; ++i)
            {
                if (mark[(size_t) i]) continue;
                const double lvl = lv[(size_t) i];
                if (std::abs (e[(size_t) i]) > k * lvl)
                {
                    const double stop = 1.8 * lvl * 1.25;
                    int j = i, b = i;
                    const int ext = crackle ? 3 : maxGap;
                    while (j + 1 < n && j - i < ext && envAt (j + 1) > stop) ++j;
                    while (b > 0 && i - b < (crackle ? 2 : 8) && envAt (b - 1) > stop) --b;
                    for (int q = b; q <= j; ++q) mark[(size_t) q] = 1;
                }
            }
        }
        // 2) huecos: zona marcada con un margen; se unen los cercanos
        std::vector<std::pair<int, int>> gaps;
        const int padB = 2, padA = crackle ? 2 : juce::jmax (2, p / 8);
        for (int i = 0; i < n;)
        {
            if (! mark[(size_t) i]) { ++i; continue; }
            int j = i;
            while (j < n && (mark[(size_t) j] || (j + 1 < n && mark[(size_t) j + 1]) || (j + 2 < n && mark[(size_t) j + 2]))) ++j;
            int g0 = juce::jmax (0, i - padB), g1 = juce::jmin (n, j + padA);
            if (! gaps.empty() && g0 - gaps.back().second < (crackle ? 3 : p / 2)) gaps.back().second = g1;
            else gaps.push_back ({ g0, g1 });
            i = j + 1;
        }
        std::vector<std::pair<int, int>> out;
        for (const auto& g : gaps) if (g.second - g.first <= (crackle ? 14 : maxGap)) out.push_back (g);   // lo largo puede ser música
        return out;
    }
}

int declick (juce::AudioBuffer<float>& a, double sr, float sens, float maxMs, bool crackle, const Cancel& cancel)
{
    const int n = a.getNumSamples();
    const int p = arOrder (sr);
    int fixed = 0;
    for (int pass = 0; pass < 2; ++pass)
    {
        if (cancel && cancel()) return fixed;
        const auto gaps = findClicks (a, sr, sens, maxMs, crackle, cancel);
        // relleno con el modelo AR (cada canal)
        int fixedThis = 0;
        for (const auto& [g0, g1] : gaps)
        {
            const int ctx = juce::jmax (4 * p, 512);
            const int s0 = juce::jmax (0, g0 - ctx), s1 = juce::jmin (n, g1 + ctx);
            if (g0 - p < s0 || g1 + p > s1) continue;
            bool ok = true;
            for (int c = 0; c < a.getNumChannels() && ok; ++c)
            {
                float* x = a.getWritePointer (c);
                std::vector<float> fit;
                fit.insert (fit.end(), x + s0, x + g0);
                fit.insert (fit.end(), x + g1, x + s1);
                const auto cf = burg (fit.data(), (int) fit.size(), p);
                std::vector<float> seg (x + s0, x + s1);
                if (lsarFill (seg.data(), (int) seg.size(), g0 - s0, g1 - s0, cf))
                    for (int i = g0; i < g1; ++i) x[i] = seg[(size_t) (i - s0)];
                else ok = false;
            }
            if (ok) ++fixedThis;
        }
        fixed += fixedThis;
        if (fixedThis == 0) break;
    }
    return fixed;
}

float removeHum (juce::AudioBuffer<float>& a, double sr, int base, int harmonics, float amount, int& used)
{
    used = 0;
    const int n = a.getNumSamples();
    if (n < (int) (3 * sr)) return 0;
    // 0) señal mono rebajada a ~4 kHz (los armónicos del zumbido que importan están por debajo de 1,8 kHz)
    const int D = juce::jmax (1, (int) std::floor (sr / 4000.0));
    const double fd = sr / D;
    std::vector<float> mono ((size_t) n);
    for (int i = 0; i < n; ++i) { float v = 0; for (int c = 0; c < a.getNumChannels(); ++c) v += a.getSample (c, i); mono[(size_t) i] = v; }
    std::vector<float> dec;
    {
        std::vector<double> cs ((size_t) n + 1, 0.0);
        for (int i = 0; i < n; ++i) cs[(size_t) i + 1] = cs[(size_t) i] + mono[(size_t) i];
        std::vector<float> m1 ((size_t) n);
        for (int i = 0; i < n; ++i) { const int l0 = juce::jmax (0, i - D / 2), l1 = juce::jmin (n, i + D / 2 + 1); m1[(size_t) i] = (float) ((cs[(size_t) l1] - cs[(size_t) l0]) / (l1 - l0)); }
        for (int i = 0; i < n; i += D) dec.push_back (m1[(size_t) i]);
    }
    const int nd = (int) dec.size();
    // 1) un espectro muy fino de toda la grabación (hasta ~4 min): lo coherente (el zumbido, siempre en fase) sale
    //    como una raya finísima; la música, que cambia, se reparte
    const int use = juce::jmin (nd, 1 << 20);
    const int order = juce::jmin (22, orderOf (use) + 1), F = 1 << order;
    std::vector<float> P;
    {
        juce::dsp::FFT fft (order);
        std::vector<float> buf ((size_t) F * 2, 0.0f);
        for (int i = 0; i < use; ++i) buf[(size_t) i] = dec[(size_t) i] * (0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * i / (use - 1)));
        fft.performFrequencyOnlyForwardTransform (buf.data());
        P.assign (buf.begin(), buf.begin() + F / 2);
        for (auto& v : P) v *= v;
    }
    const double binHz = fd / F;
    auto peakAt = [&] (double hz)
    {
        const int c = (int) std::lround (hz / binHz);
        if (c < 2 || c + 2 >= F / 2) return 0.0f;
        return std::max ({ P[(size_t) c - 1], P[(size_t) c], P[(size_t) c + 1] });
    };
    auto prominence = [&] (double hz)
    {
        float nb[16]; int m = 0;
        for (int d = 0; d < 8; ++d)
        {
            const double off = 0.6 + d * 0.35;   // vecinos de 0,6 a 3 Hz
            nb[m++] = peakAt (hz - off); nb[m++] = peakAt (hz + off);
        }
        std::nth_element (nb, nb + 8, nb + 16);
        return 10.0 * std::log10 ((peakAt (hz) + 1e-20) / (nb[8] + 1e-20));
    };
    double bestF = 0, bestS = 0;
    for (int b : { 50, 60 })
    {
        if (base != 0 && base != b) continue;
        for (double f = b - 0.3; f <= b + 0.3; f += binHz * 0.5)
        {
            double sc = 0;
            for (int h = 1; h <= 6 && f * h < fd * 0.45; ++h) sc += juce::jmax (0.0, prominence (f * h));
            if (sc > bestS) { bestS = sc; bestF = f; }
        }
    }
    if (bestF <= 0) return 0;
    std::vector<int> hs;
    for (int h = 1; h <= harmonics && bestF * h < fd * 0.45; ++h)
        if (prominence (bestF * h) > 10.0) hs.push_back (h);
    if (hs.size() < 2 && ! (hs.size() == 1 && prominence (bestF * hs[0]) > 20.0)) return 0;

    // 2) frecuencia de cada tramo de 6 s (la red varía unas centésimas de Hz): la que da más energía coherente
    const int segLen = (int) (6.0 * fd), segHop = (int) (3.0 * fd);
    std::vector<double> segCentre, segF;
    std::vector<int> strong = hs;
    std::sort (strong.begin(), strong.end(), [&] (int x, int y) { return prominence (bestF * x) > prominence (bestF * y); });
    if (strong.size() > 3) strong.resize (3);
    for (int s0 = 0; s0 < nd; s0 += segHop)
    {
        const int s1 = juce::jmin (nd, s0 + segLen);
        if (s1 - s0 < segLen / 2 && ! segF.empty()) break;
        double bf = bestF, bv = -1;
        for (double f = bestF - 0.06; f <= bestF + 0.06; f += 0.003)
        {
            double e = 0;
            for (int h : strong)
            {
                // Goertzel
                const double w = 2 * kPi * f * h / fd, cw = 2 * std::cos (w);
                double q1 = 0, q2 = 0;
                for (int i = s0; i < s1; ++i) { const double q0 = cw * q1 - q2 + dec[(size_t) i]; q2 = q1; q1 = q0; }
                e += q1 * q1 + q2 * q2 - cw * q1 * q2;
            }
            if (e > bv) { bv = e; bf = f; }
        }
        segCentre.push_back ((s0 + s1) * 0.5 * D);
        segF.push_back (bf);
    }
    if (segF.size() >= 3)
    {
        auto med = segF;
        for (size_t i = 1; i + 1 < segF.size(); ++i) { double v[3] = { segF[i - 1], segF[i], segF[i + 1] }; std::sort (v, v + 3); med[i] = v[1]; }
        segF = med;
    }
    // 3) fase continua del zumbido, muestra a muestra
    std::vector<double> phase ((size_t) n);
    {
        double ph = 0; size_t k = 0;
        for (int q = 0; q < n; ++q)
        {
            while (k + 1 < segCentre.size() && segCentre[k + 1] < q) ++k;
            double f = segF[k];
            if (k + 1 < segCentre.size() && q >= segCentre[k])
            {
                const double t = (q - segCentre[k]) / (segCentre[k + 1] - segCentre[k]);
                f = segF[k] + (segF[k + 1] - segF[k]) * juce::jlimit (0.0, 1.0, t);
            }
            ph += 2 * kPi * f / sr;
            phase[(size_t) q] = ph;
        }
    }
    double fm = 0; for (double f : segF) fm += f;
    bestF = fm / juce::jmax ((size_t) 1, segF.size());

    // 4) resta: amplitud y fase de cada armónico por bloques de 1 s, promediadas (en complejo) con los 5 bloques de
    //    cada lado: el zumbido es coherente y queda; lo que aporta la música en esa frecuencia se cancela
    const int Lb = (int) sr, hop = Lb / 2;
    std::vector<float> win ((size_t) Lb);
    for (int i = 0; i < Lb; ++i) win[(size_t) i] = (float) (0.5 - 0.5 * std::cos (2 * kPi * i / Lb));   // Hann periódica: suma 1 al 50 %
    const double wsum = std::accumulate (win.begin(), win.end(), 0.0);
    std::vector<int> starts;
    for (int s0 = -hop; s0 < n; s0 += hop) starts.push_back (s0);
    for (int c = 0; c < a.getNumChannels(); ++c)
    {
        float* x = a.getWritePointer (c);
        std::vector<std::vector<std::complex<double>>> amps (starts.size(), std::vector<std::complex<double>> (hs.size()));
        for (size_t bI = 0; bI < starts.size(); ++bI)
            for (int i = 0; i < Lb; ++i)
            {
                const int q = starts[bI] + i;
                if (q < 0 || q >= n) continue;
                const double v = win[(size_t) i] * x[q];
                const double ph = phase[(size_t) q];
                for (size_t hi = 0; hi < hs.size(); ++hi) amps[bI][hi] += v * std::polar (1.0, -hs[hi] * ph);
            }
        for (auto& v : amps) for (auto& z : v) z *= 2.0 / wsum;
        const int K = 12;   // ±12 s: el zumbido no cambia en ese tiempo; la música sí
        auto avg = amps;
        for (size_t bI = 0; bI < amps.size(); ++bI)
            for (size_t hi = 0; hi < hs.size(); ++hi)
            {
                std::complex<double> acc = 0; int cnt = 0;
                for (int d = -K; d <= K; ++d) { const int q = (int) bI + d; if (q >= 0 && q < (int) amps.size()) { acc += amps[(size_t) q][hi]; ++cnt; } }
                avg[bI][hi] = acc / (double) juce::jmax (1, cnt);
            }
        std::vector<float> hum ((size_t) n, 0.0f);
        for (size_t bI = 0; bI < starts.size(); ++bI)
            for (int i = 0; i < Lb; ++i)
            {
                const int q = starts[bI] + i;
                if (q < 0 || q >= n) continue;
                double v = 0;
                for (size_t hi = 0; hi < hs.size(); ++hi)
                {
                    const auto A = avg[bI][hi];
                    const double ph = hs[hi] * phase[(size_t) q];
                    v += A.real() * std::cos (ph) - A.imag() * std::sin (ph);
                }
                hum[(size_t) q] += win[(size_t) i] * (float) v;
            }
        const float k = juce::jlimit (0.0f, 1.0f, amount / 100.0f);
        for (int i = 0; i < n; ++i) x[i] -= k * hum[(size_t) i];
    }
    used = (int) hs.size();
    return (float) bestF;
}

void highPass (juce::AudioBuffer<float>& a, double sr, float hz, int order)
{
    applyResponse (a, sr, [hz, order] (double f) { return -10.0 * std::log10 (1.0 + std::pow (hz / juce::jmax (1.0, f), 2.0 * order)); }, 16384);
}

std::vector<float> learnNoise (const juce::AudioBuffer<float>& a, double sr, int start, int end)
{
    Stft st (sr);
    start = juce::jlimit (0, a.getNumSamples(), start); end = juce::jlimit (start, a.getNumSamples(), end);
    std::vector<float> prof ((size_t) st.N / 2 + 1, 0.0f);
    if (end - start < st.N) return {};
    juce::dsp::FFT fft (st.order);
    std::vector<float> buf ((size_t) st.N * 2);
    int frames = 0;
    for (int s = start; s + st.N <= end; s += st.hop, ++frames)
        for (int c = 0; c < a.getNumChannels(); ++c)
        {
            // potencia media de los canales (cada canal se limpia por separado con este perfil)
            for (int i = 0; i < st.N; ++i) buf[(size_t) i] = a.getSample (c, s + i) * st.win[(size_t) i];
            std::fill (buf.begin() + st.N, buf.end(), 0.0f);
            fft.performRealOnlyForwardTransform (buf.data());
            for (int k = 0; k <= st.N / 2; ++k)
                prof[(size_t) k] += (buf[(size_t) k * 2] * buf[(size_t) k * 2] + buf[(size_t) k * 2 + 1] * buf[(size_t) k * 2 + 1]) / (float) a.getNumChannels();
        }
    for (auto& v : prof) v /= (float) juce::jmax (1, frames);
    return prof;
}

std::vector<float> estimateNoise (const juce::AudioBuffer<float>& a, double sr)
{
    // las ventanas de 0,1 s más tranquilas (el 8 %), unidas, son el «silencio» de la grabación
    const int n = a.getNumSamples(), fr = juce::jmax (1, (int) (0.1 * sr));
    std::vector<std::pair<double, int>> e;
    for (int s = 0; s + fr <= n; s += fr)
    {
        double acc = 0;
        for (int c = 0; c < a.getNumChannels(); ++c) { const float* x = a.getReadPointer (c); for (int i = s; i < s + fr; ++i) acc += (double) x[i] * x[i]; }
        if (acc > 0) e.push_back ({ acc, s });
    }
    if (e.size() < 10) return {};
    std::sort (e.begin(), e.end());
    const size_t take = juce::jmax ((size_t) 6, e.size() * 8 / 100);
    std::vector<int> starts;
    for (size_t i = 0; i < juce::jmin (take, e.size()); ++i) starts.push_back (e[i].second);
    std::sort (starts.begin(), starts.end());
    juce::AudioBuffer<float> q (a.getNumChannels(), (int) starts.size() * fr);
    for (size_t i = 0; i < starts.size(); ++i)
        for (int c = 0; c < a.getNumChannels(); ++c) q.copyFrom (c, (int) i * fr, a, c, starts[i], fr);
    return learnNoise (q, sr, 0, q.getNumSamples());
}

void denoise (juce::AudioBuffer<float>& a, double sr, float reductionDb, float smoothing, float sensDb,
              const std::vector<float>& profileIn, double profileRate, float& beforeDb, float& afterDb, const Cancel& cancel)
{
    // Dos pasadas sin guardar todo el espectro (una cara de 25 minutos cabe en poca memoria):
    //   1) energía de cada ventana → las más tranquilas dan el perfil de ruido (si no se aprendió uno)
    //   2) supresión ventana a ventana y suma con solape
    Stft st (sr);
    const int n = a.getNumSamples(), N = st.N, hop = st.hop, K = N / 2 + 1;
    if (n < N * 4) return;
    juce::dsp::FFT fft (st.order);
    const int frames = (n + N) / hop;
    const double gmin = std::pow (10.0, -juce::jlimit (0.0f, 40.0f, reductionDb) / 20.0);
    const double alpha = 0.92 + 0.07 * juce::jlimit (0.0f, 100.0f, smoothing) / 100.0;
    const double sens = std::pow (10.0, sensDb / 10.0);
    double accBefore = 0, accAfter = 0;
    std::vector<float> buf ((size_t) N * 2);
    auto analyse = [&] (const float* x, int f)
    {
        const int s = f * hop - N;
        for (int i = 0; i < N; ++i) { const int q = s + i; buf[(size_t) i] = (q >= 0 && q < n ? x[q] : 0.0f) * st.win[(size_t) i]; }
        std::fill (buf.begin() + N, buf.end(), 0.0f);
        fft.performRealOnlyForwardTransform (buf.data());
    };
    for (int c = 0; c < a.getNumChannels(); ++c)
    {
        float* x = a.getWritePointer (c);
        std::vector<double> noise ((size_t) K, 0.0);
        std::vector<int> quiet;
        {
            std::vector<double> frameE ((size_t) frames, 0.0);
            for (int f = 0; f < frames; ++f)
            {
                if ((f & 255) == 0 && cancel && cancel()) return;
                analyse (x, f);
                double e = 0; for (int k = 0; k < K; ++k) e += (double) buf[(size_t) k * 2] * buf[(size_t) k * 2] + (double) buf[(size_t) k * 2 + 1] * buf[(size_t) k * 2 + 1];
                frameE[(size_t) f] = e;
            }
            std::vector<int> idx;
            for (int f = 2; f < frames - 2; ++f) if (frameE[(size_t) f] > 0) idx.push_back (f);
            std::sort (idx.begin(), idx.end(), [&] (int p, int q) { return frameE[(size_t) p] < frameE[(size_t) q]; });
            const int take = juce::jmin ((int) idx.size(), juce::jmax (8, (int) idx.size() * 8 / 100));
            quiet.assign (idx.begin(), idx.begin() + take);
            std::sort (quiet.begin(), quiet.end());
        }
        if (! profileIn.empty())
        {
            // el perfil se aprendió con otro tamaño de ventana o a otra frecuencia: se busca por frecuencia y se
            // escala por el tamaño de ventana (la potencia de un ruido por banda crece con N)
            const int Kp = (int) profileIn.size(), Np = (Kp - 1) * 2;
            const double pr = profileRate > 0 ? profileRate : sr;
            for (int k = 0; k < K; ++k)
            {
                const double hz = k * sr / N;
                const int i0 = juce::jlimit (0, Kp - 1, (int) std::lround (hz / (pr / Np)));
                noise[(size_t) k] = profileIn[(size_t) i0] * ((double) N / Np);
            }
        }
        else
        {
            // por banda, la mediana de las ventanas tranquilas (×1,44: de mediana a media en un ruido): una nota
            // que se cuele entre las tranquilas no infla el perfil
            std::vector<std::vector<float>> qp ((size_t) K);
            for (auto& v : qp) v.reserve (quiet.size());
            for (int f : quiet)
            {
                analyse (x, f);
                for (int k = 0; k < K; ++k) qp[(size_t) k].push_back (buf[(size_t) k * 2] * buf[(size_t) k * 2] + buf[(size_t) k * 2 + 1] * buf[(size_t) k * 2 + 1]);
            }
            for (int k = 0; k < K; ++k)
            {
                auto& v = qp[(size_t) k];
                if (v.empty()) continue;
                std::nth_element (v.begin(), v.begin() + (long) v.size() / 2, v.end());
                noise[(size_t) k] = v[v.size() / 2] * 1.4427;
            }
        }
        for (auto& v : noise) v = v * sens + 1e-20;
        // el ruido de fondo antes y después se mide igual: la mediana de la energía de las ventanas más tranquilas
        // (antes se comparaba el perfil con la media de después, y en un CD casi sin ruido, donde las ventanas
        // «tranquilas» llevan algo de música, el informe decía que el ruido había subido)
        std::vector<double> quietBefore, quietAfter;
        // supresión (MMSE-LSA de Ephraim y Malah, con estimación «decision-directed»)
        std::vector<double> prevG ((size_t) K, 1.0), prevGamma ((size_t) K, 1.0), G ((size_t) K);
        std::vector<float> out ((size_t) n, 0.0f);
        size_t qi = 0;
        for (int f = 0; f < frames; ++f)
        {
            if ((f & 63) == 0 && cancel && cancel()) return;
            analyse (x, f);
            for (int k = 0; k < K; ++k)
            {
                const double pw = (double) buf[(size_t) k * 2] * buf[(size_t) k * 2] + (double) buf[(size_t) k * 2 + 1] * buf[(size_t) k * 2 + 1];
                const double gamma = juce::jlimit (1e-3, 1e4, pw / noise[(size_t) k]);
                const double xi = juce::jmax (1e-3, alpha * prevG[(size_t) k] * prevG[(size_t) k] * prevGamma[(size_t) k] + (1 - alpha) * std::max (gamma - 1.0, 0.0));
                const double v = xi * gamma / (1 + xi);
                const double g = juce::jlimit (gmin, 1.0, xi / (1 + xi) * std::exp (0.5 * expint (v)));
                G[(size_t) k] = g;
                prevG[(size_t) k] = g; prevGamma[(size_t) k] = gamma;
            }
            const bool isQuiet = qi < quiet.size() && quiet[qi] == f;
            if (isQuiet) ++qi;
            double eAfter = 0;
            if (isQuiet) { double eb = 0; for (int k = 1; k < K; ++k) eb += (double) buf[(size_t) k * 2] * buf[(size_t) k * 2] + (double) buf[(size_t) k * 2 + 1] * buf[(size_t) k * 2 + 1]; quietBefore.push_back (eb); }
            // suavizado entre bandas vecinas: menos «pajaritos» metálicos
            for (int k = 0; k < K; ++k)
            {
                const double gs = (k == 0 || k == K - 1) ? G[(size_t) k] : 0.25 * G[(size_t) k - 1] + 0.5 * G[(size_t) k] + 0.25 * G[(size_t) k + 1];
                buf[(size_t) k * 2] *= (float) gs; buf[(size_t) k * 2 + 1] *= (float) gs;
                if (isQuiet && k > 0) eAfter += (double) buf[(size_t) k * 2] * buf[(size_t) k * 2] + (double) buf[(size_t) k * 2 + 1] * buf[(size_t) k * 2 + 1];
            }
            buf[1] = 0; buf[(size_t) (K - 1) * 2 + 1] = 0;
            if (isQuiet) quietAfter.push_back (eAfter);
            fft.performRealOnlyInverseTransform (buf.data());
            const int s = f * hop - N;
            for (int i = 0; i < N; ++i)
            {
                const int q = s + i;
                if (q >= 0 && q < n) out[(size_t) q] += buf[(size_t) i] * st.win[(size_t) i] * 0.5f;   // raíz de Hann ×2 con salto N/4: suma 2
            }
        }
        std::copy (out.begin(), out.end(), x);
        auto median = [] (std::vector<double> v) { if (v.empty()) return 0.0; std::nth_element (v.begin(), v.begin() + (long) v.size() / 2, v.end()); return v[v.size() / 2]; };
        accBefore += median (quietBefore);
        accAfter += median (quietAfter);
    }
    const int ch = juce::jmax (1, a.getNumChannels());
    beforeDb = (float) (10.0 * std::log10 (accBefore / ch / ((double) N * N / 4.0) + 1e-20));
    afterDb = (float) (10.0 * std::log10 (accAfter / ch / ((double) N * N / 4.0) + 1e-20));
}

void spectralRepair (juce::AudioBuffer<float>& a, double sr, const SpectralRegion& r)
{
    Stft st (sr);
    const int n = a.getNumSamples(), N = st.N, hop = st.hop, K = N / 2 + 1;
    const int s0 = juce::jlimit (0, n, (int) (r.t0 * sr)), s1 = juce::jlimit (0, n, (int) (r.t1 * sr));
    if (s1 - s0 < 16) return;
    const int c0 = juce::jmax (0, s0 - 4 * N), c1 = juce::jmin (n, s1 + 4 * N);
    const int len = c1 - c0;
    juce::dsp::FFT fft (st.order);
    const int k0 = juce::jlimit (0, K - 1, (int) (r.f0 / sr * N)), k1 = juce::jlimit (0, K - 1, (int) std::ceil (r.f1 / sr * N));
    for (int c = 0; c < a.getNumChannels(); ++c)
    {
        float* x = a.getWritePointer (c) + c0;
        const int frames = (len + N) / hop;
        std::vector<std::vector<std::complex<float>>> X ((size_t) frames, std::vector<std::complex<float>> ((size_t) K));
        std::vector<float> buf ((size_t) N * 2);
        for (int f = 0; f < frames; ++f)
        {
            const int s = f * hop - N;
            for (int i = 0; i < N; ++i) { const int q = s + i; buf[(size_t) i] = (q >= 0 && q < len ? x[q] : 0.0f) * st.win[(size_t) i]; }
            std::fill (buf.begin() + N, buf.end(), 0.0f);
            fft.performRealOnlyForwardTransform (buf.data());
            for (int k = 0; k < K; ++k) X[(size_t) f][(size_t) k] = { buf[(size_t) k * 2], buf[(size_t) k * 2 + 1] };
        }
        // ventanas que tocan la zona: su magnitud se reemplaza por la interpolación entre antes y después
        auto frameOf = [&] (int sample) { return (sample - c0 + N) / hop; };
        const int fa = juce::jlimit (0, frames - 1, frameOf (s0) - 2), fb = juce::jlimit (0, frames - 1, frameOf (s1) + 2);
        const int ref0 = juce::jmax (0, fa - 3), ref1 = juce::jmin (frames - 1, fb + 3);
        for (int k = k0; k <= k1; ++k)
        {
            auto meanMag = [&] (int f0, int f1) { double s = 0; int c2 = 0; for (int f = f0; f <= f1; ++f) { s += std::abs (X[(size_t) f][(size_t) k]); ++c2; } return s / juce::jmax (1, c2); };
            const double mA = meanMag (ref0, juce::jmax (ref0, fa - 1)), mB = meanMag (juce::jmin (ref1, fb + 1), ref1);
            for (int f = fa; f <= fb; ++f)
            {
                const double t = fb > fa ? (double) (f - fa) / (fb - fa) : 0.5;
                const double target = mA + (mB - mA) * t;
                const double mag = std::abs (X[(size_t) f][(size_t) k]);
                if (mag > target && mag > 0) X[(size_t) f][(size_t) k] *= (float) (target / mag);
            }
        }
        std::vector<float> out ((size_t) len, 0.0f);
        for (int f = 0; f < frames; ++f)
        {
            for (int k = 0; k < K; ++k) { buf[(size_t) k * 2] = X[(size_t) f][(size_t) k].real(); buf[(size_t) k * 2 + 1] = X[(size_t) f][(size_t) k].imag(); }
            for (int k = K; k < N; ++k) { buf[(size_t) k * 2] = 0; buf[(size_t) k * 2 + 1] = 0; }
            fft.performRealOnlyInverseTransform (buf.data());
            const int s = f * hop - N;
            for (int i = 0; i < N; ++i) { const int q = s + i; if (q >= 0 && q < len) out[(size_t) q] += buf[(size_t) i] * st.win[(size_t) i] * 0.5f; }
        }
        // solo se cambia la zona (con 2 ventanas de margen), el resto queda idéntico
        const int m0 = juce::jmax (0, s0 - c0 - 2 * N), m1 = juce::jmin (len, s1 - c0 + 2 * N);
        for (int i = m0; i < m1; ++i)
        {
            const float fade = juce::jlimit (0.0f, 1.0f, juce::jmin ((float) (i - m0) / N, (float) (m1 - i) / N));
            x[i] = x[i] * (1.0f - fade) + out[(size_t) i] * fade;
        }
    }
}

// ========================================================================================== velocidad
void changeSpeed (juce::AudioBuffer<float>& a, double, float cents)
{
    if (std::abs (cents) < 0.05f) return;
    const double r = std::pow (2.0, cents / 1200.0);
    resample (a, [r] (double) { return r; }, juce::jmin (1.0, 1.0 / r) * 0.97);
}

float estimateTuningCents (const juce::AudioBuffer<float>& a, double sr)
{
    const int n = a.getNumSamples();
    constexpr int order = 14, N = 1 << order;
    if (n < N * 2) return 0;
    juce::dsp::FFT fft (order);
    std::vector<float> buf ((size_t) N * 2);
    double sx = 0, sy = 0;
    const int step = juce::jmax (N, (n - N) / 60);
    for (int s = 0; s + N <= n; s += step)
    {
        for (int i = 0; i < N; ++i)
        {
            const float w = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * i / (N - 1));
            float v = 0; for (int c = 0; c < a.getNumChannels(); ++c) v += a.getSample (c, s + i);
            buf[(size_t) i] = v * w;
        }
        std::fill (buf.begin() + N, buf.end(), 0.0f);
        fft.performFrequencyOnlyForwardTransform (buf.data());
        float mx = 0; for (int k = 0; k < N / 2; ++k) mx = std::max (mx, buf[(size_t) k]);
        for (int k = 2; k + 2 < N / 2; ++k)
        {
            const float m = buf[(size_t) k];
            if (m < mx * 0.05f || m <= buf[(size_t) k - 1] || m < buf[(size_t) k + 1]) continue;
            const double hz = k * sr / N;
            if (hz < 80 || hz > 4000) continue;
            const double y0 = std::log (buf[(size_t) k - 1] + 1e-9), y1 = std::log (m + 1e-9), y2 = std::log (buf[(size_t) k + 1] + 1e-9);
            const double den = y0 - 2 * y1 + y2;
            const double f = (k + (std::abs (den) > 1e-12 ? 0.5 * (y0 - y2) / den : 0.0)) * sr / N;
            const double cents = 1200.0 * std::log2 (f / 440.0);
            const double ang = 2 * kPi * cents / 100.0;   // desviación respecto a la nota más cercana (circular)
            sx += m * std::cos (ang); sy += m * std::sin (ang);
        }
    }
    if (sx == 0 && sy == 0) return 0;
    return (float) (std::atan2 (sy, sx) / (2 * kPi) * 100.0);
}

std::vector<float> measureSpeedCurve (const juce::AudioBuffer<float>& a, double sr, double& fps)
{
    const int n = a.getNumSamples();
    const int N = sr > 70000 ? 4096 : 2048, order = orderOf (N), hop = N / 16;
    fps = sr / hop;
    std::vector<float> out;
    if (n < N * 4) return out;
    juce::dsp::FFT fft (order);
    std::vector<float> buf ((size_t) N * 2), win ((size_t) N);
    for (int i = 0; i < N; ++i) win[(size_t) i] = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * i / (N - 1));
    std::vector<double> prev, cur;
    std::vector<double> dlog;
    for (int s = 0; s + N <= n; s += hop)
    {
        for (int i = 0; i < N; ++i)
        {
            float v = 0; for (int c = 0; c < a.getNumChannels(); ++c) v += a.getSample (c, s + i);
            buf[(size_t) i] = v * win[(size_t) i];
        }
        std::fill (buf.begin() + N, buf.end(), 0.0f);
        fft.performFrequencyOnlyForwardTransform (buf.data());
        cur.clear();
        float mx = 0;
        for (int k = 0; k < N / 2; ++k) mx = std::max (mx, buf[(size_t) k]);
        const int k0 = (int) (250.0 * N / sr), k1 = juce::jmin (N / 2 - 2, (int) (6000.0 * N / sr));
        for (int k = juce::jmax (2, k0); k < k1; ++k)
        {
            const float m = buf[(size_t) k];
            if (m < mx * 0.02f || m <= buf[(size_t) k - 1] || m < buf[(size_t) k + 1] || m < 3.0f * buf[(size_t) k - 2] || m < 3.0f * buf[(size_t) k + 2]) continue;
            const double y0 = std::log (buf[(size_t) k - 1] + 1e-9), y1 = std::log (m + 1e-9), y2 = std::log (buf[(size_t) k + 1] + 1e-9);
            const double den = y0 - 2 * y1 + y2;
            cur.push_back (k + (std::abs (den) > 1e-12 ? 0.5 * (y0 - y2) / den : 0.0));
        }
        double d = 0;
        if (! prev.empty() && ! cur.empty())
        {
            std::vector<double> r;
            for (double f : cur)
            {
                double best = 1e9, bf = 0;
                for (double g : prev) if (std::abs (f - g) < best) { best = std::abs (f - g); bf = g; }
                if (bf > 0 && best / bf < 0.012) r.push_back (std::log (f / bf));
            }
            if (r.size() >= 3)
            {
                std::nth_element (r.begin(), r.begin() + (long) r.size() / 2, r.end());
                d = r[r.size() / 2];
            }
        }
        dlog.push_back (d);
        prev = cur;
    }
    // se integra: logaritmo de la velocidad en cada ventana; se quita la deriva lenta (> 4 s)
    std::vector<double> lv (dlog.size());
    double acc = 0;
    for (size_t i = 0; i < dlog.size(); ++i) { acc += dlog[i]; lv[i] = acc; }
    const int W = juce::jmax (3, (int) (4.0 * fps));
    std::vector<double> cs (lv.size() + 1, 0.0);
    for (size_t i = 0; i < lv.size(); ++i) cs[i + 1] = cs[i] + lv[i];
    out.resize (lv.size());
    for (int i = 0; i < (int) lv.size(); ++i)
    {
        const int l0 = juce::jmax (0, i - W / 2), l1 = juce::jmin ((int) lv.size(), i + W / 2 + 1);
        const double m = (cs[(size_t) l1] - cs[(size_t) l0]) / (l1 - l0);
        out[(size_t) i] = (float) std::expm1 (lv[(size_t) i] - m);
    }
    return out;
}

float correctWowFlutter (juce::AudioBuffer<float>& a, double sr, float amount, const Cancel& cancel)
{
    double fps = 0;
    auto curve = measureSpeedCurve (a, sr, fps);
    if (curve.size() < 8 || (cancel && cancel())) return 0;
    // suavizado ligero (3 ventanas) y límite: el lloro real no pasa de ±3 %
    std::vector<float> v (curve.size());
    float peak = 0;
    for (size_t i = 0; i < curve.size(); ++i)
    {
        const float s = (curve[i > 0 ? i - 1 : i] + curve[i] + curve[i + 1 < curve.size() ? i + 1 : i]) / 3.0f;
        v[i] = juce::jlimit (-0.03f, 0.03f, s) * juce::jlimit (0.0f, 1.0f, amount / 100.0f);
        peak = std::max (peak, std::abs (v[i]));
    }
    const int N = sr > 70000 ? 4096 : 2048, hop = N / 16;
    const double centre = N / 2.0;
    resample (a, [&] (double pos)
    {
        const double fi = (pos - centre) / hop;
        const int i0 = juce::jlimit (0, (int) v.size() - 1, (int) std::floor (fi));
        const int i1 = juce::jmin ((int) v.size() - 1, i0 + 1);
        const double t = juce::jlimit (0.0, 1.0, fi - i0);
        const double sp = 1.0 + v[(size_t) i0] + (v[(size_t) i1] - v[(size_t) i0]) * t;   // velocidad a la que se grabó (>1 = rápido)
        return 1.0 / sp;
    }, 0.97);
    return peak * 100.0f;
}

// ========================================================================================= canciones
std::vector<std::pair<double, double>> findTracks (const juce::AudioBuffer<float>& a, double sr, float minGap, float minTrack)
{
    const int n = a.getNumSamples();
    const int fr = juce::jmax (1, (int) (0.05 * sr));
    std::vector<float> db;
    for (int s = 0; s + fr <= n; s += fr)
    {
        double e = 0;
        for (int c = 0; c < a.getNumChannels(); ++c) { const float* x = a.getReadPointer (c); for (int i = s; i < s + fr; ++i) e += (double) x[i] * x[i]; }
        db.push_back ((float) (10.0 * std::log10 (e / (fr * juce::jmax (1, a.getNumChannels())) + 1e-20)));
    }
    std::vector<std::pair<double, double>> out;
    if (db.size() < 20) return out;
    {
        // mediana de 0,45 s: los clics sueltos de un silencio no lo rompen
        std::vector<float> med (db.size());
        for (size_t i = 0; i < db.size(); ++i)
        {
            std::vector<float> w;
            for (int d = -4; d <= 4; ++d) { const int q = (int) i + d; if (q >= 0 && q < (int) db.size()) w.push_back (db[(size_t) q]); }
            std::nth_element (w.begin(), w.begin() + (long) w.size() / 2, w.end());
            med[i] = w[w.size() / 2];
        }
        db = med;
    }
    auto sorted = db;
    std::sort (sorted.begin(), sorted.end());
    const float floorDb = sorted[sorted.size() / 20], loud = sorted[sorted.size() * 9 / 10];
    const float thr = floorDb + juce::jmin (12.0f, (loud - floorDb) * 0.4f);
    const int gapFrames = (int) (minGap / 0.05f);
    std::vector<std::pair<int, int>> music;
    int i = 0;
    const int F = (int) db.size();
    while (i < F)
    {
        while (i < F && db[(size_t) i] < thr) ++i;
        if (i >= F) break;
        int j = i, quietRun = 0, lastLoud = i;
        while (j < F)
        {
            if (db[(size_t) j] < thr) { if (++quietRun >= gapFrames) break; }
            else { quietRun = 0; lastLoud = j; }
            ++j;
        }
        music.push_back ({ i, lastLoud + 1 });
        i = j;
    }
    // las piezas muy cortas (un aplauso, un ruido) se unen a la vecina
    for (size_t k = 0; k < music.size();)
    {
        const double len = (music[k].second - music[k].first) * 0.05;
        if (len < minTrack && music.size() > 1)
        {
            if (k > 0) music[k - 1].second = music[k].second; else music[k + 1].first = music[k].first;
            music.erase (music.begin() + (long) k);
        }
        else ++k;
    }
    for (const auto& [f0, f1] : music)
        out.push_back ({ juce::jmax (0.0, f0 * 0.05 - 0.25), juce::jmin (n / sr, f1 * 0.05 + 0.5) });
    return out;
}

juce::Image spectrogram (const juce::AudioBuffer<float>& a, double sr, int width, int height, double t0, double t1, float maxHz)
{
    juce::Image img (juce::Image::RGB, juce::jmax (1, width), juce::jmax (1, height), true);
    const int n = a.getNumSamples();
    if (n < 64 || t1 <= t0) return img;
    constexpr int order = 11, N = 1 << order;
    juce::dsp::FFT fft (order);
    std::vector<float> buf ((size_t) N * 2), win ((size_t) N);
    for (int i = 0; i < N; ++i) win[(size_t) i] = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * i / (N - 1));
    const double fLo = 30.0, fHi = juce::jmin ((double) maxHz, sr / 2);
    std::vector<int> rowBin ((size_t) height);
    for (int y = 0; y < height; ++y)
    {
        const double fr = fLo * std::pow (fHi / fLo, 1.0 - (y + 0.5) / height);
        rowBin[(size_t) y] = juce::jlimit (1, N / 2 - 1, (int) std::lround (fr * N / sr));
    }
    juce::Image::BitmapData bd (img, juce::Image::BitmapData::writeOnly);
    for (int x = 0; x < width; ++x)
    {
        const double t = t0 + (t1 - t0) * (x + 0.5) / width;
        const int s = (int) (t * sr) - N / 2;
        for (int i = 0; i < N; ++i)
        {
            const int q = s + i;
            float v = 0;
            if (q >= 0 && q < n) for (int c = 0; c < a.getNumChannels(); ++c) v += a.getSample (c, q);
            buf[(size_t) i] = v * win[(size_t) i];
        }
        std::fill (buf.begin() + N, buf.end(), 0.0f);
        fft.performFrequencyOnlyForwardTransform (buf.data());
        for (int y = 0; y < height; ++y)
        {
            const int b = rowBin[(size_t) y];
            const int b2 = y + 1 < height ? rowBin[(size_t) y + 1] : b;
            float m = 0;
            for (int k = juce::jmin (b, b2); k <= juce::jmax (b, b2); ++k) m = std::max (m, buf[(size_t) k]);
            const float db = 20.0f * std::log10 (m / (N * 0.25f) + 1e-9f);
            const float u = juce::jlimit (0.0f, 1.0f, (db + 100.0f) / 90.0f);
            // negro → violeta → naranja → amarillo
            const juce::Colour col = u < 0.4f ? juce::Colour (0xff05040a).interpolatedWith (juce::Colour (0xff5b1a8a), u / 0.4f)
                                   : u < 0.75f ? juce::Colour (0xff5b1a8a).interpolatedWith (juce::Colour (0xfff0702a), (u - 0.4f) / 0.35f)
                                               : juce::Colour (0xfff0702a).interpolatedWith (juce::Colour (0xfffff2a0), (u - 0.75f) / 0.25f);
            bd.setPixelColour (x, y, col);
        }
    }
    return img;
}

// ===================================================================================== proceso completo
bool process (juce::AudioBuffer<float>& audio, double sr, const Settings& s, Report& rep, juce::AudioBuffer<float>* removed, Progress progress, Cancel cancel)
{
    ensureStereo (audio);
    auto step = [&] (float f, const char* what) { if (progress) progress (f, U (what)); return ! (cancel && cancel()); };
    // ---- entrada
    if (s.dc) removeDc (audio, sr);
    if (! step (0.03f, "Curva del disco…")) return false;
    phonoEq (audio, sr, s.phonoMode, s.phonoCurve);
    if (s.dolby != 0) { if (! step (0.06f, "Decodificando Dolby…")) return false; dolbyDecode (audio, sr, s.dolby, s.dolbyLevelDb); }
    if (s.azimuth) { if (! step (0.09f, "Alineando los canales (azimut)…")) return false; rep.azimuthUs = alignAzimuth (audio, sr, true); }
    toMono (audio, sr, s.mono, rep.notes);
    if (s.balance) balanceChannels (audio);
    juce::AudioBuffer<float> before;
    if (removed != nullptr) before.makeCopyOf (audio);
    // ---- reparación
    if (s.declip) { if (! step (0.12f, "Reconstruyendo picos saturados…")) return false; rep.clippedRuns = declip (audio, sr, s.clipLevel); }
    if (s.declick) { if (! step (0.18f, "Quitando clics…")) return false; rep.clicks = declick (audio, sr, s.clickSens, s.clickMaxMs, false, cancel); }
    if (s.decrackle) { if (! step (0.36f, "Quitando la fritura…")) return false; rep.crackles = declick (audio, sr, s.crackle, s.clickMaxMs, true, cancel); }
    if (s.hum)
    {
        if (! step (0.5f, "Quitando el zumbido…")) return false;
        rep.humHz = removeHum (audio, sr, s.humBase, s.humHarmonics, s.humAmount, rep.humHarmonics);
        if (rep.humHz <= 0) rep.notes.add (U ("No se encontró zumbido eléctrico"));
    }
    if (s.rumble) { if (! step (0.56f, "Quitando el retumbe…")) return false; highPass (audio, sr, s.rumbleHz, 4); }
    if (s.denoise)
    {
        if (! step (0.6f, "Quitando el soplido y el ruido de fondo…")) return false;
        denoise (audio, sr, s.noiseReductionDb, s.noiseSmoothing, s.noiseSensitivity, s.noiseProfile, s.noiseProfileRate, rep.noiseBeforeDb, rep.noiseAfterDb, cancel);
    }
    for (const auto& r : s.regions) spectralRepair (audio, sr, r);
    if (cancel && cancel()) return false;
    if (removed != nullptr)
    {
        removed->setSize (audio.getNumChannels(), audio.getNumSamples());
        for (int c = 0; c < audio.getNumChannels(); ++c)
        {
            removed->copyFrom (c, 0, before, c, 0, audio.getNumSamples());
            removed->addFrom (c, 0, audio, c, 0, audio.getNumSamples(), -1.0f);
        }
    }
    // ---- velocidad
    if (std::abs (s.speedCents) > 0.05f) { if (! step (0.8f, "Corrigiendo la velocidad…")) return false; changeSpeed (audio, sr, s.speedCents); rep.speedCents = s.speedCents; }
    if (s.wowFlutter) { if (! step (0.84f, "Corrigiendo el lloro y el trémolo…")) return false; rep.wowPeakPct = correctWowFlutter (audio, sr, s.wowAmount, cancel); }
    // ---- final
    if (s.normalize)
    {
        if (! step (0.92f, "Ajustando el volumen…")) return false;
        const auto ld = analyzer::measureLoudness (audio, sr);
        if (ld.valid) audio.applyGain (juce::Decibels::decibelsToGain (juce::jlimit (-20.0f, 30.0f, s.targetLufs - ld.lufs)));
    }
    if (s.limiter) { if (! step (0.96f, "Limitador de pico real…")) return false; tone::truePeakLimit (audio, sr, s.ceilingDb); }
    step (1.0f, "Listo");
    return true;
}

// ========================================================================================= simulador
juce::AudioBuffer<float> testMusic (double sr, double seconds, unsigned seed)
{
    // música «tocada»: el tempo respira (±1,5 %) y cada golpe cae unos milisegundos antes o después, como en una
    // grabación real (una música repetida al milímetro tendría rayas exactas en el espectro que no son realistas)
    const int n = (int) (seconds * sr);
    juce::AudioBuffer<float> b (2, n);
    b.clear();
    std::mt19937 rng (seed);
    std::uniform_real_distribution<float> u (-1.0f, 1.0f);
    float* L = b.getWritePointer (0); float* R = b.getWritePointer (1);
    const int chords[4][3] = { { 0, 4, 7 }, { 5, 9, 12 }, { 7, 11, 14 }, { 0, 4, 7 } };
    const double rootHz = 196.0;
    // instantes de cada tiempo
    std::vector<double> beats;
    for (double t = 0, k = 0; t < seconds + 1; ++k)
    {
        beats.push_back (t + 0.006 * u (rng));
        t += 0.5 * (1.0 + 0.015 * std::sin (2 * kPi * k / 23.0));
    }
    std::vector<float> vel (beats.size());
    for (auto& v : vel) v = 0.8f + 0.2f * u (rng);
    double phase = 0, bassPh = 0;
    size_t bi = 0;
    for (int i = 0; i < n; ++i)
    {
        const double t = i / sr;
        while (bi + 1 < beats.size() && beats[bi + 1] <= t) ++bi;
        const double tbeat = t - beats[bi];
        const int beatNo = (int) bi;
        const int bar = (beatNo / 4) % 4;
        const double tb = t - beats[(size_t) (beatNo / 4) * 4];
        double l = 0, r = 0;
        const double env = std::min (1.0, tb * 20.0) * std::exp (-tb * 0.6);
        for (int k = 0; k < 3; ++k)
        {
            const double f = rootHz * std::pow (2.0, chords[bar][k] / 12.0) * (1.0 + 0.0008 * k);
            double v = 0;
            for (int h = 1; h <= 6; ++h) v += std::sin (2 * kPi * f * h * t + h + k) / (h * 1.3);
            l += v * env * 0.07 * (k == 0 ? 1.2 : 0.9); r += v * env * 0.07 * (k == 2 ? 1.2 : 0.9);
        }
        const double fb = rootHz / 4 * std::pow (2.0, chords[bar][0] / 12.0);
        bassPh += 2 * kPi * fb / sr;
        const double benv = std::min (1.0, tbeat * 60.0) * std::exp (-tbeat * 3.0) * vel[bi];
        const double bass = (std::sin (bassPh) + 0.3 * std::sin (2 * bassPh)) * benv * 0.22;
        l += bass; r += bass;
        const double mel = rootHz * 2 * std::pow (2.0, (double) ((beatNo / 1) % 5) * 2 / 12.0) * (1.0 + 0.003 * std::sin (2 * kPi * 5.5 * t));
        phase += 2 * kPi * mel / sr;
        const double voice = (std::sin (phase) + 0.4 * std::sin (2 * phase) + 0.2 * std::sin (3 * phase)) * 0.06;
        l += voice * 0.8; r += voice;
        const double kick = std::sin (2 * kPi * (50 + 80 * std::exp (-tbeat * 30)) * tbeat) * std::exp (-tbeat * 12) * 0.35 * vel[bi];
        const double snare = (beatNo % 4 == 1 || beatNo % 4 == 3) ? u (rng) * std::exp (-tbeat * 25) * 0.18 * vel[bi] : 0.0;
        const double th = std::fmod (tbeat, 0.25);
        const double hat = u (rng) * std::exp (-th * 80) * 0.04;
        l += kick + snare + hat; r += kick + snare * 0.9 + hat * 1.1;
        L[i] = (float) l; R[i] = (float) r;
    }
    return b;
}

void degrade (juce::AudioBuffer<float>& a, double sr, const Damage& d, unsigned seed, std::vector<bool>* clickMask)
{
    ensureStereo (a);
    std::mt19937 rng (seed);
    std::uniform_real_distribution<float> u (0.0f, 1.0f);
    std::normal_distribution<float> g (0.0f, 1.0f);
    // velocidad y lloro (cambian el tiempo: van primero)
    if (std::abs (d.speedCents) > 0.01f) changeSpeed (a, sr, d.speedCents);
    if (d.wowPct > 0 || d.flutterPct > 0)
    {
        const double w = d.wowPct / 100.0, fl = d.flutterPct / 100.0;
        resample (a, [&] (double pos) { const double t = pos / sr; return 1.0 + w * std::sin (2 * kPi * 0.55 * t) + fl * std::sin (2 * kPi * 7.3 * t + 1.0); }, 0.97);
    }
    const int n = a.getNumSamples();
    float* L = a.getWritePointer (0); float* R = a.getWritePointer (1);
    if (d.hfLossHz > 0)
    {
        const float k = (float) std::exp (-2 * kPi * d.hfLossHz / sr);
        float zl = 0, zr = 0;
        for (int i = 0; i < n; ++i) { zl = L[i] * (1 - k) + zl * k; zr = R[i] * (1 - k) + zr * k; L[i] = zl; R[i] = zr; }
    }
    if (d.azimuthUs != 0) fractionalDelay (R, n, d.azimuthUs * 1e-6 * sr);
    if (d.printThroughDb > -150)
    {
        const int off = (int) (1.5 * sr);
        const float gpt = juce::Decibels::decibelsToGain (d.printThroughDb);
        for (int i = 0; i + off < n; ++i) { L[i] += gpt * L[i + off]; R[i] += gpt * R[i + off]; }
    }
    if (d.dropouts > 0)
    {
        for (double t = 0; t < n / sr; t += -std::log (juce::jmax (1e-6f, u (rng))) / d.dropouts)
        {
            const int s = (int) (t * sr), len = (int) ((0.05 + 0.15 * u (rng)) * sr);
            const float depth = juce::Decibels::decibelsToGain (-6.0f - 9.0f * u (rng));
            for (int i = 0; i < len && s + i < n; ++i)
            {
                const float e = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * i / len);
                const float gg = 1.0f - (1.0f - depth) * e;
                L[s + i] *= gg; R[s + i] *= gg;
            }
        }
    }
    if (d.rumbleDb > -150)
    {
        const float k = (float) std::exp (-2 * kPi * 10.0 / sr);   // motor y alabeo del disco: < 15 Hz
        float z = 0, z2 = 0;
        std::vector<float> rb ((size_t) n);
        for (int i = 0; i < n; ++i) { z = g (rng) * (1 - k) + z * k; z2 = z * (1 - k) + z2 * k; rb[(size_t) i] = z2; }
        const float rms = rmsDb (rb.data(), n);
        const float gr = juce::Decibels::decibelsToGain (d.rumbleDb - rms);
        for (int i = 0; i < n; ++i) { L[i] += rb[(size_t) i] * gr; R[i] += rb[(size_t) i] * gr * 0.8f; }
    }
    if (d.humDb > -150)
    {
        std::vector<float> h ((size_t) n);
        double ph = 0;
        for (int i = 0; i < n; ++i)
        {
            const double t = i / sr;
            const double f = d.humHz * (1.0 + 0.0002 * std::sin (2 * kPi * 0.01 * t));   // la red varía unas centésimas, despacio
            ph += 2 * kPi * f / sr;
            double v = 0;
            for (int k = 1; k <= 9; ++k) v += std::sin (ph * k + k * 0.7) * ((k % 2) ? 1.0 : 0.5) / k;
            h[(size_t) i] = (float) v;
        }
        const float gh = juce::Decibels::decibelsToGain (d.humDb - rmsDb (h.data(), n));
        for (int i = 0; i < n; ++i) { L[i] += h[(size_t) i] * gh; R[i] += h[(size_t) i] * gh; }
    }
    if (d.hissDb > -150)
    {
        // soplido de cinta: ruido con más agudos (sube ~6 dB por encima de 3 kHz)
        for (int c = 0; c < 2; ++c)
        {
            std::vector<float> h ((size_t) n);
            float prev = 0;
            for (int i = 0; i < n; ++i) { const float w = g (rng); h[(size_t) i] = 0.5f * w + 0.5f * (w - prev); prev = w; }
            const float gh = juce::Decibels::decibelsToGain (d.hissDb - rmsDb (h.data(), n));
            float* x = a.getWritePointer (c);
            for (int i = 0; i < n; ++i) x[i] += h[(size_t) i] * gh;
        }
    }
    if (clickMask != nullptr) clickMask->assign ((size_t) n, false);
    auto addClick = [&] (int s, int len, float amp, float balR)
    {
        // un clic de aguja de verdad: un pico brusco y un trozo de ruido de banda ancha (el rayón) que se apaga
        // rápido, con algo de la resonancia de la cápsula; distinto en cada canal
        const float sign = u (rng) < 0.5f ? -1.0f : 1.0f;
        float zl = 0, zr = 0;
        for (int i = 0; i < len && s + i < n; ++i)
        {
            const float t = (float) i / juce::jmax (1, len);
            const float env = amp * std::exp (-t * 3.5f);
            const float spike = i < 2 ? sign * amp * (i == 0 ? 1.0f : -0.5f) : 0.0f;
            const float wl = g (rng), wr = g (rng);
            zl = 0.35f * zl + wl; zr = 0.35f * zr + wr;   // algo más de agudos que graves
            L[s + i] += spike + env * 0.45f * (wl - 0.35f * zl);
            R[s + i] += (spike + env * 0.45f * (wr - 0.35f * zr)) * balR;
            if (clickMask != nullptr) (*clickMask)[(size_t) (s + i)] = true;
        }
    };
    if (d.clicksPerSec > 0)
        for (double t = 0.2; t < n / sr - 0.2; t += -std::log (juce::jmax (1e-6f, u (rng))) / d.clicksPerSec)
            addClick ((int) (t * sr), juce::jmax (2, (int) ((0.0001 + 0.0015 * u (rng)) * sr)), 0.15f + 0.6f * u (rng), 0.3f + 0.9f * u (rng));
    if (d.crackle > 0)
    {
        const double rate = 300.0 * d.crackle;
        for (double t = 0.1; t < n / sr - 0.1; t += -std::log (juce::jmax (1e-6f, u (rng))) / rate)
            addClick ((int) (t * sr), 1 + (int) (u (rng) * 3), 0.01f + 0.06f * u (rng) * d.crackle, u (rng) * 1.5f);
    }
    if (d.clipGainDb > 0)
    {
        const float gc = juce::Decibels::decibelsToGain (d.clipGainDb);
        for (int c = 0; c < 2; ++c) { float* x = a.getWritePointer (c); for (int i = 0; i < n; ++i) x[i] = juce::jlimit (-1.0f, 1.0f, x[i] * gc); }
    }
}
} // namespace torna::restore
