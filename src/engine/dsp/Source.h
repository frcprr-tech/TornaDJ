#pragma once

#include "Filters.h"
#include "../TrackData.h"

namespace torna::dsp
{
/**
    Fuente de lectura de un plato: el audio original más, si hay stems y alguno no está al 100 %,
    la corrección por stems:  salida = gO·orig + Σ (g_k − gO)·stem_k.
    Con todas las ganancias a 1 lee solo el original (bit a bit idéntico).
*/
struct Source
{
    const float* ch[2] { nullptr, nullptr };
    const int16_t* pc[2] { nullptr, nullptr };   // audio compacto (16 bits) si la pista lo usa
    float pcGain = 1.0f;
    int64_t n = 0;
    const StemSet* stems = nullptr;
    float coef[StemSet::Count] { 0, 0, 0 };
    float gOther = 1.0f;
    bool useStems = false;

    void set (const TrackData& t, const StemSet* s, float gV, float gD, float gB, float gO)
    {
        if (t.isCompact())
        {
            ch[0] = ch[1] = nullptr;
            pc[0] = t.pcm16[0].data(); pc[1] = t.pcm16[1].data(); pcGain = t.pcmGain;
        }
        else
        {
            pc[0] = pc[1] = nullptr;
            ch[0] = t.audio.getReadPointer (0); ch[1] = t.audio.getReadPointer (1);
        }
        n = t.numSamples;
        stems = s;
        gOther = gO;
        coef[0] = gV - gO; coef[1] = gD - gO; coef[2] = gB - gO;
        useStems = s != nullptr && (std::abs (coef[0]) > 1.0e-4f || std::abs (coef[1]) > 1.0e-4f
                                    || std::abs (coef[2]) > 1.0e-4f || std::abs (gO - 1.0f) > 1.0e-4f);
        if (s == nullptr) gOther = 1.0f;
    }

    inline float read (int c, double pos) const
    {
        float v = pc[c] != nullptr ? readHermite16 (pc[c], n, pos, pcGain) : readHermite (ch[c], n, pos);
        if (! useStems) return v;
        const double fl = std::floor (pos);
        const int64_t i = (int64_t) fl;
        // stems por trozos: donde aún no hay IA se usa la separación propia (o el original)
        const StemSet* set = stems->readyAt (i) ? stems : stems->fallback;
        if (set == nullptr) return v;
        v *= gOther;
        const float t = (float) (pos - fl);
        for (int k = 0; k < StemSet::Count; ++k)
        {
            if (std::abs (coef[k]) < 1.0e-4f) continue;
            const auto& d = set->data[(size_t) k][(size_t) c];
            const int64_t m = (int64_t) d.size();
            auto s = [&] (int64_t j) { return (j >= 0 && j < m) ? d[(size_t) j] * (1.0f / 32767.0f) : 0.0f; };
            const float xm1 = s (i - 1), x0 = s (i), x1 = s (i + 1), x2 = s (i + 2);
            const float c1 = 0.5f * (x1 - xm1);
            const float c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
            const float c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
            v += coef[k] * (((c3 * t + c2) * t + c1) * t + x0);
        }
        return v;
    }
    inline float mono (double pos) const { return 0.5f * (read (0, pos) + read (1, pos)); }
};
} // namespace torna::dsp
