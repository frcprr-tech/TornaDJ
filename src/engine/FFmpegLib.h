// TornaDJ — decodificar con las librerías de FFmpeg dentro de TornaDJ (sin lanzar ffmpeg.exe)
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <atomic>

namespace torna::ffmpeglib
{
/** ¿Están las librerías (avformat, avcodec, avutil, swresample) junto a TornaDJ y se pudieron cargar?
    Se cargan la primera vez que se pide; si falta alguna, TornaDJ sigue usando ffmpeg.exe como siempre. */
bool available();

/** Decodifica el audio del archivo a estéreo en coma flotante, a su frecuencia original.
    Mucho más rápido que lanzar ffmpeg.exe en Windows (cada programa que se lanza tarda ~1 s). */
bool decode (const juce::File& f, juce::AudioBuffer<float>& out, double& sampleRate, juce::String& error,
             const std::atomic<bool>* cancel = nullptr);

/** Para pruebas: carga las librerías desde esta carpeta en vez de la de TornaDJ. */
void setLibraryFolder (const juce::File& folder);
} // namespace torna::ffmpeglib
