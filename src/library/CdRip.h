// TornaDJ — pasar un CD de audio a la biblioteca: cdparanoia, MusicBrainz y AccurateRip.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "engine/Common.h"
#include <vector>

namespace torna::cdrip
{
/** Índice del CD (solo pistas de audio), en sectores de 1/75 s contados desde el principio del disco
    (sin los 2 s de pausa inicial: la pista 1 suele empezar en 0). */
struct Toc
{
    int first = 1, last = 0;
    std::vector<int> start;     // sector de inicio de cada pista
    int leadout = 0;            // sector donde acaba el audio
    int tracks() const { return (int) start.size(); }
    int sectors (int i) const { return (i + 1 < tracks() ? start[(size_t) i + 1] : leadout) - start[(size_t) i]; }
    double seconds (int i) const { return sectors (i) / 75.0; }
    bool valid() const { return tracks() > 0 && leadout > start.back(); }
};

/** Lee la tabla que escribe «cdparanoia -Q». */
Toc parseToc (const juce::String& cdparanoiaOutput);
/** Identificador de disco de MusicBrainz (28 caracteres). */
juce::String musicBrainzId (const Toc& t);
/** Identificador FreeDB/CDDB (8 cifras hexadecimales). */
juce::uint32 freedbId (const Toc& t);
/** Parámetro «toc» de MusicBrainz (encuentra el disco aunque su identificador no esté registrado). */
juce::String musicBrainzTocParam (const Toc& t);

// ---- AccurateRip -----------------------------------------------------------------------------
struct ArIds { juce::uint32 id1 = 0, id2 = 0, cddb = 0; };
ArIds accurateRipIds (const Toc& t);
juce::String accurateRipUrl (const Toc& t);
/** Una «prensa» del disco en la base de AccurateRip: para cada pista, cuántos la han ripeado igual y su suma. */
struct ArPressing { std::vector<int> confidence; std::vector<juce::uint32> crc; };
std::vector<ArPressing> parseAccurateRip (const juce::MemoryBlock& data, int tracks);
struct ArCrc { juce::uint32 v1 = 0, v2 = 0; };
/** Sumas de AccurateRip de una pista (audio de CD: 16 bits estéreo a 44,1 kHz, intercalado). La primera
    pista ignora sus primeros 5 sectores y la última los 5 últimos, como hace AccurateRip. */
ArCrc accurateRipCrc (const juce::int16* interleaved, size_t frames, int trackNumber, int totalTracks);
bool accurateRipCrcOfWav (const juce::File& wav, int trackNumber, int totalTracks, ArCrc& out);
/** Resultado de comparar: confianza (cuántas personas lo ripearon igual; 0 = no coincide) y versión. */
struct ArMatch { int confidence = 0; int version = 0; bool inDatabase = false; };
ArMatch matchAccurateRip (const std::vector<ArPressing>& db, int trackIndex, const ArCrc& crc);

// ---- cdparanoia ------------------------------------------------------------------------------
/** Lo que cdparanoia cuenta mientras lee una pista (con -e). */
struct ReadStats
{
    int scratches = 0, skips = 0, repairs = 0, errors = 0, jitter = 0, dropped = 0;
    long lastPos = -1;   // última posición escrita (en palabras de 16 bits desde el inicio del disco)
    bool damaged() const { return skips > 0 || errors > 0; }   // hay audio que no se pudo leer bien
    bool corrected() const { return scratches + repairs + dropped > 0; }
    juce::String text() const;
};
/** Procesa una línea «##: 4 [scratch] @ 123456». Devuelve true si era de cdparanoia. */
bool parseProgressLine (const juce::String& line, ReadStats& s);
/** El programa (TORNADJ_CDPARANOIA permite sustituirlo, para las pruebas). */
juce::File cdparanoiaProgram();
/** Lee el índice del CD de la unidad (bloquea unos segundos). */
bool readToc (const juce::String& device, Toc& toc, juce::String& error);

// ---- MusicBrainz -----------------------------------------------------------------------------
struct Album
{
    juce::String artist, title, year, releaseId, label, country;
    juce::StringArray tracks, trackArtists;
};
std::vector<Album> parseMusicBrainzDisc (const juce::var& json, const juce::String& discId, int tracks);
/** Busca el disco en MusicBrainz (bloquea). Vacío si no lo conoce. */
std::vector<Album> lookup (const Toc& t, juce::String& error);

// ---- ripeo -----------------------------------------------------------------------------------
enum class Format { Flac = 0, Mp3, Ogg };
juce::String extension (Format f);
/** Música/Artista/Álbum (año)/01 - Título.flac, con nombres válidos en cualquier sistema. */
juce::File destinationFor (const juce::File& musicRoot, const Album& a, int trackIndex, Format f);
juce::String safeName (const juce::String& s);

struct TrackResult
{
    int number = 0;
    juce::String title;
    juce::File file;
    ReadStats read;
    ArCrc crc;
    ArMatch ar;
    bool ok = false;            // se leyó y se guardó
    juce::String error;
    /** 0 perfecta (AccurateRip la confirma) · 1 leída sin errores pero sin confirmar · 2 con fallos de lectura. */
    int level() const;
    juce::String verdict() const;
};

struct Options
{
    juce::String device;
    Format format = Format::Flac;
    int mp3Kbps = 320;
    int driveOffset = 0;        // desplazamiento de lectura del lector, en muestras (AccurateRip lo necesita)
    juce::File musicRoot;
    std::vector<int> tracks;    // índices a ripear (vacío = todas)
};

/** Ripea (bloquea: en segundo plano). `progress(pista, fracción, texto)`; `cancelled()` para parar. */
std::vector<TrackResult> rip (const Toc& toc, const Album& album, const Options& o,
                              std::function<void (int, float, const juce::String&)> progress, std::function<bool()> cancelled);
/** Informe en texto (se guarda junto a las canciones como «informe del CD.txt»). */
juce::String report (const Toc& toc, const Album& album, const std::vector<TrackResult>& res, bool arAvailable);
} // namespace torna::cdrip
