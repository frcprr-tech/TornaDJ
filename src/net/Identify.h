#pragma once

#include "../engine/Common.h"
#include "Http.h"

namespace torna::identify
{
/** Una posible identificación de una canción. */
struct Candidate
{
    juce::String title, artist, album, year, recordingId, releaseId, source;
    juce::String genre, artistId;   // género (de MusicBrainz: géneros o etiquetas más votadas)
    double duration = 0;     // segundos (0 = desconocida)
    double score = 0;        // 0-1: cuánto se parece
};

/** Petición a MusicBrainz respetando su ritmo (1 por segundo) y reintentando si está ocupado. Bloquea. */
net::Response mbGet (const juce::String& url, int timeoutSec);

/** Busca por artista y título en MusicBrainz (no necesita clave). Bloquea. */
std::vector<Candidate> byName (const juce::String& artist, const juce::String& title, double duration, juce::String& error);
std::vector<Candidate> parseMusicBrainz (const juce::var& json, double duration);

/** Huella acústica con fpcalc (Chromaprint). Bloquea. */
juce::File fpcalcProgram();
bool fingerprint (const juce::File& audio, juce::String& fp, double& duration, juce::String& error);
/** Identifica por cómo suena (AcoustID; necesita una clave de aplicación gratuita). Bloquea. */
std::vector<Candidate> bySound (const juce::File& audio, const juce::String& apiKey, juce::String& error);
std::vector<Candidate> parseAcoustId (const juce::var& json, double duration);

/** Completa el género con MusicBrainz: el de la grabación y, si no tiene, el del artista. Bloquea. */
bool fetchGenre (Candidate& c, juce::String& error);
/** El género más votado de una respuesta de MusicBrainz («genres» o, si no hay, «tags»), con mayúscula inicial. */
juce::String bestGenre (const juce::var& entity);

/** Descarga la portada (Cover Art Archive) de un disco de MusicBrainz. Bloquea. */
bool downloadCover (const juce::String& releaseId, const juce::File& destJpeg, juce::String& error);

/** «Artista - Título (Remix).mp3» → artista y título (para canciones sin etiquetas). */
void guessFromFileName (const juce::String& fileName, juce::String& artist, juce::String& title);
} // namespace torna::identify
