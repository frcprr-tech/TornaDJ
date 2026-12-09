#pragma once

#include "Common.h"

namespace torna::ffmpeg
{
/** Ruta de ffmpeg / ffprobe si están instalados (se busca una sola vez). */
juce::File tool (const juce::String& name);
bool available();
void rescan();   // tras instalar o actualizar FFmpeg

struct ProbeInfo
{
    double sampleRate = 0, duration = 0;
    juce::String title, artist, album, genre, year, comment;
};

/** Lee frecuencia, duración y etiquetas de cualquier archivo que entienda FFmpeg. */
bool probe (const juce::File& f, ProbeInfo& info);

/** Decodifica cualquier formato (AAC, M4A, ALAC, Opus, WMA, APE, WavPack, audio de vídeos…) a estéreo flotante. */
/** 'knownRate' > 0: la frecuencia ya se sabe (sin lanzar ffprobe, que en Windows tarda ~1 s más por canción). */
bool decode (const juce::File& f, juce::AudioBuffer<float>& out, double& sampleRate, juce::String& error,
             const std::atomic<bool>* cancel = nullptr, double knownRate = 0.0);

/** Escribe etiquetas (title, artist, album, genre, date, comment…) sin recomprimir el audio. */
/** Escribe etiquetas dentro del archivo. Con coverJpeg, pone esa imagen como carátula (MP3, FLAC, M4A);
    con removeCover, quita la carátula. En formatos sin carátula interna (OGG, WAV…) la imagen se guarda al
    lado, como «cancion.jpg», que TornaDJ también lee. */
bool writeTags (const juce::File& f, const juce::StringPairArray& tags, juce::String& error,
                const juce::File& coverJpeg = {}, bool removeCover = false);

bool supportsEmbeddedCover (const juce::File& f);

/** Extensiones que se abren a través de FFmpeg. */
const char* extraExtensions();
} // namespace torna::ffmpeg
