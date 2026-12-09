#pragma once

#include "../Common.h"

namespace torna::dsp
{
/**
    Filtro de variable de estado con topología TPT (trapezoidal). Estable al modular la
    frecuencia muestra a muestra, que es justo lo que hace un DJ al girar el filtro.
*/
struct Svf
{
    float a1 = 1, a2 = 0, a3 = 0, k = 1.41421356f;
    float ic1 = 0, ic2 = 0;

    void set (float cutoff, float q, float sampleRate)
    {
        const float fc = clampv (cutoff, 5.0f, 0.49f * sampleRate);
        const float g = std::tan (kPi * fc / sampleRate);
        k  = 1.0f / q;
        a1 = 1.0f / (1.0f + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
    }
    void reset() { ic1 = ic2 = 0; }

    inline void tick (float v0, float& lp, float& bp, float& hp)
    {
        const float v3 = v0 - ic2;
        const float v1 = a1 * ic1 + a2 * v3;
        const float v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = undenorm (2.0f * v1 - ic1);
        ic2 = undenorm (2.0f * v2 - ic2);
        lp = v2; bp = v1; hp = v0 - k * v1 - v2;
    }
    inline float lowpass (float x)  { float l, b, h; tick (x, l, b, h); return l; }
    inline float highpass (float x) { float l, b, h; tick (x, l, b, h); return h; }
    inline float bandpass (float x) { float l, b, h; tick (x, l, b, h); return b; }
};

/** Filtro paso bajo/alto de 4º orden Linkwitz-Riley (dos Butterworth en cascada). */
struct LR4
{
    Svf lp1, lp2, hp1, hp2;
    void set (float fc, float sr)
    {
        for (auto* f : { &lp1, &lp2, &hp1, &hp2 }) f->set (fc, 0.70710678f, sr);
    }
    void reset() { lp1.reset(); lp2.reset(); hp1.reset(); hp2.reset(); }
    inline void split (float x, float& low, float& high)
    {
        low  = lp2.lowpass (lp1.lowpass (x));
        high = hp2.highpass (hp1.highpass (x));
    }
};

/**
    Ecualizador "isolator" de 3 bandas de un canal: divide la señal con crossovers
    Linkwitz-Riley de 4º orden y compensa la fase de la banda grave, de modo que con
    todas las ganancias a 1 la suma es un paso-todo (respuesta plana) y cada banda puede
    cortarse por completo (kill), como en un mezclador de club.
*/
struct Isolator
{
    LR4 x1, x2, allpass;
    void prepare (float sr, float f1 = 300.0f, float f2 = 4000.0f)
    {
        x1.set (f1, sr); x2.set (f2, sr); allpass.set (f2, sr);
        reset();
    }
    void reset() { x1.reset(); x2.reset(); allpass.reset(); }

    inline float process (float x, float gLow, float gMid, float gHigh)
    {
        float low, rest, mid, high, apL, apH;
        x1.split (x, low, rest);
        x2.split (rest, mid, high);
        allpass.split (low, apL, apH);
        return gLow * (apL + apH) + gMid * mid + gHigh * high;
    }
};

/** Lectura con interpolación Hermite de 4 puntos (cero fuera de los límites). */
inline float readHermite (const float* d, int64_t n, double pos)
{
    const double fl = std::floor (pos);
    const int64_t i = (int64_t) fl;
    const float t = (float) (pos - fl);
    float xm1, x0, x1, x2;
    if (i >= 1 && i + 2 < n)
    {
        xm1 = d[i - 1]; x0 = d[i]; x1 = d[i + 1]; x2 = d[i + 2];
    }
    else
    {
        auto s = [&] (int64_t k) { return (k >= 0 && k < n) ? d[k] : 0.0f; };
        xm1 = s (i - 1); x0 = s (i); x1 = s (i + 1); x2 = s (i + 2);
    }
    const float c1 = 0.5f * (x1 - xm1);
    const float c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
    const float c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
    return ((c3 * t + c2) * t + c1) * t + x0;
}

/** Igual, desde audio guardado en 16 bits (`gain` lo devuelve a ±1). */
inline float readHermite16 (const int16_t* d, int64_t n, double pos, float gain)
{
    const double fl = std::floor (pos);
    const int64_t i = (int64_t) fl;
    const float t = (float) (pos - fl);
    float xm1, x0, x1, x2;
    if (i >= 1 && i + 2 < n)
    {
        xm1 = d[i - 1]; x0 = d[i]; x1 = d[i + 1]; x2 = d[i + 2];
    }
    else
    {
        auto s = [&] (int64_t k) { return (k >= 0 && k < n) ? (float) d[k] : 0.0f; };
        xm1 = s (i - 1); x0 = s (i); x1 = s (i + 1); x2 = s (i + 2);
    }
    const float c1 = 0.5f * (x1 - xm1);
    const float c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
    const float c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
    return (((c3 * t + c2) * t + c1) * t + x0) * gain;
}

/**
    Elimina el "clic" de un salto de posición (hot cue, loop, sync): mide el escalón entre la
    última muestra y la nueva y lo compensa con un desplazamiento que decae en ~2 ms.
*/
struct Declicker
{
    float last = 0, offset = 0, decay = 0.99f;
    bool pending = false;
    void prepare (double sr) { decay = (float) std::exp (-1.0 / (0.002 * sr)); }
    void trigger() { pending = true; }
    inline float process (float y)
    {
        if (pending) { offset += last - y; pending = false; }
        y += offset;
        offset = undenorm (offset * decay);
        last = y;
        return y;
    }
};
} // namespace torna::dsp
