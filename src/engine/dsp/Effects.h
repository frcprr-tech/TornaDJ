#pragma once

#include "Filters.h"

namespace torna::dsp
{
/** Información que cada efecto recibe por bloque. */
struct FxContext
{
    float mix = 0.5f;       // cantidad de efecto (0-1)
    float param = 0.5f;     // parámetro propio del efecto (0-1)
    bool  on = false;
    double beatSeconds = 0.5;   // duración de un tiempo al tempo actual
    double beatPhase = 0.0;     // fase dentro del compás (en tiempos) al inicio del bloque
    double beatPhaseInc = 0.0;  // avance de fase por muestra
};

/** Delay circular con lectura fraccional lineal. */
struct DelayLine
{
    std::vector<float> buf;
    int w = 0, mask = 0;
    void prepare (int maxSamples)
    {
        int size = 1;
        while (size < maxSamples + 4) size <<= 1;
        buf.assign ((size_t) size, 0.0f);
        mask = size - 1; w = 0;
    }
    void clear() { std::fill (buf.begin(), buf.end(), 0.0f); }
    inline void push (float x) { buf[(size_t) w] = x; w = (w + 1) & mask; }
    inline float read (float delay) const   // retraso en muestras (>= 1)
    {
        const float rp = (float) w - delay;
        const float fl = std::floor (rp);
        const int i0 = (int) fl;
        const float t = rp - fl;
        const float a = buf[(size_t) (i0 & mask)], b = buf[(size_t) ((i0 + 1) & mask)];
        return a + (b - a) * t;
    }
    inline float readInt (int delay) const { return buf[(size_t) ((w - delay) & mask)]; }
};

/** Eco sincronizado al tempo, con filtrado en la realimentación para que la cola no se embarre. */
class Echo
{
public:
    void prepare (double sampleRate)
    {
        sr = (float) sampleRate;
        dl.prepare ((int) (sr * 4.1f)); dr.prepare ((int) (sr * 4.1f));
        time.setTime (sampleRate, 60.0); time.reset (sr * 0.375f);
        send.setTime (sampleRate, 5.0); wet.setTime (sampleRate, 20.0);
        for (auto* f : { &lpL, &lpR }) f->set (5500.0f, 0.6f, sr);
        for (auto* f : { &hpL, &hpR }) f->set (180.0f, 0.6f, sr);
    }
    void reset() { dl.clear(); dr.clear(); lpL.reset(); lpR.reset(); hpL.reset(); hpR.reset(); }

    void process (float* L, float* R, int n, const FxContext& c)
    {
        static constexpr float beats[] = { 0.25f, 0.5f, 0.75f, 1.0f, 2.0f };
        const int idx = clampv ((int) (c.param * 4.999f), 0, 4);
        time.target = clampv ((float) (c.beatSeconds * beats[idx]) * sr, 16.0f, sr * 4.0f);
        send.target = c.on ? 1.0f : 0.0f;
        wet.target = c.mix;
        constexpr float fb = 0.52f;
        for (int i = 0; i < n; ++i)
        {
            const float d = time.next(), s = send.next(), m = wet.next();
            const float yl = dl.read (d), yr = dr.read (d);
            // ping-pong suave: cada repetición cruza un poco al otro lado
            const float fl = hpL.highpass (lpL.lowpass (yl * 0.8f + yr * 0.2f));
            const float fr = hpR.highpass (lpR.lowpass (yr * 0.8f + yl * 0.2f));
            dl.push (undenorm (L[i] * s + fl * fb));
            dr.push (undenorm (R[i] * s + fr * fb));
            L[i] += yl * m;
            R[i] += yr * m;
        }
    }

private:
    float sr = 48000;
    DelayLine dl, dr;
    Svf lpL, lpR, hpL, hpR;
    OnePole time, send, wet;
};

/** Flanger estéreo (LFO en cuadratura entre canales) con realimentación. */
class Flanger
{
public:
    void prepare (double sampleRate)
    {
        sr = (float) sampleRate;
        dl.prepare ((int) (sr * 0.03f)); dr.prepare ((int) (sr * 0.03f));
        amount.setTime (sampleRate, 30.0);
    }
    void reset() { dl.clear(); dr.clear(); fbl = fbr = 0; }

