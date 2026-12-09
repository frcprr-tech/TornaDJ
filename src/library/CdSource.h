// TornaDJ — hacer sonar música directamente desde la unidad de CD: CD de audio y CD/DVD de datos (MP3…).
//   CD de datos: es una carpeta más (la del disco montado); sus canciones no se guardan en la biblioteca.
//   CD de audio: cada pista se lee (una vez) a un WAV temporal y desde ahí suena como cualquier canción.
//   Los nombres de las pistas se buscan en MusicBrainz. Al sacar el disco, todo lo temporal se olvida.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "CdRip.h"
#include <functional>
#include <map>
#include <atomic>
#include <memory>
#include <mutex>
#include <vector>

namespace torna
{
class Library;

namespace cdsource
{
struct Track
{
    int index = 0;              // 0 = primera pista de audio
    juce::String title, artist;
    double seconds = 0;
    juce::File wav;             // dónde queda al leerla (existe = ya leída)
};

struct Disc
{
    enum class Kind { None, Audio, Data };
    Kind kind = Kind::None;
    juce::String device;        // «/dev/sr0» o «E:»
    juce::File root;            // CD de datos: dónde está montado
    juce::String label;         // nombre del disco (datos) o «Artista — Álbum» (audio)
    juce::String album, artist;
    cdrip::Toc toc;
    std::vector<Track> tracks;
    juce::String signature;     // cambia al cambiar de disco
    juce::String note;          // aviso: falta cdparanoia, el disco no está montado…
    juce::String probe;         // huella rápida (unidad, número de serie…): si no cambia, no se vuelve a leer el índice
    bool namesSearched = false; // ya se preguntó a MusicBrainz
    bool present() const { return kind != Kind::None; }
};

/** Carpeta de las pistas leídas (temporal). */
juce::File cacheRoot();
/** ¿Es una pista de CD de audio (leída o por leer)? No hace falta tener el reproductor. */
bool isCdTrackPath (const juce::String& path);

/** Mientras exista, la unidad la usa otra cosa (pasar el CD a música, grabar): el reproductor de CD espera. */
struct DriveUse
{
    DriveUse();
    ~DriveUse();
};
/** Hay algo usando la unidad (ripeo o grabación). */
bool driveInUseElsewhere();

class Player : private juce::Thread
{
public:
    explicit Player (Library& library);
    ~Player() override;

    Disc disc() const;
    /** En el hilo de mensajes, cuando se mete o se saca un disco o llegan los nombres. */
    std::function<void()> onChange;

    /** Una pista del disco que está en la unidad (o ya leída): se puede cargar. */
    bool canProvide (const juce::File& f) const;
    /** Lee la pista si hace falta. Progreso y fin, en el hilo de mensajes. */
    void request (const juce::File& wav, std::function<void (float)> progress, std::function<void (bool ok, const juce::String& error)> done);
    /** Se dejó de querer (se cargó otra en ese plato): si aún no empezó, no se lee. */
    void forget (const juce::File& wav);
    /** Vuelve a mirar la unidad enseguida. */
    void rescanNow() { notify(); }
    /** Abre la bandeja. */
    void eject();

private:
    void run() override;
    void detect();
    void setDisc (Disc d);
    bool readTrackNow (const Track& t, std::function<void (float)> progress, std::function<bool()> cancelled, juce::String& error);
    void lookupNames();

    Library& library;
    mutable std::mutex lock;
    Disc current;
    struct Request { juce::File wav; std::function<void (float)> progress; std::function<void (bool, const juce::String&)> done; };
    std::vector<Request> requests;
    int prefetchAfter = -1;     // tras leer una pista, se adelanta la siguiente (para el automix)
    juce::uint32 lastPoll = 0;
    juce::String mountTried;
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>> (true);
};
} // namespace cdsource
} // namespace torna
