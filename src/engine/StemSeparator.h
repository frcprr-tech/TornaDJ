#pragma once

#include "TrackData.h"
#include <functional>
#include <memory>

namespace torna::stems
{
/**
    Separación propia por procesado de señal (sin redes neuronales), en un solo pase y con poca memoria:
     - STFT de 4096 puntos (salto de 1024) de los dos canales.
     - HPSS: mediana temporal (armónico) frente a mediana frecuencial (percusivo) → máscaras suaves.
     - Batería = parte percusiva · Bajo = parte armónica por debajo de ~200 Hz ·
       Voz = parte armónica de 180 Hz a 8 kHz que está en el centro de la imagen estéreo.
     - Melodía = el resto (implícito: siempre suma la canción exacta).
    Tarda unos segundos por canción y funciona en cualquier equipo.
*/
std::unique_ptr<StemSet> separateDsp (const TrackData& track, const std::atomic<bool>& cancel,
                                      const std::function<void (float)>& progress = {});

/** ¿Está instalado Demucs (separación por red neuronal, MIT) en el sistema? */
juce::File findDemucs();

/**
    Separación de alta calidad con Demucs (htdemucs) si está instalado. Guarda el resultado en
    caché (~/.cache/TornaDJ/stems) para no repetirlo. Puede tardar minutos en CPU.
*/
std::unique_ptr<StemSet> separateDemucs (const TrackData& track, const std::atomic<bool>& cancel, juce::String& error,
                                         const std::function<void (float)>& progress = {}, bool yieldToDecks = true);

/** Ejecuta Demucs y deja los stems en la caché (para preparar listas enteras por adelantado).
    Con «yieldToDecks», cede el paso: espera mientras los platos necesitan Demucs (karaoke, lo que suena)
    y, si lo necesitan a mitad, para y vuelve a empezar esa canción después. Así nunca hay dos Demucs a la vez. */
bool demucsToCache (const juce::File& file, const std::atomic<bool>& cancel, juce::String& error,
                    const std::function<void (float)>& progress, juce::File& stemsDir, bool yieldToDecks = true);

/** Cuántos trabajos de Demucs para los platos hay en marcha (la preparación por lotes espera a que sea 0). */
std::atomic<int>& deckDemucsBusy();

/** Carpeta de caché de Demucs para un archivo (…/htdemucs con vocals/drums/bass.wav). */
juce::File demucsCacheDir (const juce::File& audio);
/** ¿Ya tiene stems de alta calidad (Demucs) guardados? */
bool hasDemucsCache (const juce::File& audio);

/** «cuda» si la tarjeta gráfica puede acelerar Demucs (NVIDIA CUDA o AMD ROCm), si no «cpu». Se comprueba una vez. */
juce::String demucsDevice (const juce::File& demucsExe);
/** Desactivar la aceleración por tarjeta gráfica (si da problemas). */
std::atomic<bool>& allowGpu();

/**
    Demucs por trozos de ~30 s, empezando por el que está sonando y siguiendo hacia delante:
    cada trozo terminado se marca como listo en «out» (que ya está publicado y se oye), y donde
    aún no hay IA se oye la separación propia. Al terminar guarda la canción entera en caché.
    «playhead» dice en qué segundo va la canción (para priorizar si saltas a otra parte).
*/
bool separateDemucsProgressive (const TrackData& track, StemSet& out, const juce::File& demucsExe,
                                const std::atomic<bool>& cancel, std::function<double()> playhead,
                                std::function<void (float)> progress, juce::String& error,
                                std::function<bool()> stillWanted = {});

/** Hilo que separa stems de las pistas cargadas, de una en una. */
class StemWorker : private juce::Thread
{
public:
    using Done = std::function<void (TrackData::Ptr, StemSet*, juce::String status)>;
    StemWorker (Done cb);
    ~StemWorker() override;

    /** mode: 1 = DSP propio, 2 = DSP y Demucs por trozos, 3 = DSP y Demucs de la canción entera.
        Si ya hay stems de IA guardados se cargan enseguida, aparte, sin esperar a la cola.
        «urgent» (karaoke, el plato que suena): va el primero y, si hace falta Demucs, interrumpe un trabajo que no lo sea. */
    void request (TrackData::Ptr t, int mode, bool urgent = false);
    /** -1: nada pedido para esa pista · 0: se está preparando ahora · n: hay n trabajos antes. */
    int queuePosition (const TrackData* t) const;
    std::atomic<float> progress { 0.0f };
    std::atomic<bool> busy { false };
    /** Segundo que suena de una pista (para que Demucs empiece por ahí). Lo pone la interfaz. */
    std::function<double (const TrackData&)> playheadOf;

private:
    void run() override;
    void loadCachedAsync (TrackData::Ptr t);
    struct Job { TrackData::Ptr track; int mode = 0; bool urgent = false; };
    Done done;
    juce::CriticalSection lock;
    std::vector<Job> queue;
    std::atomic<const TrackData*> working { nullptr };
    std::atomic<bool> workingUrgent { false }, preempt { false };
    std::vector<const TrackData*> loadingCached;   // con «lock»
    std::shared_ptr<std::atomic<bool>> cachedCancel = std::make_shared<std::atomic<bool>> (false);
    juce::WaitableEvent wake;
    std::atomic<bool> cancel { false };
    std::shared_ptr<bool> alive = std::make_shared<bool> (true);
};
} // namespace torna::stems
