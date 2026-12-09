#pragma once

#include "Common.h"

namespace torna
{
/**
    Lector de vinilo de control (DVS) en modo relativo. Los discos de timecode (Serato CV02,
    Traktor Scratch, MixVibes…) graban un tono estéreo con los dos canales desfasados 90°: el
    ángulo atan2(der, izq) gira a la frecuencia del tono. Su velocidad de giro dice a qué velocidad
    va el disco y su sentido, hacia dónde (scratch hacia atrás incluido). Si no hay señal (aguja
    levantada o disco parado), la velocidad es 0. Apto para tiempo real: sin memoria dinámica.
*/
class TimecodeDecoder
{
public:
    void prepare (double sampleRate) { sr = sampleRate; reset(); }
    void reset() { prevPhase = 0; havePrev = false; speed = 0; env = 0; hpL = hpR = prevL = prevR = 0; quality = 0; }

    /** Procesa un bloque y devuelve la velocidad (1 = normal, negativa = hacia atrás). */
    float process (const float* L, const float* R, int n, float nominalHz, bool invert)
    {
        if (n <= 0 || L == nullptr || R == nullptr) return speed;
        const float hpA = std::exp (-2.0f * kPi * 20.0f / (float) sr);
        double turn = 0; float sumR = 0, sumR2 = 0; int counted = 0;
        for (int i = 0; i < n; ++i)
        {
            // quita la continua (algunas tarjetas la tienen)
            const float l = hpA * (hpL + L[i] - prevL); prevL = L[i]; hpL = l;
            const float r = hpA * (hpR + R[i] - prevR); prevR = R[i]; hpR = r;
            const float rad = std::sqrt (l * l + r * r);
            env += (rad - env) * 0.002f;
            if ((i & 7) == 0)
            {
                scope[(size_t) scopeIdx].store (l, std::memory_order_relaxed);
                scope[(size_t) scopeIdx + 1].store (r, std::memory_order_relaxed);
                scopeIdx = (scopeIdx + 2) % (int) scope.size();
            }
            if (rad < threshold) { havePrev = false; continue; }
            const float ph = std::atan2 (r, l);
            if (havePrev)
            {
                float d = ph - prevPhase;
                if (d > kPi) d -= 2.0f * kPi; else if (d < -kPi) d += 2.0f * kPi;
                turn += d;
                ++counted;
            }
            prevPhase = ph; havePrev = true;
            sumR += rad; sumR2 += rad * rad;
        }
        float target = 0;
        if (counted > n / 4)
        {
            const double hz = turn / (2.0 * juce::MathConstants<double>::pi) * sr / (double) counted;
            target = (float) (hz / juce::jmax (1.0f, nominalHz)) * (invert ? -1.0f : 1.0f);
            const float mean = sumR / (float) counted, var = juce::jmax (0.0f, sumR2 / (float) counted - mean * mean);
            quality = juce::jlimit (0.0f, 1.0f, 1.0f - 2.0f * std::sqrt (var) / juce::jmax (1.0e-6f, mean));
        }
        else quality *= 0.9f;
        if (std::abs (target) < 0.02f) target = 0;                     // ruido de un disco casi parado
        // suavizado corto: responde al scratch pero quita el temblor
        const float k = std::abs (target - speed) > 0.3f ? 0.6f : 0.25f;
        speed += (target - speed) * k;
        if (target == 0 && std::abs (speed) < 0.02f) speed = 0;
        return speed;
    }

    float getSpeed() const { return speed; }
    float getQuality() const { return quality; }
    float getLevel() const { return env; }
    float threshold = 0.004f;                     // por debajo: no hay señal (aguja levantada)
    std::array<std::atomic<float>, 256> scope {};  // puntos (izq, der) para el osciloscopio de la interfaz
private:
    double sr = 48000.0;
    float prevPhase = 0, speed = 0, env = 0, quality = 0;
    float hpL = 0, hpR = 0, prevL = 0, prevR = 0;
    bool havePrev = false;
    int scopeIdx = 0;
};
} // namespace torna
