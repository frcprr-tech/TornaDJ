#pragma once

#include "Library.h"

namespace torna::importer
{
/**
    Importa la biblioteca de otros programas de DJ: Rekordbox (exportación XML), VirtualDJ
    (database.xml y sus listas .vdjfolder) y Mixxx (mixxxdb.sqlite). Trae BPM y rejilla, tonalidad,
    cue, hot cues, puntos de mezcla, valoraciones, veces reproducida y listas.
    Las rutas de Windows o de otro disco se buscan por nombre de archivo en la biblioteca de TornaDJ.
*/
enum class Source { Rekordbox, VirtualDJ, Mixxx };

struct Track
{
    juce::String path, title, artist, album, genre, year, comment;
    double bpm = 0, firstBeat = -1, duration = 0;
    std::vector<double> beats;   // rejilla variable (rekordbox con varios cambios de tempo)
    int beatsBar = 0;
    int key = -1, rating = 0, playCount = 0;
    double cue = -1, mixIn = -1, mixOut = -1;
    std::array<double, kNumHotcues> hot { -1, -1, -1, -1, -1, -1, -1, -1 };
    juce::String id;   // identificador en el programa de origen (para las listas)
};
struct List { juce::String name; juce::StringArray paths; };
struct Result
{
    juce::String sourceName;
    std::vector<Track> tracks;
    std::vector<List> lists;
    juce::String error;
};

Result readRekordbox (const juce::File& xml);
Result readVirtualDJ (const juce::File& databaseXml);      // también lee las listas que haya junto a ella
Result readMixxx (const juce::File& sqlite);
Result read (Source s, const juce::File& f);

/** Dónde suele estar la base de datos de cada programa en este equipo ({} si no se encuentra). */
juce::File findDefault (Source s);
juce::String sourceName (Source s);

/** Tonalidad escrita como «Am», «F#m», «Db», «8A», «10B» u Open Key «1m»/«1d» → 0-23 (−1 si no se entiende). */
int parseKey (const juce::String& text);

struct Options { bool grids = true, cues = true, ratings = true, lists = true, tagsIfEmpty = true; };
struct Report
{
    int imported = 0, relinked = 0, lists = 0;
    juce::StringArray missing;
};
/** Vuelca lo importado en la biblioteca. Bloquea (lee etiquetas de los archivos nuevos): llamar desde un hilo. */
Report apply (Library& lib, const Result& r, const Options& o, std::function<void (float)> progress = {},
              const std::atomic<bool>* cancel = nullptr);
} // namespace torna::importer
