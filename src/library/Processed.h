// TornaDJ — guardar canciones procesadas (ecualizadas por su curva, con el volumen igualado o restauradas) sin
// tocar nunca el original: van a otra carpeta, con sus etiquetas y su carátula.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "engine/ToneEq.h"
#include "library/Library.h"
#include <functional>

namespace torna::processed
{
enum class Format { SameAsOriginal = 0, Flac, Mp3, Wav };

/** Destinos de escucha: el volumen objetivo y el techo de picos que conviene a cada uno. */
struct Target { const char* name; float lufs; float ceilingDb; bool changeVolume; };
const std::vector<Target>& targets();

struct Options
{
    juce::File folder;            // destino (nunca se sobrescribe el original)
    Format format = Format::SameAsOriginal;
    int target = 0;               // índice en targets()
    bool applyCurve = true;       // ecualizar con la curva del género
    bool limiter = true;
    bool keepFolders = true;      // copiar la estructura de subcarpetas desde `commonRoot`
    juce::File commonRoot;
};

/** Extensión y formato final para un archivo. */
juce::String extensionFor (const juce::File& source, Format f);
/** Archivo de destino (sin pisar el original: si coincide, se le añade « (procesada)»). */
juce::File destinationFor (const juce::File& source, const Options& o);

/** Escribe el audio en `dest` copiando etiquetas y carátula de `source` (con FFmpeg). Sin FFmpeg: solo WAV o
    FLAC, sin etiquetas. Bloquea (hilo de fondo). */
bool write (const juce::AudioBuffer<float>& audio, double sampleRate, const juce::File& source, const juce::File& dest, juce::String& error);

/** Procesa un archivo completo: decodifica, ecualiza con `correction`, iguala el volumen, limita y guarda. */
struct Result { bool ok = false; bool skipped = false; juce::String error; float lufsBefore = 0, lufsAfter = 0, peakAfter = 0; };
Result processFile (const juce::File& source, const juce::File& dest, const tone::Bands& correction, const Options& o,
                    const std::atomic<bool>* cancel = nullptr);
} // namespace torna::processed
