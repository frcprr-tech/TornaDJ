// TornaDJ — grabación editable: registro de la sesión y edición sin perder calidad
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "../engine/Common.h"
#include <functional>

namespace torna::mixedit
{
/** Lo que hacía cada plato en un instante de la grabación. */
struct DeckSnap
{
    int path = -1;                  // índice en la lista de canciones (-1 = vacío)
    double pos = 0;                 // segundos de la canción
    bool playing = false;
    double tempo = 1, bpm = 0, firstBeat = 0;
    float gain = 0;                 // cuánto se oía (fader × crossfader)
};
struct Snap { double t = 0; std::array<DeckSnap, kNumDecks> d; };

/** Registro de la sesión que se graba junto al WAV («…​.wav.tornadj-sesion»). */
class SessionLog
{
public:
    static juce::File fileFor (const juce::File& wav) { return wav.getSiblingFile (wav.getFileName() + ".tornadj-sesion"); }
    void begin (const juce::File& wav);
    void add (double t, const std::array<DeckSnap, kNumDecks>& decks, const juce::StringArray& paths);
    void end();
    bool isOpen() const { return out != nullptr; }
    /** Lee un registro: instantes y canciones. */
    static bool load (const juce::File& wav, std::vector<Snap>& snaps, juce::StringArray& paths);
private:
    std::unique_ptr<juce::FileOutputStream> out;
    juce::StringArray known;
};

/** Una canción en la grabación y una mezcla entre dos. */
struct Segment { int path = -1; double start = 0, end = 0; };
struct Transition { int fromPath = -1, toPath = -1; double start = 0, end = 0; int index = 0; };
void analyse (const std::vector<Snap>& snaps, std::vector<Segment>& segments, std::vector<Transition>& transitions);

/** Trozo de la grabación original que se conserva (en muestras). */
struct Piece { juce::int64 from = 0, to = 0; };

/** Proyecto de edición: qué trozos se conservan (la grabación original nunca se toca). */
struct Project
{
    juce::File recording;
    double sampleRate = 48000;
    juce::int64 length = 0;
    std::vector<Piece> pieces;
    std::vector<std::vector<Piece>> undo;
    double outputSeconds() const;
    /** Tiempo de la grabación original → tiempo en el resultado (-1 si se quitó). */
    double mapTime (double original) const;
};
bool open (const juce::File& wav, Project& p, juce::String& error);

/** Quita un tramo (segundos de la grabación original). */
void cut (Project& p, double from, double to);
/**
    Arregla una mezcla que salió mal: se quita el tramo donde chocaban las dos canciones y se unen
    en un comienzo de compás de cada una (la que sale termina en un compás, la que entra empieza
    en otro), con un fundido corto. Usa el registro de la sesión para saber dónde caen los compases.
*/
bool fixTransition (Project& p, const std::vector<Snap>& snaps, const Transition& t, juce::String& error);
/** Compás más cercano (en tiempo de la grabación) de la canción «path» a partir de un instante. */
double barTime (const std::vector<Snap>& snaps, int path, double near, bool before);

/** Escribe el resultado (WAV 24 bits o FLAC) uniendo los trozos con fundidos de 30 ms. */
bool render (const Project& p, const juce::File& out, bool flac, std::function<void (float)> progress, juce::String& error,
             double crossfadeSeconds = 0.03);
/** Para escuchar antes de exportar: el resultado entre outStart y outStart+outLength (segundos del resultado), en memoria,
    con los mismos fundidos que «render». */
bool renderSection (const Project& p, double outStart, double outLength, juce::AudioBuffer<float>& out, juce::String& error,
                    double crossfadeSeconds = 0.03);
/** Un tramo de la grabación original tal cual (segundos de la grabación). */
bool readOriginal (const Project& p, double from, double length, juce::AudioBuffer<float>& out, juce::String& error);
/** Como mapTime, pero si ese instante se quitó, el más cercano que se conserva (hacia delante o hacia atrás). */
double mapTimeNear (const Project& p, double original, bool forward);
} // namespace torna::mixedit
