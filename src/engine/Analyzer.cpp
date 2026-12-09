#include "Analyzer.h"
#include "ToneEq.h"
#include "dsp/Filters.h"
#include "FFmpeg.h"
#include "FFmpegLib.h"
#include <juce_dsp/juce_dsp.h>

namespace torna::beatgrid
{
juce::String encode (const std::vector<double>& b)
{
    // primer golpe y después las distancias en décimas de milisegundo (compacto en la biblioteca)
    if (b.size() < 2) return {};
    juce::String s (b[0], 4);
    for (size_t i = 1; i < b.size(); ++i) s << " " << (int) std::lround ((b[i] - b[i - 1]) * 10000.0);
    return s;
}
std::vector<double> decode (const juce::String& s)
{
    std::vector<double> b;
    const auto t = juce::StringArray::fromTokens (s, " ", "");
    if (t.size() < 2) return b;
    b.reserve ((size_t) t.size());
    double x = t[0].getDoubleValue(); b.push_back (x);
    for (int i = 1; i < t.size(); ++i) { const int d = t[i].getIntValue(); if (d <= 0) return {}; x += d / 10000.0; b.push_back (x); }
    return b;
}
} // namespace torna::beatgrid

namespace torna
{
juce::String keyName (int k)
{
    static const char* names[] = { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
    if (k < 0 || k > 23) return {};
    return juce::String (names[k % 12]) + (k >= 12 ? "m" : "");
}

juce::String keyCamelot (int k)
{
    static const int major[] = { 8, 3, 10, 5, 12, 7, 2, 9, 4, 11, 6, 1 };
    static const int minor[] = { 5, 12, 7, 2, 9, 4, 11, 6, 1, 8, 3, 10 };
    if (k < 0 || k > 23) return {};
    return k < 12 ? juce::String (major[k]) + "B" : juce::String (minor[k - 12]) + "A";
}
} // namespace torna

namespace torna::analyzer
{
/** FFmpeg: primero sus librerías dentro de TornaDJ (rápido); si no están o fallan, ffmpeg como programa aparte. */
static thread_local juce::String lastMethod;

static bool decodeWithFFmpeg (const juce::File& file, juce::AudioBuffer<float>& out, double& sampleRate, juce::String& error,
                              const std::atomic<bool>* cancel, double knownRate)
{
    if (ffmpeglib::available())
    {
        lastMethod = juce::String::fromUTF8 ("librerías de FFmpeg");
        if (ffmpeglib::decode (file, out, sampleRate, error, cancel) && out.getNumSamples() > 0) return true;
        if (cancel != nullptr && cancel->load()) return false;
    }
    lastMethod = juce::String::fromUTF8 ("ffmpeg (programa aparte)");
    return ffmpeg::available() && ffmpeg::decode (file, out, sampleRate, error, cancel, knownRate);
}

juce::String lastDecodeMethod() { return lastMethod; }

bool decodeFile (juce::AudioFormatManager& formats, const juce::File& file,
                 juce::AudioBuffer<float>& out, double& sampleRate, juce::String& error,
                 const std::atomic<bool>* cancel)
{
    // MP3, AAC, M4A… van primero por FFmpeg: el decodificador MP3 interno falla con algunos archivos
    // (VBR sin cabecera Xing, etiquetas ID3 enormes con carátula, cabeceras dañadas) y la canción
    // salía muda o sin onda. WAV, AIFF, FLAC y Ogg se leen directamente, que es más rápido.
    lastMethod = "JUCE";
    const bool native = file.hasFileExtension ("wav;wave;aif;aiff;flac;ogg");
    if (! native && (ffmpeglib::available() || ffmpeg::available()))
    {
        // si JUCE sabe la frecuencia del archivo (MP3), no hace falta preguntarle a ffprobe: en Windows cada
        // programa que se lanza tarda ~1 s y eso se notaba al cargar una canción o arrancar el automix
        double rate = 0.0;
        if (std::unique_ptr<juce::AudioFormatReader> peek (formats.createReaderFor (file)); peek != nullptr)
            rate = peek->sampleRate;
        if (decodeWithFFmpeg (file, out, sampleRate, error, cancel, rate) && out.getNumSamples() > 0) return true;
        if (cancel != nullptr && cancel->load()) return false;
    }
    lastMethod = "JUCE";
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
    if (reader == nullptr)
    {
        // cualquier otro formato (AAC, M4A, ALAC, Opus, WMA, APE, WavPack, vídeos…) a través de FFmpeg
        if (ffmpeglib::available() || ffmpeg::available()) return decodeWithFFmpeg (file, out, sampleRate, error, cancel, 0.0);
        error = juce::String::fromUTF8 ("Formato no compatible o archivo dañado (instala FFmpeg para abrir AAC, M4A, Opus, WMA…)");
        return false;
    }
    sampleRate = reader->sampleRate;
    const juce::int64 len = reader->lengthInSamples;
    if (sampleRate <= 0 || len <= 0) { error = "El archivo no contiene audio"; return false; }
    if (len > (juce::int64) (sampleRate * 60 * 45)) { error = juce::String::fromUTF8 ("La canción dura más de 45 minutos"); return false; }

    out.setSize (2, (int) len, false, true, false);
    constexpr int chunk = 1 << 16;
    for (juce::int64 p = 0; p < len; p += chunk)
    {
        if (cancel != nullptr && cancel->load()) { error = "Cancelado"; return false; }
        const int n = (int) juce::jmin ((juce::int64) chunk, len - p);
        reader->read (&out, (int) p, n, p, true, true);
    }
    if (reader->numChannels == 1) out.copyFrom (1, 0, out, 0, 0, (int) len);
    // un archivo que «abre» pero sale en silencio total suele ser un decodificado fallido: segunda opinión con FFmpeg
    if (out.getMagnitude (0, (int) len) < 1.0e-6f && (ffmpeglib::available() || ffmpeg::available()))
    {
        juce::AudioBuffer<float> alt; double altRate = 0; juce::String altError;
        if (decodeWithFFmpeg (file, alt, altRate, altError, cancel, 0.0) && alt.getMagnitude (0, alt.getNumSamples()) > 1.0e-6f)
        { out = std::move (alt); sampleRate = altRate; }
        else lastMethod = "JUCE";
    }
    return true;
}

std::vector<float> toMono (const juce::AudioBuffer<float>& audio)
{
    const int n = audio.getNumSamples();
    std::vector<float> m ((size_t) n);
    const float* l = audio.getReadPointer (0);
    const float* r = audio.getReadPointer (audio.getNumChannels() > 1 ? 1 : 0);
    for (int i = 0; i < n; ++i) m[(size_t) i] = 0.5f * (l[i] + r[i]);
    return m;
}

// ------------------------------------------------------------------------------------------------
std::vector<WaveBin> computeWave (const juce::AudioBuffer<float>& audio, double sr, double binsPerSecond)
{
    const int n = audio.getNumSamples();
    const double hop = sr / binsPerSecond;
    const size_t bins = (size_t) std::ceil (n / hop) + 1;
    std::vector<float> lo (bins), mi (bins), hi (bins), pk (bins);

    dsp::Svf lp1, lp2, hp1, hp2;
    lp1.set (200.0f, 0.707f, (float) sr); lp2.set (200.0f, 0.707f, (float) sr);
    hp1.set (2500.0f, 0.707f, (float) sr); hp2.set (2500.0f, 0.707f, (float) sr);
    const float* l = audio.getReadPointer (0);
    const float* r = audio.getReadPointer (1);

    for (int i = 0; i < n; ++i)
    {
        const float x = 0.5f * (l[i] + r[i]);
        const float a = lp2.lowpass (lp1.lowpass (x));
        const float h = hp2.highpass (hp1.highpass (x));
        const float m = x - a - h;
        const size_t b = (size_t) (i / hop);
        lo[b] = std::max (lo[b], std::abs (a));
        mi[b] = std::max (mi[b], std::abs (m));
        hi[b] = std::max (hi[b], std::abs (h));
        pk[b] = std::max (pk[b], std::max (std::abs (l[i]), std::abs (r[i])));
    }

    float mx = 1.0e-6f;
    for (auto v : pk) mx = std::max (mx, v);
    const float s = 255.0f / mx;
    std::vector<WaveBin> w (bins);
    for (size_t b = 0; b < bins; ++b)
    {
        auto q = [s] (float v) { return (uint8_t) juce::jlimit (0, 255, (int) std::lround (v * s)); };
        w[b] = { q (lo[b]), q (mi[b]), q (hi[b] * 1.6f), q (pk[b]) };
    }
    return w;
}

// ------------------------------------------------------------------------------------------------
bool detectBeat (const float* mono, int64_t n, double sr, double& bpmOut, double& firstBeatOut)
{
    bpmOut = 0; firstBeatOut = 0;
    const double dur = n / sr;
    if (dur < 6.0) return false;

    // Se analiza un tramo central de hasta 80 s (evita intros y finales sin ritmo).
    const double segDur = juce::jmin (dur, 80.0);
    const double segStart = juce::jmax (0.0, (dur - segDur) * 0.5);
    const int64_t s0 = (int64_t) (segStart * sr), len = (int64_t) (segDur * sr);

    // 1) envolvente de energía de graves a 200 cuadros por segundo
    constexpr double ER = 200.0;
    const double h = sr / ER;
    const int m = (int) (len / h);
    std::vector<float> env ((size_t) m), on ((size_t) m);
    dsp::Svf f1, f2;
    f1.set (150.0f, 0.707f, (float) sr); f2.set (150.0f, 0.707f, (float) sr);
    {
        int64_t idx = s0;
        for (int f = 0; f < m; ++f)
        {
            const int64_t e = s0 + (int64_t) ((f + 1) * h);
            double sum = 0; int cnt = 0;
            for (; idx < e && idx < n; ++idx, ++cnt) { const float v = f2.lowpass (f1.lowpass (mono[idx])); sum += v * v; }
            env[(size_t) f] = (float) std::sqrt (sum / juce::jmax (1, cnt));
        }
    }
    // 2) función de "ataques" (solo los aumentos de energía)
    for (int f = 1; f < m; ++f) on[(size_t) f] = std::max (0.0f, env[(size_t) f] - env[(size_t) f - 1]);

    // 3) autocorrelación entre 70 y 180 BPM (con refuerzo del doble de periodo)
    const int minL = (int) std::floor (ER * 60.0 / 180.0), maxL = (int) std::ceil (ER * 60.0 / 70.0);
    std::vector<double> ac ((size_t) (2 * maxL + 2), 0.0);
    for (int L = minL; L <= juce::jmin (2 * maxL + 1, m - 1); ++L)
    {
        double s = 0;
        for (int i = 0; i + L < m; ++i) s += (double) on[(size_t) i] * on[(size_t) (i + L)];
        ac[(size_t) L] = s;
    }
    double best = -1; int bestL = 0;
    for (int L = minL; L <= maxL; ++L)
    {
        const double sc = ac[(size_t) L] + 0.5 * ac[(size_t) (2 * L)];
        if (sc > best) { best = sc; bestL = L; }
    }
    if (best <= 0 || bestL == 0) return false;

    // 4) refinado fino: peine de impulsos sobre todo el tramo (tempo + fase a la vez)
    auto comb = [&] (double b, double& bestPh) {
        const double P = ER * 60.0 / b;
        double bs = -1;
        for (int ph = 0; ph < (int) P; ++ph)
        {
            double s = 0;
            for (double t = ph; t < m - 1; t += P)
            {
                const int k = (int) std::lround (t);
                if (k >= m) break;
                s += on[(size_t) k] + 0.5 * ((k > 0 ? on[(size_t) k - 1] : 0.0f) + (k + 1 < m ? on[(size_t) k + 1] : 0.0f));
            }
            if (s > bs) { bs = s; bestPh = ph; }
        }
        return bs;
    };
    const double bpm0 = ER * 60.0 / bestL;
    double bestScore = -1, bestB = bpm0, bestPh = 0;
    // búsqueda gruesa (±4 %) y después fina alrededor del mejor candidato
    for (double b = bpm0 * 0.96; b <= bpm0 * 1.04; b += 0.1)
    {
        double ph = 0;
        const double s = comb (b, ph);
        if (s > bestScore) { bestScore = s; bestB = b; bestPh = ph; }
    }
    const double coarse = bestB;
    for (double b = coarse - 0.12; b <= coarse + 0.12; b += 0.01)
    {
        double ph = 0;
        const double s = comb (b, ph);
        if (s > bestScore) { bestScore = s; bestB = b; bestPh = ph; }
    }
    if (std::abs (bestB - std::round (bestB)) < 0.15) { bestB = std::round (bestB); comb (bestB, bestPh); }

    const double beat = 60.0 / bestB;
    double fb = segStart + bestPh / ER;
    fb = std::fmod (fb, beat);
    if (fb < 0) fb += beat;
    bpmOut = std::round (bestB * 100.0) / 100.0;
    firstBeatOut = fb;
    return true;
}

// ------------------------------------------------------------------------------------------------
int detectKey (const float* mono, int64_t n, double sr)
{
    // diezma a ~11 kHz (con filtro anti-alias) para ganar resolución en graves
    const int D = sr >= 88000 ? 8 : (sr >= 44000 ? 4 : 2);
    const double dsr = sr / D;
    dsp::Svf a1, a2;
    a1.set ((float) (dsr * 0.4), 0.707f, (float) sr); a2.set ((float) (dsr * 0.4), 0.707f, (float) sr);
    std::vector<float> x;
    x.reserve ((size_t) (n / D + 1));
    for (int64_t i = 0; i < n; ++i)
    {
        const float v = a2.lowpass (a1.lowpass (mono[i]));
        if (i % D == 0) x.push_back (v);
    }

    constexpr int order = 13, N = 1 << order;
    if ((int) x.size() < N * 2) return -1;
    juce::dsp::FFT fft (order);
    std::vector<float> buf ((size_t) N * 2), win ((size_t) N);
    for (int i = 0; i < N; ++i) win[(size_t) i] = 0.5f - 0.5f * std::cos (2.0f * kPi * i / N);

    const int frames = (int) ((x.size() - N) / (N / 2));
    const int step = juce::jmax (1, frames / 300);   // como máximo ~300 ventanas
    std::array<double, 12> chroma {};
    for (int f = 0; f < frames; f += step)
    {
        const size_t o = (size_t) f * (N / 2);
        std::fill (buf.begin(), buf.end(), 0.0f);
        for (int i = 0; i < N; ++i) buf[(size_t) i] = x[o + (size_t) i] * win[(size_t) i];
        fft.performFrequencyOnlyForwardTransform (buf.data(), true);

        std::array<double, 12> fc {};
        double total = 0;
        const int b0 = (int) (60.0 * N / dsr), b1 = juce::jmin (N / 2 - 2, (int) (2100.0 * N / dsr));
        for (int b = juce::jmax (2, b0); b <= b1; ++b)
        {
            const float v = buf[(size_t) b];
            if (v <= buf[(size_t) b - 1] || v < buf[(size_t) b + 1]) continue;   // solo picos espectrales
            const double freq = b * dsr / N;
            const int midi = (int) std::lround (69.0 + 12.0 * std::log2 (freq / 440.0));
            const int pc = ((midi % 12) + 12) % 12;
            fc[(size_t) pc] += v;
            total += v;
        }
        if (total > 1.0e-9) for (int k = 0; k < 12; ++k) chroma[(size_t) k] += fc[(size_t) k] / total;
    }

    static constexpr double maj[12] = { 6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88 };
    static constexpr double mnr[12] = { 6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17 };
    auto pearson = [&] (const double* prof, int tonic) {
        double mx = 0, my = 0;
        for (int i = 0; i < 12; ++i) { mx += chroma[(size_t) i]; my += prof[i]; }
        mx /= 12; my /= 12;
        double sxy = 0, sxx = 0, syy = 0;
        for (int i = 0; i < 12; ++i)
        {
            const double a = chroma[(size_t) i] - mx, b = prof[(i - tonic + 12) % 12] - my;
            sxy += a * b; sxx += a * a; syy += b * b;
        }
        return sxy / std::sqrt (sxx * syy + 1.0e-12);
    };
    int bestK = -1; double best = -2;
    for (int t = 0; t < 12; ++t)
    {
        const double a = pearson (maj, t), b = pearson (mnr, t);
        if (a > best) { best = a; bestK = t; }
        if (b > best) { best = b; bestK = 12 + t; }
    }
    return best > 0.2 ? bestK : -1;
}

// ------------------------------------------------------------------------------------------------
float suggestGainDb (const float* mono, int64_t n, double sr)
{
    dsp::Svf hp; hp.set (60.0f, 0.707f, (float) sr);
    const int block = (int) (sr * 0.4);
    std::vector<double> powers;
    double acc = 0; int cnt = 0;
    for (int64_t i = 0; i < n; ++i)
    {
        const float v = hp.highpass (mono[i]);
        acc += (double) v * v;
        if (++cnt == block) { powers.push_back (acc / cnt); acc = 0; cnt = 0; }
    }
    if (powers.empty()) return 0.0f;
    double mean = 0;
    for (auto p : powers) mean += p;
    mean /= (double) powers.size();
    const double gate = std::max (1.0e-6, mean * 0.01);   // ignora silencios (-20 dB bajo la media)
    double kept = 0; int k = 0;
    for (auto p : powers) if (p > gate) { kept += p; ++k; }
    if (k == 0) return 0.0f;
    const double loud = 10.0 * std::log10 (kept / k + 1.0e-12);
    constexpr double target = -16.0;   // dBFS RMS de referencia
    return (float) juce::jlimit (-12.0, 12.0, target - loud);
}

namespace
{
struct Biquad
{
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    inline double run (double x) { const double y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return y; }
};
// ponderación K de la norma BS.1770 (las fórmulas de diseño valen para cualquier frecuencia de muestreo)
void kWeighting (double fs, Biquad& shelf, Biquad& hp)
{
    // formulación de B. De Man (2014): a 48 kHz da exactamente los coeficientes de la norma
    const double pi = juce::MathConstants<double>::pi;
    {
        const double G = 3.999843853973347, f0 = 1681.974450955533, Q = 0.7071752369554196;
        const double K = std::tan (pi * f0 / fs), Vh = std::pow (10.0, G / 20.0), Vb = std::pow (Vh, 0.4996667741545416);
        const double a0 = 1.0 + K / Q + K * K;
        shelf.b0 = (Vh + Vb * K / Q + K * K) / a0; shelf.b1 = 2.0 * (K * K - Vh) / a0; shelf.b2 = (Vh - Vb * K / Q + K * K) / a0;
        shelf.a1 = 2.0 * (K * K - 1.0) / a0; shelf.a2 = (1.0 - K / Q + K * K) / a0;
    }
    {
        const double f0 = 38.13547087602444, Q = 0.5003270373238773;
        const double K = std::tan (pi * f0 / fs), a0 = 1.0 + K / Q + K * K;
        hp.b0 = 1.0; hp.b1 = -2.0; hp.b2 = 1.0;
        hp.a1 = 2.0 * (K * K - 1.0) / a0; hp.a2 = (1.0 - K / Q + K * K) / a0;
    }
}
}

Loudness measureLoudness (const juce::AudioBuffer<float>& audio, double fs)
{
    Loudness out;
    const int n = audio.getNumSamples(), chans = juce::jmin (2, audio.getNumChannels());
    if (n < (int) (fs * 0.5) || chans == 0) return out;
    const int step = (int) (fs * 0.1);           // bloques de 400 ms con solape del 75 %
    const int nsteps = n / step;
    std::vector<double> stepPow ((size_t) nsteps, 0.0);
    float peak = 0.0f;
    for (int c = 0; c < chans; ++c)
    {
        Biquad sh, hp; kWeighting (fs, sh, hp);
        const float* x = audio.getReadPointer (c);
        for (int k = 0; k < nsteps; ++k)
        {
            double acc = 0;
            for (int i = k * step, e = i + step; i < e; ++i)
            {
                peak = std::max (peak, std::abs (x[i]));
                const double y = hp.run (sh.run (x[i]));
                acc += y * y;
            }
            stepPow[(size_t) k] += acc / step;   // suma de canales (izquierdo y derecho pesan 1)
        }
    }
    if (chans == 1) for (auto& p : stepPow) p *= 2.0;   // un archivo mono suena igual por los dos altavoces
    std::vector<double> blocks;
    for (int k = 0; k + 3 < nsteps; ++k) blocks.push_back ((stepPow[(size_t) k] + stepPow[(size_t) k + 1] + stepPow[(size_t) k + 2] + stepPow[(size_t) k + 3]) / 4.0);
    if (blocks.empty()) return out;
    auto lk = [] (double z) { return -0.691 + 10.0 * std::log10 (z + 1.0e-20); };
    double sum = 0; int cnt = 0;
    for (double z : blocks) if (lk (z) > -70.0) { sum += z; ++cnt; }      // puerta absoluta
    if (cnt == 0) return out;
    const double rel = lk (sum / cnt) - 10.0;                              // puerta relativa
    double sum2 = 0; int cnt2 = 0;
    for (double z : blocks) if (lk (z) > -70.0 && lk (z) > rel) { sum2 += z; ++cnt2; }
    if (cnt2 == 0) return out;
    out.lufs = (float) lk (sum2 / cnt2);
    out.peakDb = (float) (20.0 * std::log10 (peak + 1.0e-9));

    // balance tonal en las partes con música: graves (< 150 Hz) y agudos (> 5 kHz) frente a medios
    dsp::Svf lo, hiF, m1, m2;
    lo.set (150.0f, 0.707f, (float) fs); hiF.set (5000.0f, 0.707f, (float) fs);
    m1.set (200.0f, 0.707f, (float) fs); m2.set (4000.0f, 0.707f, (float) fs);
    double eL = 0, eM = 0, eH = 0;
    const float* a = audio.getReadPointer (0);
    const float* b = audio.getReadPointer (chans > 1 ? 1 : 0);
    for (int k = 0; k + 3 < nsteps; ++k)
    {
        const bool loud = lk (blocks[(size_t) k]) > rel;
        for (int i = k * step, e = i + step; i < e; ++i)
        {
            const float x = 0.5f * (a[i] + b[i]);
            const float vl = lo.lowpass (x), vh = hiF.highpass (x), vm = m2.lowpass (m1.highpass (x));
            if (loud) { eL += vl * vl; eM += vm * vm; eH += vh * vh; }
        }
    }
    if (eM > 0)
    {
        out.toneLow = (float) (10.0 * std::log10 ((eL + 1e-12) / eM));
        out.toneHigh = (float) (10.0 * std::log10 ((eH + 1e-12) / eM));
    }
    out.valid = true;
    return out;
}

float gainForLoudness (const Loudness& l)
{
    if (! l.valid) return 0.0f;
    return (float) juce::jlimit (-12.0, 12.0, (double) (kTargetLufs - l.lufs));
}

void soundBounds (const juce::AudioBuffer<float>& audio, double fs, float& start, float& end)
{
    // Envolvente en ventanas de 10 ms; el umbral es relativo a la propia canción (−50 dB bajo su
    // nivel fuerte típico) y además nunca por encima de −60 dBFS: así un final que se desvanece o
    // una intro de piano suave cuentan como música, y solo se salta el silencio de verdad.
    const int n = audio.getNumSamples(), chans = audio.getNumChannels();
    start = 0.0f; end = (float) (n / fs);
    if (n == 0) return;
    const int w = juce::jmax (1, (int) (fs * 0.01));
    const int m = n / w;
    std::vector<float> rms ((size_t) m);
    for (int k = 0; k < m; ++k)
    {
        double acc = 0;
        for (int c = 0; c < chans; ++c) { const float* x = audio.getReadPointer (c); for (int i = k * w; i < (k + 1) * w; ++i) acc += (double) x[i] * x[i]; }
        rms[(size_t) k] = (float) std::sqrt (acc / (w * juce::jmax (1, chans)));
    }
    std::vector<float> sorted = rms; std::sort (sorted.begin(), sorted.end());
    const float loud = sorted.empty() ? 0.0f : sorted[(size_t) (sorted.size() * 0.95)];
    const float thr = juce::jmin (loud * 0.00316f, 0.001f);   // −50 dB bajo lo fuerte, y como mucho −60 dBFS
    int a = 0; while (a < m && rms[(size_t) a] <= thr) ++a;
    int b = m - 1; while (b > a && rms[(size_t) b] <= thr) --b;
    // un poco de margen: no se pisa el ataque del primer golpe ni el final de la reverberación
    start = (float) juce::jmax (0.0, a * w / fs - 0.02);
    end = (float) juce::jmin ((double) n / fs, (b + 1) * w / fs + 0.25);
}

float estimateEnergy (double bpm, float gainDb)
{
    // para canciones analizadas antes de existir el cálculo: tempo y volumen
    if (bpm <= 0) return 0.0f;
    double b = bpm; while (b > 150) b *= 0.5; while (b < 75) b *= 2.0;
    const double loud = juce::jlimit (0.0, 1.0, (-gainDb + 3.0) / 12.0);
    return (float) juce::jlimit (1.0, 10.0, 1.0 + 6.0 * (b - 75.0) / 75.0 + 3.0 * loud);
}

static float computeEnergy (const float* x, int64_t n, double sr, double bpm)
{
    // energía = densidad de golpes (flujo de la envolvente) + brillo (agudos) + volumen + tempo
    const int hop = (int) (sr * 0.02);
    if (n < hop * 50) return 0.0f;
    double prevE = 0, flux = 0, total = 0, hi = 0, lowState = 0;
    const double a = std::exp (-2.0 * juce::MathConstants<double>::pi * 2000.0 / sr);
    int frames = 0;
    for (int64_t s = 0; s + hop <= n; s += hop)
    {
        double e = 0, h = 0;
        for (int i = 0; i < hop; ++i)
        {
            const double v = x[s + i];
            lowState = a * lowState + (1.0 - a) * v;
            const double high = v - lowState;
            e += v * v; h += high * high;
        }
        e /= hop; h /= hop;
        const double le = std::log10 (1e-9 + e);
        flux += std::max (0.0, le - prevE);
        prevE = le;
        total += e; hi += h; ++frames;
    }
    const double rmsDb = 10.0 * std::log10 (1e-12 + total / frames);
    const double fluxRate = flux / (frames * 0.02);               // subidas de nivel por segundo
    const double bright = hi / (total + 1e-12);                    // fracción por encima de 2 kHz
    double b = bpm > 0 ? bpm : 110; while (b > 150) b *= 0.5; while (b < 75) b *= 2.0;
    const double score = 0.30 * juce::jlimit (0.0, 1.0, (rmsDb + 24.0) / 16.0)
                       + 0.25 * juce::jlimit (0.0, 1.0, (fluxRate - 2.0) / 10.0)
                       + 0.20 * juce::jlimit (0.0, 1.0, bright / 0.25)
                       + 0.25 * juce::jlimit (0.0, 1.0, (b - 75.0) / 75.0);
    return (float) juce::jlimit (1.0, 10.0, 1.0 + 9.0 * score);
}

bool detectVariableGrid (const float* mono, int64_t n, double sr, double bpm, double firstBeat, std::vector<double>& beats)
{
    beats.clear();
    const double dur = n / sr;
    if (bpm <= 0 || dur < 20.0) return false;
    // envolvente de ataques de toda la canción (graves + banda ancha) a 200 cuadros por segundo
    constexpr double ER = 200.0;
    const double h = sr / ER;
    const int m = (int) (n / h);
    std::vector<float> on ((size_t) m, 0.0f);
    {
        dsp::Svf f1, f2; f1.set (150.0f, 0.707f, (float) sr); f2.set (150.0f, 0.707f, (float) sr);
        dsp::Svf hp; hp.set (2000.0f, 0.707f, (float) sr);
        double prevB = 0, prevH = 0; int64_t idx = 0;
        for (int f = 0; f < m; ++f)
        {
            const int64_t e = (int64_t) ((f + 1) * h);
            double sb = 0, sh = 0; int cnt = 0;
            for (; idx < e && idx < n; ++idx, ++cnt) { const float v = f2.lowpass (f1.lowpass (mono[idx])); const float w = hp.highpass (mono[idx]); sb += v * v; sh += w * w; }
            const double b = std::sqrt (sb / juce::jmax (1, cnt)), hh = std::sqrt (sh / juce::jmax (1, cnt));
            on[(size_t) f] = (float) (std::max (0.0, b - prevB) + 0.5 * std::max (0.0, hh - prevH));
            prevB = b; prevH = hh;
        }
    }
    double mean = 0, var = 0;
    for (float v : on) mean += v;
    mean /= m;
    for (float v : on) var += (v - mean) * (v - mean);
    const double sd = std::sqrt (var / m);
    if (sd <= 0) return false;
    for (auto& v : on) v = (float) ((v - mean) / sd);

    // seguimiento de golpes por programación dinámica (Ellis 2007): premia caer en ataques
    // y castiga cambiar mucho de tempo entre golpes seguidos
    const double P = ER * 60.0 / bpm;
    const double alpha = 120.0;
    std::vector<float> score ((size_t) m, 0.0f);
    std::vector<int> back ((size_t) m, -1);
    const int lo = (int) std::floor (P * 0.6), hi = (int) std::ceil (P * 1.6);
    for (int t = 0; t < m; ++t)
    {
        float best = 0.0f; int arg = -1;
        for (int d = lo; d <= hi && t - d >= 0; ++d)
        {
            const double lr = std::log (d / P);
            const float sc = score[(size_t) (t - d)] - (float) (alpha * lr * lr);
            if (arg < 0 || sc > best) { best = sc; arg = t - d; }
        }
        score[(size_t) t] = on[(size_t) t] + (arg >= 0 ? best : 0.0f);
        back[(size_t) t] = arg;
    }
    int t = m - 1;
    for (int k = juce::jmax (0, m - (int) P); k < m; ++k) if (score[(size_t) k] > score[(size_t) t]) t = k;
    std::vector<double> tr;
    while (t >= 0) { tr.push_back (t / ER); t = back[(size_t) t]; }
    std::reverse (tr.begin(), tr.end());
    if (tr.size() < 32) return false;

    // suavizado: cada golpe sale de una recta ajustada a sus 9 vecinos (quita el temblor de ±5 ms)
    const int N = (int) tr.size();
    std::vector<double> sm ((size_t) N);
    for (int i = 0; i < N; ++i)
    {
        const int a = juce::jmax (0, i - 4), b = juce::jmin (N - 1, i + 4);
        double sx = 0, sy = 0, sxx = 0, sxy = 0; const int k = b - a + 1;
        for (int j = a; j <= b; ++j) { sx += j; sy += tr[(size_t) j]; sxx += (double) j * j; sxy += j * tr[(size_t) j]; }
        const double den = k * sxx - sx * sx;
        const double slope = den != 0 ? (k * sxy - sx * sy) / den : 60.0 / bpm;
        sm[(size_t) i] = (sy - slope * sx) / k + slope * i;
    }
    // ¿de verdad cambia el tempo? intervalos locales (8 golpes) y desvío respecto a una rejilla fija
    std::vector<double> iv;
    for (int i = 8; i < N; ++i) iv.push_back ((sm[(size_t) i] - sm[(size_t) i - 8]) / 8.0);
    std::vector<double> sorted = iv; std::sort (sorted.begin(), sorted.end());
    const double p5 = sorted[(size_t) (sorted.size() * 0.05)], p95 = sorted[(size_t) (sorted.size() * 0.95)];
    double sx = 0, sy = 0, sxx = 0, sxy = 0;
    for (int i = 0; i < N; ++i) { sx += i; sy += tr[(size_t) i]; sxx += (double) i * i; sxy += i * tr[(size_t) i]; }
    const double slope = (N * sxy - sx * sy) / (N * sxx - sx * sx), icpt = (sy - slope * sx) / N;
    int off = 0;
    for (int i = 0; i < N; ++i) if (std::abs (tr[(size_t) i] - (icpt + slope * i)) > 0.04) ++off;
    // los golpes detectados deben caer en ataques claros (si no, la canción no tiene un pulso fiable)
    double hit = 0; for (double x : tr) hit += on[(size_t) juce::jlimit (0, m - 1, (int) std::lround (x * ER))];
    hit /= N;
    if (p95 / p5 < 1.025 || off < N / 5 || hit < 1.0) return false;
    juce::ignoreUnused (firstBeat);
    beats = std::move (sm);
    return true;
}

TrackAnalysis analyze (const juce::AudioBuffer<float>& audio, double sr)
{
    TrackAnalysis a;
    const auto mono = toMono (audio);
    double bpm = 0, fb = 0;
    if (detectBeat (mono.data(), (int64_t) mono.size(), sr, bpm, fb)) { a.bpm = bpm; a.firstBeat = fb; }
    if (a.bpm > 0) detectVariableGrid (mono.data(), (int64_t) mono.size(), sr, a.bpm, a.firstBeat, a.beats);
    a.key = detectKey (mono.data(), (int64_t) mono.size(), sr);
    {
        const auto ld = measureLoudness (audio, sr);
        a.gainDb = ld.valid ? gainForLoudness (ld) : suggestGainDb (mono.data(), (int64_t) mono.size(), sr);
        if (ld.valid) { a.lufs = ld.lufs; a.peakDb = ld.peakDb; a.toneLow = ld.toneLow; a.toneHigh = ld.toneHigh; }
        tone::Bands b {};
        if (tone::measureBands (audio, sr, b)) { std::copy (b.begin(), b.end(), a.bands.begin()); a.hasBands = true; }
        soundBounds (audio, sr, a.startSound, a.endSound);
    }
    a.energy = computeEnergy (mono.data(), (int64_t) mono.size(), sr, a.bpm);
    a.sections = structure::detect (mono.data(), (int64_t) mono.size(), sr, a.bpm, a.firstBeat);
    return a;
}
} // namespace torna::analyzer
