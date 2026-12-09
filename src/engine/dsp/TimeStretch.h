#pragma once

#include "Source.h"

namespace torna::dsp
{
struct LoopRegion
{
    bool active = false;
    double start = 0, end = 0;   // en muestras del archivo
};

/**
    Estirador de tiempo propio (WSOLA: superposición y suma por similitud de forma de onda).
    Permite cambiar el tempo sin cambiar el tono ("key lock"). Cada salto de síntesis busca,
    dentro de una tolerancia, el fragmento de origen cuya forma de onda continúa mejor la
    salida anterior (correlación normalizada) y lo suma con ventana de Hann.
    No reserva memoria durante el procesado: apto para el hilo de audio.
*/
class TimeStretcher
{
public:
    void prepare (double sampleRate)
    {
        // ventana de ~46 ms con solapamiento del 75 % (salto de ~11,6 ms) y búsqueda de ±12 ms:
        // ventanas largas conservan el timbre de las voces (sin sonido «gangoso») y el solapamiento alto
        // evita el efecto entrecortado en baladas y notas largas
        hs  = juce::jmax (128, (int) std::lround (sampleRate * 0.0116));
        hs &= ~1;
        len = hs * 4;
        tol = juce::jmax (64, (int) std::lround (sampleRate * 0.012));
        win.resize ((size_t) len);
        // Hann con 4 superposiciones suma 2: se compensa con 0,5
        for (int i = 0; i < len; ++i) win[(size_t) i] = 0.5f * (0.5f - 0.5f * std::cos (2.0f * kPi * (float) i / (float) len));
        accL.assign ((size_t) len, 0.0f); accR.assign ((size_t) len, 0.0f);
        outL.assign ((size_t) hs, 0.0f);  outR.assign ((size_t) hs, 0.0f);
        cand.assign ((size_t) (2 * tol + 2 * hs + 4), 0.0f);
        ref.assign ((size_t) (hs / 2 + 1), 0.0f);
        reset (0.0);
    }

    void reset (double pos)
    {
        anaPos = pos; heard = pos; fresh = true;
        std::fill (accL.begin(), accL.end(), 0.0f);
        std::fill (accR.begin(), accR.end(), 0.0f);
        outIdx = outAvail = 0;
    }

    /** Posición aproximada (en muestras del archivo) de lo que está sonando ahora. */
    double position() const { return heard; }

    /** Genera n muestras. step = muestras de archivo por muestra de salida a tempo 1.
        tempo = velocidad; pitch = factor de tono (1 = original, 2^(s/12) para s semitonos). */
    void process (const Source& src, float* L, float* R, int n, double step, double tempo, double pitch,
                  const LoopRegion& loop, bool& reachedEnd)
    {
        const int64_t numSrc = src.n;
        for (int i = 0; i < n; ++i)
        {
            if (outIdx >= outAvail)
            {
                if (anaPos >= (double) numSrc) { reachedEnd = true; }
                generateHop (src, step, tempo, pitch, loop);
            }
            L[i] = outL[(size_t) outIdx];
            R[i] = outR[(size_t) outIdx];
            ++outIdx;
        }
    }

private:
    void generateHop (const Source& src, double step, double tempo, double pitch, const LoopRegion& loop)
    {
        const double rs = step * pitch;   // paso de lectura dentro de cada fragmento (cambia el tono)
        const double nominal = anaPos;
        double chosen = nominal;

        if (! fresh)
        {
            const double natural = prevPos + hs * rs;
            const int half = hs / 2;
            // se compara un tramo de 2 saltos (~23 ms), tomando una muestra de cada 4
            for (int j = 0; j < half; ++j) ref[(size_t) j] = src.mono (natural + 4.0 * j * rs);
            const int cn = 2 * tol + 2 * hs;
            for (int m = 0; m < cn; ++m) cand[(size_t) m] = src.mono (nominal + (m - tol) * rs);

            auto score = [&] (int k)
            {
                const float* c = cand.data() + (k + tol);
                float corr = 0, energy = 1.0e-9f;
                for (int j = 0; j < half; ++j)
                {
                    const float v = c[4 * j];
                    corr += ref[(size_t) j] * v;
                    energy += v * v;
                }
                return corr / std::sqrt (energy);
            };

            int bestK = 0; float best = -1.0e30f;
            for (int k = -tol; k <= tol; k += 4)
            {
                const float s = score (k);
                if (s > best) { best = s; bestK = k; }
            }
            const int c0 = bestK;
            for (int k = juce::jmax (-tol, c0 - 3); k <= juce::jmin (tol, c0 + 3); ++k)
            {
                const float s = score (k);
                if (s > best) { best = s; bestK = k; }
            }
            chosen = nominal + bestK * rs;
        }

        for (int j = 0; j < len; ++j)
        {
            const double p = chosen + j * rs;
            const float w = win[(size_t) j];
            accL[(size_t) j] += src.read (0, p) * w;
            accR[(size_t) j] += src.read (1, p) * w;
        }
        for (int j = 0; j < hs; ++j) { outL[(size_t) j] = accL[(size_t) j]; outR[(size_t) j] = accR[(size_t) j]; }
        std::copy (accL.begin() + hs, accL.end(), accL.begin());
        std::copy (accR.begin() + hs, accR.end(), accR.begin());
        std::fill (accL.begin() + (len - hs), accL.end(), 0.0f);
        std::fill (accR.begin() + (len - hs), accR.end(), 0.0f);
        outIdx = 0; outAvail = hs;

        heard = chosen + 0.5 * hs * rs;
        prevPos = chosen;
        anaPos = nominal + hs * step * tempo;
        if (loop.active && anaPos >= loop.end && loop.end > loop.start)
            anaPos = loop.start + std::fmod (anaPos - loop.start, loop.end - loop.start);
        fresh = false;
    }

    int hs = 512, len = 1024, tol = 384;
    std::vector<float> win, accL, accR, outL, outR, cand, ref;
    int outIdx = 0, outAvail = 0;
    double anaPos = 0, prevPos = 0, heard = 0;
    bool fresh = true;
};
} // namespace torna::dsp
