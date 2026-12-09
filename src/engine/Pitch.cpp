// TornaDJ — detector de tono (YIN, de Cheveigné y Kawahara, 2002)
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Pitch.h"
#include <vector>

namespace torna
{
double detectPitch (const float* x, int n, double sr)
{
    // YIN (de Cheveigné y Kawahara, 2002) entre 70 y 1000 Hz
    const int maxLag = juce::jmin (n / 2, (int) (sr / 70.0)), minLag = (int) (sr / 1000.0);
    if (maxLag <= minLag + 2) return 0;
    double energy = 0;
    for (int i = 0; i < n; ++i) energy += (double) x[i] * x[i];
    if (energy / n < 1e-5) return 0;            // silencio
    std::vector<double> d ((size_t) maxLag + 1, 0.0);
    const int w = n - maxLag;
    for (int tau = 1; tau <= maxLag; ++tau)
    {
        double s = 0;
        for (int i = 0; i < w; ++i) { const double diff = (double) x[i] - x[i + tau]; s += diff * diff; }
        d[(size_t) tau] = s;
    }
    double run = 0;
    std::vector<double> dn ((size_t) maxLag + 1, 1.0);
    for (int tau = 1; tau <= maxLag; ++tau) { run += d[(size_t) tau]; dn[(size_t) tau] = run > 0 ? d[(size_t) tau] * tau / run : 1.0; }
    for (int tau = minLag; tau < maxLag; ++tau)
        if (dn[(size_t) tau] < 0.15)
        {
            while (tau + 1 < maxLag && dn[(size_t) tau + 1] < dn[(size_t) tau]) ++tau;
            const double a = dn[(size_t) tau - 1], b = dn[(size_t) tau], c = dn[(size_t) tau + 1];
            const double den = a - 2 * b + c;
            const double t = tau + (std::abs (den) > 1e-12 ? 0.5 * (a - c) / den : 0.0);
            return sr / t;
        }
    return 0;
}

} // namespace torna
