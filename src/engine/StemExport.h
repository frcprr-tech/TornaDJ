#pragma once

#include "TrackData.h"
#include <functional>

namespace torna::stemexport
{
/** Qué partes se guardan como archivo. */
struct Options
{
    bool acapella = true, instrumental = true, drums = false, bass = false, melody = false;
    bool flac = false;          // FLAC (más pequeño) o WAV de 24 bits
    bool useDemucs = true;      // la IA si está instalada (calidad de estudio); si no, la separación propia
    juce::File folder;          // vacío: Música/TornaDJ Stems/<canción>
};

juce::File defaultFolder (const juce::File& song);

/**
    Separa una canción y guarda sus partes: «Canción (Acapella).wav», «Canción (Instrumental).wav»…
    La melodía es todo lo que no es voz, batería ni bajo. Bloquea: llamar desde un hilo.
*/
bool run (const juce::File& song, const Options& o, const std::atomic<bool>& cancel,
          std::function<void (float progress, const juce::String& what)> progress,
          juce::StringArray& written, juce::String& error);

/** Escribe las partes a partir de una pista y sus stems ya calculados (separado para las pruebas). */
bool write (const TrackData& t, const StemSet& s, const Options& o, const juce::String& baseName, juce::StringArray& written, juce::String& error);
} // namespace torna::stemexport
