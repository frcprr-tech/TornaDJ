// TornaDJ — vigilante de rendimiento: anota bloqueos de la interfaz, cortes de audio (xruns) y memoria. AGPLv3.
#pragma once
#include <juce_audio_devices/juce_audio_devices.h>
#include "engine/AudioEngine.h"

namespace torna
{
/**
    Un hilo propio mira cada 100 ms si la interfaz sigue respondiendo (el hilo de la interfaz llama a
    beat() en cada fotograma). Si pasa más de medio segundo sin latido, anota el bloqueo y cuánto duró;
    también anota los cortes de audio (xruns) de la tarjeta y, cada minuto, la memoria y la CPU.
    Todo va a «rendimiento.log» en la carpeta de datos (máximo 1 MB; el anterior se guarda como .1).
    Sirve para diagnosticar «casi cuelgues» en el equipo del usuario sin tener que reproducirlos.
*/
class Watchdog;
/** Mide las etapas de un trabajo en el hilo de la interfaz; anota las lentas (> 80 ms). */
struct LoadStages
{
    LoadStages (Watchdog* w, juce::String what) : wd (w), name (std::move (what)) {}
    void mark (const char* stage);
    Watchdog* wd;
    juce::String name;
    double last = juce::Time::getMillisecondCounterHiRes();
};

class Watchdog : private juce::Thread
{
public:
    Watchdog (const juce::File& logFile, juce::AudioDeviceManager& devices);
    ~Watchdog() override;
    void beat() { lastBeat.store (juce::Time::getMillisecondCounterHiRes()); beats.fetch_add (1, std::memory_order_relaxed); }
    /** Lo que se esté haciendo (cargar «x», analizar…): se anota junto a un bloqueo. */
    void setContext (const juce::String& what);
    juce::File file() const { return log; }
    int stallsSeen() const { return stalls.load(); }
    /** Bloqueos en los que la pila mostraba el dibujo con la tarjeta gráfica (Direct2D / controlador). */
    int gpuStallsSeen() const { return gpuStalls.load(); }
    void note (const juce::String& line) { write (line); }
    /** El motor (para anotar las llamadas de audio que llegan tarde). */
    void setEngine (AudioEngine* e) { engine = e; }
    /** La canción que suena (se anota con los retrasos de audio). */
    void setNowPlaying (const juce::String& what) { const juce::ScopedLock sl (lock); nowPlaying = what; }
private:
    void run() override;
    void write (const juce::String& line);
    juce::File log;
    juce::AudioDeviceManager& devices;
    std::atomic<AudioEngine*> engine { nullptr };
    juce::String nowPlaying;
    std::atomic<double> lastBeat { 0 };
    std::atomic<int> gpuStalls { 0 };
    std::atomic<int> stalls { 0 };
    std::atomic<int> beats { 0 };   // fotogramas de la interfaz (para los fps de cada minuto)
    juce::CriticalSection lock;
    juce::String context;
    void* uiThread = nullptr;
    juce::StringArray stacks;   // solo lo usa el hilo del vigilante
};
}
