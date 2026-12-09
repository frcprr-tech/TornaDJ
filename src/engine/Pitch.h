// TornaDJ — detector de tono de la voz (YIN)
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <juce_core/juce_core.h>

namespace torna
{
/** Frecuencia fundamental en Hz (70-1000 Hz) o 0 si no hay una nota clara. */
double detectPitch (const float* x, int n, double sampleRate);
}
