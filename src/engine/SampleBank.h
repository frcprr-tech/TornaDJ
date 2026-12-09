#pragma once

#include "EngineTypes.h"
#include "Analyzer.h"
#include <random>

namespace torna::samples
{
/**
    Sonidos del sampler generados por síntesis al arrancar (propios, sin derechos de terceros):
    bocina, sirena, láser, impacto, palmas, bombo, subida y rebobinado.
*/
inline std::vector<SampleData::Ptr> makeDefaults (double sr = 48000.0)
{
    std::vector<SampleData::Ptr> v;
    std::mt19937 rng (7);
    std::uniform_real_distribution<float> uni (-1.0f, 1.0f);
    auto make = [&] (const char* name, double seconds, auto&& fn)
    {
        SampleData::Ptr s = new SampleData();
        s->name = juce::String::fromUTF8 (name);
        s->sampleRate = sr;
        const int n = (int) (seconds * sr);
        s->audio.setSize (2, n);
        double ph[4] {};
        for (int i = 0; i < n; ++i)
        {
            const double t = i / sr;
            float l = 0, r = 0;
            fn (t, ph, l, r);
            s->audio.setSample (0, i, l); s->audio.setSample (1, i, r);
        }
        // normaliza a -3 dBFS
        const float pk = s->audio.getMagnitude (0, n);
        if (pk > 0) s->audio.applyGain (0.7f / pk);
        s->audio.applyGainRamp (n - (int) (0.01 * sr), (int) (0.01 * sr), 1.0f, 0.0f);
        v.push_back (s);
    };
    auto saw = [] (double& p, double f, double sr2) { p += f / sr2; p -= std::floor (p); return (float) (2.0 * p - 1.0); };
    float lp1 = 0, lp2 = 0;

    make ("Bocina", 1.6, [&] (double t, double* ph, float& l, float& r)
    {
        const double blasts[] = { 0.0, 0.22, 0.44 }, lens[] = { 0.16, 0.16, 1.0 };
        float env = 0;
        for (int b = 0; b < 3; ++b)
            if (t >= blasts[b] && t < blasts[b] + lens[b]) env = (float) std::min (1.0, (t - blasts[b]) * 60.0) * (float) std::min (1.0, (blasts[b] + lens[b] - t) * 20.0);
        const double vib = 1.0 + 0.004 * std::sin (2 * juce::MathConstants<double>::pi * 6 * t);
        float x = saw (ph[0], 415 * vib, sr) + saw (ph[1], 523.5 * vib, sr) * 0.8f + saw (ph[2], 622 * vib, sr) * 0.6f;
        lp1 += 0.25f * (x - lp1);
        l = r = lp1 * env;
    });
    make ("Sirena", 2.4, [&] (double t, double* ph, float& l, float& r)
    {
        const double f = 950 + 450 * std::sin (2 * juce::MathConstants<double>::pi * 1.6 * t);
        ph[0] += f / sr;
        const float x = (float) std::sin (2 * juce::MathConstants<double>::pi * ph[0]);
        const float env = (float) std::min (1.0, t * 20.0);
        l = x * env * 0.9f; r = x * env;
    });
    make ("Láser", 0.9, [&] (double t, double* ph, float& l, float& r)
    {
        const double tt = std::fmod (t, 0.3);
        const double f = 2400 * std::exp (-tt * 12.0) + 90;
        ph[0] += f / sr;
        const float x = (float) std::sin (2 * juce::MathConstants<double>::pi * ph[0]) * (float) std::exp (-tt * 6.0);
        l = x; r = x * 0.85f;
    });
    make ("Impacto", 2.5, [&] (double t, double* ph, float& l, float& r)
    {
        const double f = 30 + 60 * std::exp (-t * 3.0);
        ph[0] += f / sr;
        const float sub = (float) std::sin (2 * juce::MathConstants<double>::pi * ph[0]) * (float) std::exp (-t * 1.4);
        lp2 += 0.08f * (uni (rng) - lp2);
        const float noise = lp2 * 3.0f * (float) std::exp (-t * 4.0);
        l = sub + noise; r = sub + noise * 0.9f;
    });
    make ("Palmas", 0.6, [&] (double t, double*, float& l, float& r)
    {
        float env = 0;
        for (double o : { 0.0, 0.011, 0.023 }) if (t >= o) env += (float) std::exp (-(t - o) * (o < 0.02 ? 120.0 : 22.0));
        const float n = uni (rng);
        lp1 += 0.5f * (n - lp1);
        const float band = n - lp1;
        l = band * env; r = band * env * 0.9f;
    });
    make ("Bombo", 0.7, [&] (double t, double* ph, float& l, float& r)
    {
        const double f = 48 + 120 * std::exp (-t * 30.0);
        ph[0] += f / sr;
        const float x = (float) std::sin (2 * juce::MathConstants<double>::pi * ph[0]) * (float) std::exp (-t * 6.0);
        l = r = std::tanh (x * 1.6f);
    });
    make ("Subida", 4.0, [&] (double t, double*, float& l, float& r)
    {
        const float k = (float) juce::jlimit (0.02, 0.9, 0.02 + t / 4.0 * 0.6);
        const float n = uni (rng);
        lp1 += k * (n - lp1);
        lp2 += 0.02f * (lp1 - lp2);
        const float x = (lp1 - lp2) * (float) std::pow (t / 4.0, 1.5);
        l = x; r = x * (float) (0.8 + 0.2 * std::sin (t * 9));
    });
    make ("Rebobinado", 1.3, [&] (double t, double* ph, float& l, float& r)
    {
        const double f = 120 + 2500 * std::sin (juce::MathConstants<double>::pi * t / 1.3);
        ph[0] += f / sr; ph[0] -= std::floor (ph[0]);
        const float x = (float) (2 * ph[0] - 1) * 0.5f + uni (rng) * 0.15f;
        lp1 += 0.3f * (x - lp1);
        l = r = lp1 * (float) std::sin (juce::MathConstants<double>::pi * t / 1.3);
    });
    return v;
}

/** Carga un sonido propio para un pad (máximo 30 s). */
inline SampleData::Ptr loadFromFile (const juce::File& f, juce::String& error)
{
    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    SampleData::Ptr s = new SampleData();
    if (! analyzer::decodeFile (fm, f, s->audio, s->sampleRate, error)) return nullptr;
    if (s->audio.getNumSamples() > s->sampleRate * 30) s->audio.setSize (2, (int) (s->sampleRate * 30), true);
    s->name = f.getFileNameWithoutExtension();
    return s;
}
} // namespace torna::samples