    void process (float* L, float* R, int n, const FxContext& c)
    {
        const float rate = 0.05f + c.param * c.param * 1.95f;   // 0.05 - 2 Hz
        const float inc = 2.0f * kPi * rate / sr;
        amount.target = c.on ? c.mix : 0.0f;
        if (! c.on && ! amount.isSmoothing() && amount.value < 1.0e-4f) { phase = std::fmod (phase + inc * (float) n, 2.0f * kPi); return; }
        for (int i = 0; i < n; ++i)
        {
            const float m = amount.next();
            phase += inc; if (phase > 2.0f * kPi) phase -= 2.0f * kPi;
            const float dL = (0.0006f + 0.0045f * 0.5f * (1.0f + std::sin (phase))) * sr;
            const float dR = (0.0006f + 0.0045f * 0.5f * (1.0f + std::cos (phase))) * sr;
            const float yl = dl.read (dL), yr = dr.read (dR);
            dl.push (undenorm (L[i] + yl * 0.6f));
            dr.push (undenorm (R[i] + yr * 0.6f));
            L[i] = L[i] * (1.0f - 0.35f * m) + yl * 0.75f * m;
            R[i] = R[i] * (1.0f - 0.35f * m) + yr * 0.75f * m;
        }
    }

private:
    float sr = 48000, phase = 0, fbl = 0, fbr = 0;
    DelayLine dl, dr;
    OnePole amount;
};

/**
    Reverb propia: 4 difusores paso-todo en serie seguidos de una red de retardos con
    realimentación (FDN) de 8 líneas y matriz de Householder (sin pérdidas), con
    amortiguación de agudos por línea. El parámetro controla el tiempo de caída (RT60).
*/
class Reverb
{
public:
    void prepare (double sampleRate)
    {
        sr = (float) sampleRate;
        const float scale = sr / 48000.0f;
        static constexpr int lens[8] = { 1201, 1427, 1663, 1871, 2141, 2399, 2687, 2969 };
        static constexpr int apl[4]  = { 241, 337, 461, 593 };
        for (int i = 0; i < 8; ++i) { len[i] = (int) (lens[i] * scale); lines[i].prepare (len[i] + 2); }
        for (int i = 0; i < 4; ++i) { apLen[i] = (int) (apl[i] * scale); ap[i].prepare (apLen[i] + 2); }
        send.setTime (sampleRate, 5.0); wet.setTime (sampleRate, 20.0);
        setDecay (2.5f);
    }
    void reset() { for (auto& l : lines) l.clear(); for (auto& a : ap) a.clear(); for (auto& d : damp) d = 0; }

