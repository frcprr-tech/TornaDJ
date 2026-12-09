// TornaDJ — CD en Windows: leer CD de audio (con las órdenes de CD de Windows, sin ser administrador) y grabar CD de audio y de datos
// (con IMAPI2, lo que trae Windows). En Linux se usan cdparanoia, cdrskin/wodim y xorriso.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "CdRip.h"
#include <functional>
#include <utility>
#include <vector>

namespace torna::wincd
{
/** Unidades de CD/DVD del equipo, como «E:». */
juce::StringArray drives();

/** Índice del CD de audio de la unidad («E:»; vacía = la primera). */
bool readToc (const juce::String& drive, cdrip::Toc& toc, juce::String& error);

/** Lee una pista a un WAV de 16 bits a 44,1 kHz. 'offsetSamples': desplazamiento del lector (AccurateRip).
    'unreadable' cuenta los trozos que el lector no pudo leer (quedan en silencio). */
bool readTrack (const juce::String& drive, const cdrip::Toc& toc, int trackIndex, int offsetSamples, const juce::File& wav,
                std::function<void (float)> progress, std::function<bool()> cancelled, int& unreadable, juce::String& error);

/** Abre la bandeja. */
bool eject (const juce::String& drive);
/** Cierra la bandeja (las unidades de portátil, que no tienen motor, no pueden). */
bool closeTray (const juce::String& drive);

using Progress = std::function<void (const juce::String&)>;

/** CD de audio sin silencios entre pistas (si la grabadora no lo permite, con las pausas de 2 s normales).
    Cada WAV: 44,1 kHz, 16 bits, estéreo. */
bool burnAudio (const juce::String& drive, const juce::StringArray& wavs, Progress progress, juce::String& error);

/** CD/DVD de datos: cada archivo con el nombre que tendrá en el disco. */
bool burnData (const juce::String& drive, const juce::String& volumeName,
               const std::vector<std::pair<juce::File, juce::String>>& files, Progress progress, juce::String& error);
} // namespace torna::wincd
