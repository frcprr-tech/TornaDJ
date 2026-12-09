// TornaDJ — fuentes de vídeo extra que se ponen encima de la mezcla: sampler de vídeo (clips cortos e
// imágenes que se disparan como sonidos), cámaras (webcam, capturadora), pase de diapositivas y la pantalla
// de karaoke entre canciones (imagen de fondo + los próximos cantantes).
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <juce_graphics/juce_graphics.h>
#include <juce_events/juce_events.h>
#include <atomic>
#include <map>
#include <memory>
#include <vector>

namespace torna::video
{
/** Lee un flujo MJPEG (fotogramas JPEG seguidos) de un proceso de FFmpeg y separa los fotogramas. */
struct MjpegSplitter
{
    juce::MemoryBlock pending;
    /** Añade bytes y devuelve los JPEG completos que haya. */
    std::vector<juce::MemoryBlock> push (const void* data, size_t n);
};

class Sources
{
public:
    static constexpr int kSlots = 8;
    static constexpr int kW = 640, kH = 360;   // resolución de los clips del sampler y de la cámara

    // ---------------------------------------------------------------- sampler de vídeo
    struct Sample
    {
        juce::String name;
        juce::File file;
        double start = 0.0, length = 0.0;   // trozo del archivo (length 0: todo, hasta 20 s)
        bool loop = false;                  // repetir mientras siga disparado (si no, una vez)
        int place = 0;                      // 0 pantalla completa, 1 recuadro arriba a la derecha
        bool beatSync = false;              // que dure justo 1, 2, 4… compases del plato principal
        // fotogramas ya preparados (JPEG, para no gastar memoria)
        std::vector<juce::MemoryBlock> frames;
        double fps = 25.0;
        bool ready = false, failed = false;
        juce::String error;
        juce::var toVar() const;
        static Sample fromVar (const juce::var& v);
    };
    Sources();
    ~Sources();

    /** Pone un archivo (vídeo, GIF o imagen) en un hueco y lo prepara en segundo plano. */
    void loadSample (int slot, const Sample& s);
    void clearSample (int slot);
    Sample sampleInfo (int slot) const;   // sin los fotogramas
    void trigger (int slot);              // si ya suena ese hueco, lo para
    void stopAll();
    int playingSlot() const { return playing.load(); }
    /** Guarda / recupera la configuración del sampler (archivos y ajustes). */
    juce::var samplerState() const;
    void restoreSampler (const juce::var& v);
    std::function<void()> onChanged;      // un hueco terminó de prepararse (hilo de mensajes)

    /** Graba en el hueco los próximos 'seconds' segundos de la salida de vídeo (lo llama el compositor con cada fotograma). */
    void recordInto (int slot, double seconds, const juce::String& name);
    bool isRecording() const { return recSlot.load() >= 0; }
    void feedRecorder (const juce::Image& output, double now);

    // ---------------------------------------------------------------- cámaras
    struct Camera { juce::String name, device; };
    /** Cámaras conectadas (Linux: /dev/video*; Windows: dispositivos DirectShow). Puede tardar un poco. */
    static std::vector<Camera> listCameras();
    bool startCamera (const Camera& c, int place, juce::String& error);
    void stopCamera();
    bool cameraOn() const { return camThread != nullptr; }
    juce::String cameraName() const;
    std::atomic<int> cameraPlace { 1 };   // 0 pantalla completa, 1 recuadro

    // ---------------------------------------------------------------- pase de diapositivas
    void startSlides (const juce::File& folder, double secondsEach, bool shuffle, int place);
    void stopSlides();
    bool slidesOn() const { return slidesActive.load(); }
    int slideCount() const;

    // ---------------------------------------------------------------- pantalla de karaoke entre canciones
    void setKaraokeBreak (const juce::Image& background, const juce::StringArray& nextSingers, bool on);
    bool karaokeBreakOn() const { return kbOn.load(); }

    /** Lo dibuja el compositor encima de la mezcla. 'beatSeconds' = un tiempo del plato principal (0 si no hay). */
    void draw (juce::Graphics& g, int W, int H, double now, double beatSeconds);
    /** Pantalla de karaoke entre canciones (cuando no suena nada): true si la dibujó. */
    bool drawKaraokeBreak (juce::Graphics& g, int W, int H, double now);
    /** ¿Hay algo que mostrar encima? (para no gastar si no) */
    bool anyActive() const { return playing.load() >= 0 || cameraOn() || slidesOn(); }

private:
    class Preparer;
    class CameraThread;
    mutable juce::CriticalSection lock;
    std::array<Sample, kSlots> slots;
    std::atomic<int> playing { -1 };
    double playStart = 0;
    std::unique_ptr<Preparer> preparer;

    std::atomic<int> recSlot { -1 };
    double recUntil = 0, recLast = 0, recSeconds = 0;
    juce::String recName;
    std::vector<juce::MemoryBlock> recFrames;

    std::unique_ptr<CameraThread> camThread;

    std::atomic<bool> slidesActive { false };
    juce::Array<juce::File> slideFiles;
    double slideEach = 6.0, slidesStart = 0;
    int slidesPlace = 0;
    std::map<int, juce::Image> slideCache;

    std::atomic<bool> kbOn { false };
    juce::Image kbBackground;
    juce::StringArray kbSingers;

    juce::Image decoded; int decodedSlot = -1, decodedIndex = -1;
    std::shared_ptr<bool> alive = std::make_shared<bool> (true);   // para avisos que llegan después de destruirse
    void notifyChanged();
    static void drawPlaced (juce::Graphics& g, const juce::Image& im, int W, int H, int place, float alpha);
};
} // namespace torna::video