    void process (float* L, float* R, int n, const FxContext& c)
    {
        const float rt = 0.6f + c.param * 7.0f;
        if (std::abs (rt - currentRt) > 0.01f) setDecay (rt);
        send.target = c.on ? 1.0f : 0.0f;
        wet.target = c.mix * 0.9f;
        for (int i = 0; i < n; ++i)
        {
            const float s = send.next(), m = wet.next();
            float x = 0.5f * (L[i] + R[i]) * s;
            for (int k = 0; k < 4; ++k)   // difusión
            {
                const float d = ap[k].readInt (apLen[k]);
                const float v = x + 0.62f * d;
                ap[k].push (undenorm (v));
                x = d - 0.62f * v;
            }
            float o[8], sum = 0;
            for (int k = 0; k < 8; ++k)
            {
                const float y = lines[k].readInt (len[k]);
                damp[k] = undenorm (y + dampCoef * (damp[k] - y));
                o[k] = damp[k] * g[k];
                sum += o[k];
            }
            const float h = sum * 0.25f;   // Householder: o - (2/N) * suma
            float outL = 0, outR = 0;
            for (int k = 0; k < 8; ++k)
            {
                const float in = (k & 1) ? -x : x;
                lines[k].push (undenorm (o[k] - h + in));
                if (k & 1) outR += damp[k]; else outL += damp[k];
            }
            L[i] += outL * 0.3f * m;
            R[i] += outR * 0.3f * m;
        }
    }

private:
    void setDecay (float rt60)
    {
        currentRt = rt60;
        for (int k = 0; k < 8; ++k) g[k] = std::pow (10.0f, -3.0f * (float) len[k] / (rt60 * sr));
        dampCoef = std::exp (-2.0f * kPi * 6500.0f / sr);
    }
    float sr = 48000, currentRt = 0, dampCoef = 0.5f;
    DelayLine lines[8], ap[4];
    int len[8] {}, apLen[4] {};
    float g[8] {}, damp[8] {};
    OnePole send, wet;
};

/** Puerta rítmica: corta el sonido siguiendo la rejilla de tiempos de la canción. */
class BeatGate
{
public:
    void prepare (double sampleRate) { env.setTime (sampleRate, 2.5); env.reset (1.0f); amount.setTime (sampleRate, 20.0); }
    void reset() {}
    void process (float* L, float* R, int n, const FxContext& c)
    {
        static constexpr double divs[] = { 1.0, 0.5, 0.25, 0.125 };
        const double div = divs[clampv ((int) (c.param * 3.999f), 0, 3)];
        amount.target = c.on ? c.mix : 0.0f;
        double ph = c.beatPhase;
        for (int i = 0; i < n; ++i)
        {
            const double cyc = ph / div;
            env.target = (cyc - std::floor (cyc)) < 0.5 ? 1.0f : 0.0f;
            const float g = env.next(), m = amount.next();
            const float k = 1.0f - m + m * g;
            L[i] *= k; R[i] *= k;
            ph += c.beatPhaseInc;
        }
    }
private:
    OnePole env, amount;
};


/** Phaser de 6 etapas paso-todo con LFO y realimentación. */
class Phaser
{
public:
    void prepare (double sampleRate) { sr = (float) sampleRate; amount.setTime (sampleRate, 30.0); }
    void reset() { for (auto& z : zl) z = 0; for (auto& z : zr) z = 0; fbl = fbr = 0; }
    void process (float* L, float* R, int n, const FxContext& c)
    {
        amount.target = c.on ? c.mix : 0.0f;
        if (! c.on && amount.value < 1.0e-4f) return;
        const float rate = 0.1f + c.param * c.param * 3.0f;
        const float inc = 2.0f * kPi * rate / sr;
        for (int i = 0; i < n; ++i)
        {
            const float m = amount.next();
            phase += inc; if (phase > 2.0f * kPi) phase -= 2.0f * kPi;
            const float f = 300.0f * std::exp2 (3.5f * 0.5f * (1.0f + std::sin (phase)));
            const float t = std::tan (kPi * juce::jmin (f, 0.45f * sr) / sr);
            const float a = (t - 1.0f) / (t + 1.0f);
            float xl = L[i] + fbl * 0.55f, xr = R[i] + fbr * 0.55f;
            for (int s = 0; s < 6; ++s)
            {
                const float yl = a * xl + zl[s]; zl[s] = undenorm (xl - a * yl); xl = yl;
                const float yr = a * xr + zr[s]; zr[s] = undenorm (xr - a * yr); xr = yr;
            }
            fbl = xl; fbr = xr;
            L[i] = L[i] * (1.0f - 0.5f * m) + xl * 0.5f * m;
            R[i] = R[i] * (1.0f - 0.5f * m) + xr * 0.5f * m;
        }
    }
private:
    float sr = 48000, phase = 0, fbl = 0, fbr = 0;
    float zl[6] {}, zr[6] {};
    OnePole amount;
};

/** Bitcrusher: reduce la resolución (bits) y la frecuencia de muestreo. */
class Bitcrusher
{
public:
    void prepare (double sampleRate) { amount.setTime (sampleRate, 20.0); }
    void reset() {}
    void process (float* L, float* R, int n, const FxContext& c)
    {
        amount.target = c.on ? c.mix : 0.0f;
        if (! c.on && amount.value < 1.0e-4f) return;
        const int hold = 1 + (int) (c.param * c.param * 40.0f);
        const float levels = std::exp2 (16.0f - 12.0f * c.param);
        for (int i = 0; i < n; ++i)
        {
            const float m = amount.next();
            if (++count >= hold) { count = 0; hl = std::round (L[i] * levels) / levels; hr = std::round (R[i] * levels) / levels; }
            L[i] = L[i] * (1.0f - m) + hl * m;
            R[i] = R[i] * (1.0f - m) + hr * m;
        }
    }
private:
    int count = 0;
    float hl = 0, hr = 0;
    OnePole amount;
};

/** Repetidor (beat repeat / roll): captura un trozo sincronizado al tempo y lo repite mientras está activo. */
class Repeater
{
public:
    void prepare (double sampleRate) { sr = sampleRate; bl.assign ((size_t) (sampleRate * 2.1), 0.0f); br = bl; fade.setTime (sampleRate, 3.0); }
    void reset() { active = false; }
    void process (float* L, float* R, int n, const FxContext& c)
    {
        static constexpr double divs[] = { 1.0, 0.5, 0.25, 0.125 };
        if (c.on && ! active)
        {
            active = true; recorded = 0; play = 0;
            len = juce::jlimit (64, (int) bl.size() - 1, (int) (c.beatSeconds * divs[juce::jlimit (0, 3, (int) (c.param * 3.999f))] * sr));
        }
        if (! c.on) active = false;
        fade.target = active ? c.mix : 0.0f;
        if (! active && fade.value < 1.0e-4f) return;
        for (int i = 0; i < n; ++i)
        {
            const float m = fade.next();
            if (active && recorded < len) { bl[(size_t) recorded] = L[i]; br[(size_t) recorded] = R[i]; ++recorded; continue; }
            if (recorded <= 0) continue;
            const float g = std::min (1.0f, std::min (play, recorded - play) / 64.0f);   // sin clics en los bordes
            const float yl = bl[(size_t) play] * g, yr = br[(size_t) play] * g;
            play = (play + 1) % recorded;
            L[i] = L[i] * (1.0f - m) + yl * m;
            R[i] = R[i] * (1.0f - m) + yr * m;
        }
    }
private:
    double sr = 48000;
    std::vector<float> bl, br;
    bool active = false;
    int len = 0, recorded = 0, play = 0;
    OnePole fade;
};

/** Filtro LFO: un filtro resonante que barre las frecuencias al ritmo de la canción. */
class LfoFilter
{
public:
    void prepare (double sampleRate) { sr = (float) sampleRate; amount.setTime (sampleRate, 20.0); }
    void reset() { fl.reset(); fr.reset(); }
    void process (float* L, float* R, int n, const FxContext& c)
    {
        static constexpr double periods[] = { 0.25, 0.5, 1.0, 2.0, 4.0 };
        amount.target = c.on ? c.mix : 0.0f;
        if (! c.on && amount.value < 1.0e-4f) return;
        const double period = periods[juce::jlimit (0, 4, (int) (c.param * 4.999f))];
        double ph = c.beatPhase;
        for (int i = 0; i < n; ++i)
        {
            if ((i & 15) == 0)
            {
                const double x = ph / period;
                const float lfo = 0.5f + 0.5f * std::sin (2.0f * kPi * (float) (x - std::floor (x)));
                const float f = 250.0f * std::exp2 (lfo * 5.0f);
                fl.set (f, 3.0f, sr); fr.set (f, 3.0f, sr);
            }
            const float m = amount.next();
            L[i] = L[i] * (1.0f - m) + fl.lowpass (L[i]) * m;
            R[i] = R[i] * (1.0f - m) + fr.lowpass (R[i]) * m;
            ph += c.beatPhaseInc;
        }
    }
private:
    float sr = 48000;
    Svf fl, fr;
    OnePole amount;
};

/** Freno: simula que se detiene el plato de un vinilo (el sonido baja de tono hasta pararse). */
class Brake
{
public:
    void prepare (double sampleRate) { sr = sampleRate; dl.prepare ((int) (sampleRate * 8)); dr.prepare ((int) (sampleRate * 8)); }
    void reset() { active = false; }
    void process (float* L, float* R, int n, const FxContext& c)
    {
        if (c.on && ! active) { active = true; speed = 1.0; lag = 0.0; dur = c.beatSeconds * (1.0 + 3.0 * c.param) * sr; }
        if (! c.on) active = false;
        for (int i = 0; i < n; ++i)
        {
            dl.push (L[i]); dr.push (R[i]);
            if (! active) continue;
            speed = juce::jmax (0.0, speed - 1.0 / dur);
            lag = juce::jmin (sr * 7.9, lag + (1.0 - speed));
            const float g = (float) speed;
            L[i] = dl.read ((float) lag + 1.0f) * g;
            R[i] = dr.read ((float) lag + 1.0f) * g;
        }
    }
private:
    double sr = 48000, speed = 1, lag = 0, dur = 1;
    bool active = false;
    DelayLine dl, dr;
};

/** Eco ping-pong: las repeticiones saltan de un lado al otro (tiempo en fracciones de tiempo). */
class PingPong
{
public:
    void prepare (double sampleRate)
    {
        sr = (float) sampleRate;
        dl.prepare ((int) (sr * 4.1f)); dr.prepare ((int) (sr * 4.1f));
        time.setTime (sampleRate, 60.0); time.reset (sr * 0.375f);
        send.setTime (sampleRate, 5.0); wet.setTime (sampleRate, 20.0);
        for (auto* f : { &lpL, &lpR }) f->set (6000.0f, 0.6f, sr);
    }
    void reset() { dl.clear(); dr.clear(); }
    void process (float* L, float* R, int n, const FxContext& c)
    {
        static constexpr float beats[] = { 0.25f, 0.375f, 0.5f, 0.75f, 1.0f };
        const int idx = clampv ((int) (c.param * 4.999f), 0, 4);
        time.target = clampv ((float) (c.beatSeconds * beats[idx]) * sr, 16.0f, sr * 4.0f);
        send.target = c.on ? 1.0f : 0.0f;
        wet.target = c.mix;
        if (! c.on && send.value < 1.0e-4f && ++idle > (int) (sr * 6 / juce::jmax (1, n))) return;
        if (c.on) idle = 0;
        for (int i = 0; i < n; ++i)
        {
            const float d = time.next(), s = send.next(), m = wet.next();
            const float yl = dl.read (d), yr = dr.read (d);
            // la entrada (en mono) entra solo por la izquierda; cada repetición cruza al otro lado
            dl.push (undenorm ((L[i] + R[i]) * 0.5f * s + lpR.lowpass (yr) * 0.6f));
            dr.push (undenorm (lpL.lowpass (yl) * 0.6f));
            L[i] += yl * m;
            R[i] += yr * m;
        }
    }
private:
    float sr = 48000; int idle = 0;
    DelayLine dl, dr;
    Svf lpL, lpR;
    OnePole time, send, wet;
};

/** Chorus: tres voces con retardo modulado, abre el sonido en estéreo. */
class Chorus
{
public:
    void prepare (double sampleRate) { sr = (float) sampleRate; dl.prepare ((int) (sr * 0.06f)); dr.prepare ((int) (sr * 0.06f)); amount.setTime (sampleRate, 30.0); }
    void reset() { dl.clear(); dr.clear(); }
    void process (float* L, float* R, int n, const FxContext& c)
    {
        amount.target = c.on ? c.mix : 0.0f;
        if (! c.on && amount.value < 1.0e-4f) return;
        const float rate = 0.15f + c.param * 2.5f, depth = sr * (0.002f + 0.006f * c.param);
        const float inc = 2.0f * kPi * rate / sr;
        for (int i = 0; i < n; ++i)
        {
            const float m = amount.next();
            phase += inc; if (phase > 2.0f * kPi) phase -= 2.0f * kPi;
            dl.push (L[i]); dr.push (R[i]);
            float wl = 0, wr = 0;
            for (int v = 0; v < 3; ++v)
            {
                const float ph = phase + v * 2.0944f;
                wl += dl.read (sr * 0.012f + depth * (1.0f + std::sin (ph)));
                wr += dr.read (sr * 0.012f + depth * (1.0f + std::cos (ph)));
            }
            L[i] = L[i] * (1.0f - 0.4f * m) + wl * (0.33f * 0.8f) * m;
            R[i] = R[i] * (1.0f - 0.4f * m) + wr * (0.33f * 0.8f) * m;
        }
    }
private:
    float sr = 48000, phase = 0;
    DelayLine dl, dr;
    OnePole amount;
};

/** Distorsión: saturación suave (tanh) con tono; el volumen se compensa para no saltar. */
class Distortion
{
public:
    void prepare (double sampleRate) { sr = (float) sampleRate; amount.setTime (sampleRate, 20.0); lpL.set (7000.0f, 0.7f, sr); lpR.set (7000.0f, 0.7f, sr); }
    void reset() { lpL.reset(); lpR.reset(); }
    void process (float* L, float* R, int n, const FxContext& c)
    {
        amount.target = c.on ? c.mix : 0.0f;
        if (! c.on && amount.value < 1.0e-4f) return;
        const float drive = 1.0f + c.param * c.param * 30.0f;
        const float comp = 1.0f / std::tanh (drive * 0.5f) * 0.5f;
        for (int i = 0; i < n; ++i)
        {
            const float m = amount.next();
            const float dlv = lpL.lowpass (std::tanh (L[i] * drive) * comp);
            const float drv = lpR.lowpass (std::tanh (R[i] * drive) * comp);
            L[i] += (dlv - L[i]) * m;
            R[i] += (drv - R[i]) * m;
        }
    }
private:
    float sr = 48000;
    Svf lpL, lpR;
    OnePole amount;
};

/** Autopan: lleva el sonido de un lado al otro al ritmo (1/4, 1/2, 1, 2 o 4 tiempos por vuelta). */
class AutoPan
{
public:
    void prepare (double sampleRate) { amount.setTime (sampleRate, 30.0); }
    void reset() {}
    void process (float* L, float* R, int n, const FxContext& c)
    {
        amount.target = c.on ? c.mix : 0.0f;
        if (! c.on && amount.value < 1.0e-4f) return;
        static constexpr double beats[] = { 0.25, 0.5, 1.0, 2.0, 4.0 };
        const double per = beats[clampv ((int) (c.param * 4.999f), 0, 4)];
        double ph = c.beatPhase;
        for (int i = 0; i < n; ++i)
        {
            const float m = amount.next();
            const float pan = (float) std::sin (2.0 * 3.14159265358979 * ph / per);   // -1 izquierda, 1 derecha
            ph += c.beatPhaseInc;
            const float gl = 1.0f - m * juce::jmax (0.0f, pan), gr = 1.0f - m * juce::jmax (0.0f, -pan);
            L[i] *= gl; R[i] *= gr;
        }
    }
private:
    OnePole amount;
};

/** Ruido: barrido de ruido blanco filtrado que sube durante 4-16 tiempos (para las subidas). */
class NoiseRiser
{
public:
    void prepare (double sampleRate) { sr = (float) sampleRate; amount.setTime (sampleRate, 40.0); }
    void reset() { t = 0; }
    void process (float* L, float* R, int n, const FxContext& c)
    {
        amount.target = c.on ? c.mix : 0.0f;
        if (! c.on) { if (amount.value < 1.0e-4f) { t = 0; return; } }
        const double len = c.beatSeconds * (4.0 + 12.0 * c.param) * sr;
        for (int i = 0; i < n; ++i)
        {
            const float m = amount.next();
            if (c.on) t = juce::jmin (len, t + 1.0);
            const float k = (float) (t / len);
            if ((i & 15) == 0) { fl.set (200.0f * std::exp2 (6.0f * k), 1.5f, sr); fr.set (200.0f * std::exp2 (6.0f * k), 1.5f, sr); }
            seed = seed * 1664525u + 1013904223u; const float nl = (float) (int) seed * 4.6566e-10f;
            seed = seed * 1664525u + 1013904223u; const float nr = (float) (int) seed * 4.6566e-10f;
            const float g = 0.25f * m * (0.2f + 0.8f * k);
            L[i] += fl.bandpass (nl) * g;
            R[i] += fr.bandpass (nr) * g;
        }
    }
private:
    float sr = 48000; double t = 0; juce::uint32 seed = 12345;
    Svf fl, fr;
    OnePole amount;
};

/** Spinback: el sonido gira hacia atrás (como empujar el disco al revés) y se apaga. */
class Spinback
{
public:
    void prepare (double sampleRate) { sr = sampleRate; dl.prepare ((int) (sampleRate * 8)); dr.prepare ((int) (sampleRate * 8)); }
    void reset() { active = false; }
    void process (float* L, float* R, int n, const FxContext& c)
    {
        if (c.on && ! active) { active = true; lag = 0.0; speed = -3.0; dur = c.beatSeconds * (1.0 + 3.0 * c.param) * sr; gain = 1.0; }
        if (! c.on) active = false;
        for (int i = 0; i < n; ++i)
        {
            dl.push (L[i]); dr.push (R[i]);
            if (! active) continue;
            // lee hacia atrás cada vez más despacio; el retraso crece 1 + |velocidad| por muestra
            speed = juce::jmin (0.0, speed + 3.0 / dur);
            lag = juce::jmin (sr * 7.9, lag + 1.0 - speed);
            gain = juce::jmax (0.0, gain - 1.0 / dur);
            L[i] = dl.read ((float) lag + 1.0f) * (float) gain;
            R[i] = dr.read ((float) lag + 1.0f) * (float) gain;
        }
    }
private:
    double sr = 48000, speed = 0, lag = 0, dur = 1, gain = 1;
    bool active = false;
    DelayLine dl, dr;
};

/**
    Limitador de pico con anticipación (look-ahead): calcula la ganancia necesaria, retiene el
    mínimo durante la ventana, aplica la liberación y suaviza con un filtro de caja de la misma
    longitud. Así la ganancia ya ha bajado cuando llega el pico: nunca supera el techo.
*/
class Limiter
{
public:
    void prepare (double sampleRate, float ceilingDb = -0.3f)
    {
        look = juce::jmax (8, (int) (sampleRate * 0.0015));
        ceiling = dbToGain (ceilingDb);
        rel = (float) std::exp (-1.0 / (sampleRate * 0.08));
        hold.assign ((size_t) look + 1, 1.0f); holdIdx = 0;
        box.assign ((size_t) look, 1.0f);
        dL.assign ((size_t) look, 0.0f); dR.assign ((size_t) look, 0.0f);
        boxSum = look; idx = 0; gRel = 1.0f; reduction = 1.0f;
    }

