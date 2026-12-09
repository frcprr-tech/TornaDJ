#pragma once

#include "Common.h"

namespace torna
{
struct TrackTags
{
    juce::String title, artist, album, genre, year, comment;
};

/**
    Lector propio y ligero de etiquetas: ID3v2 (2.2/2.3/2.4) e ID3v1 en MP3, comentarios Vorbis
    en FLAC y Ogg. Si no hay etiquetas, deduce "Artista - Título" del nombre del archivo.
*/
TrackTags readTags (const juce::File& file);

/** Extensiones de audio que TornaDJ puede abrir en esta plataforma. */
bool isSupportedAudioFile (const juce::File& f);
juce::String supportedWildcard();
} // namespace torna