    void process (float* L, float* R, int n)
    {
        for (int i = 0; i < n; ++i)
        {
            const float pk = std::max (std::abs (L[i]), std::abs (R[i]));
            const float target = pk > ceiling ? ceiling / pk : 1.0f;
            hold[(size_t) holdIdx] = target; holdIdx = (holdIdx + 1) % (int) hold.size();
            float mn = 1.0f;
            for (float h : hold) mn = std::min (mn, h);
            gRel = mn < gRel ? mn : mn + (gRel - mn) * rel;
            boxSum += gRel - box[(size_t) idx];
            box[(size_t) idx] = gRel;
            const float g = (float) (boxSum / look);
            const float xl = dL[(size_t) idx], xr = dR[(size_t) idx];
            dL[(size_t) idx] = L[i]; dR[(size_t) idx] = R[i];
            idx = (idx + 1) % look;
            L[i] = xl * g; R[i] = xr * g;
            reduction = std::min (reduction, g);
        }
        // recalcula la suma de vez en cuando para evitar deriva numérica
        if (++blocks % 256 == 0) { boxSum = 0; for (float b : box) boxSum += b; }
    }

    float takeReduction() { float r = reduction; reduction = 1.0f; return r; }

private:
    int look = 64, idx = 0, holdIdx = 0, blocks = 0;
    float ceiling = 0.97f, rel = 0.999f, gRel = 1.0f, reduction = 1.0f;
    double boxSum = 64;
    std::vector<float> hold, box, dL, dR;
};
} // namespace torna::dsp
