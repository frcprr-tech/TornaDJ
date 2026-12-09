#pragma once

#include <juce_graphics/juce_graphics.h>
#include "engine/Common.h"
#include <functional>
#include <memory>
#include <map>

namespace torna::video
{
/**
    Vídeo de una canción. FFmpeg lo decodifica en un hilo propio, a 1280×720 (hasta 30 fps), en una
    ventana deslizante alrededor de lo que suena (unos 4 s por delante y 1,5 s por detrás): así la
    memoria no crece con la duración del vídeo. Si saltas (hot cue, loop largo, scratch hacia atrás
    lejos) se vuelve a abrir en el punto nuevo. Mientras llega el fotograma exacto se muestra el
    último que había (nunca un parpadeo a negro). Para archivos de solo audio guarda la carátula.
*/
class Clip : public juce::ReferenceCountedObject
{
public:
    using Ptr = juce::ReferenceCountedObjectPtr<Clip>;
    explicit Clip (const juce::File& f);
    ~Clip() override;

    const juce::File file;
    std::atomic<bool> hasVideo { false }, finished { false };
    std::atomic<bool> hwFailed { false };   // la tarjeta gráfica no pudo decodificar este vídeo: se hace con la CPU
    std::atomic<double> fps { 25.0 };
    static constexpr int kW = 1280, kH = 720;

    int numFrames() const { const juce::ScopedLock sl (lock); return (int) window.size(); }
    /** Fotograma de 'seconds' (o el último mostrado si aún no llegó). Seguro entre hilos. */
    juce::Image frameAt (double seconds);
    juce::Image getCover() const { const juce::ScopedLock sl (lock); return cover; }
    void setCover (const juce::Image& im) { const juce::ScopedLock sl (lock); cover = im; }

    /** Karaoke CD+G: si la canción trae su «.cdg» al lado, sus gráficos son el vídeo. */
    void setCdg (std::unique_ptr<class CdgPlayer> p);
    bool isCdg() const { const juce::ScopedLock sl (lock); return cdg != nullptr; }

    /** Empieza a decodificar en su propio hilo (lo llama el decodificador al ver que es un vídeo). */
    void startStreaming (const juce::File& ffmpeg);
    /** Memoria aproximada que ocupa (para el indicador de RAM). */
    size_t memoryBytes() const;

private:
    friend class Streamer;
    class Streamer;
    mutable juce::CriticalSection lock;
    std::map<int, juce::MemoryBlock> window;   // número de fotograma → JPEG
    juce::Image cover, cached;
    int cachedIndex = -1;
    std::atomic<int> want { 0 };
    std::unique_ptr<Streamer> streamer;
    std::unique_ptr<class CdgPlayer> cdg;
};

/** Decodifica vídeos y carátulas de uno en uno en un hilo propio. */
/** Tarjeta gráfica para el vídeo: decodificar (VAAPI, NVDEC, QSV) y codificar la grabación (NVENC, VAAPI, QSV). */
std::atomic<bool>& useGpu();
/** Solo se ve la vista previa pequeña: los vídeos se decodifican a 640×360 (4 veces menos trabajo para FFmpeg
    y para descomprimir cada fotograma). Al abrir la salida, grabar o emitir se vuelve a 1280×720. */
std::atomic<bool>& lightDecode();
/** Modo para PC viejos o con poca potencia: 15 imágenes por segundo, los vídeos siempre a 640×360 (se agrandan
    al mostrarlos). Se nota menos nitidez, pero el audio no sufre. */
std::atomic<bool>& lowPower();
/** ¿Se puede decodificar vídeo con la tarjeta gráfica (VA-API: Intel y AMD)? Se comprueba una vez (bloquea la primera vez). */
bool hwDecodeAvailable();
/** Argumentos de FFmpeg para decodificar con VA-API (vacío si no hay o está apagado). */
juce::StringArray hwDecodeArgs();
/** Cuántos vídeos se están decodificando ahora con la tarjeta gráfica (para Ajustes y el registro). */
std::atomic<int>& hwDecodeActive();
/** Decodificar con VA-API (apagado de serie: con algunos controladores daba fotogramas con franjas negras). */
std::atomic<bool>& hwDecodeEnabled();
/** Codificador H.264 que funciona en este equipo (se prueba una vez con un vídeo de medio segundo):
    «h264_nvenc», «h264_vaapi», «h264_qsv» o «libx264». */
juce::String bestEncoder();
/** El codificador si ya se probó; vacío si aún no (no bloquea). */
juce::String knownEncoder();
/** Argumentos de FFmpeg para ese codificador: los globales (antes de la entrada) y los de salida. */
void encoderArgs (const juce::String& encoder, juce::StringArray& globalArgs, juce::StringArray& outputArgs);
/** Descripción para la interfaz («NVIDIA (NVENC)», «Intel/AMD (VAAPI)», «procesador (x264)»). */
juce::String encoderDescription (const juce::String& encoder);

class Decoder : private juce::Thread
{
public:
    Decoder() : juce::Thread (juce::String::fromUTF8 ("TornaDJ vídeo")) { startThread (juce::Thread::Priority::low); }
    ~Decoder() override { signalThreadShouldExit(); wake.signal(); stopThread (4000); }
    void request (Clip::Ptr c);
private:
    void run() override;
    void decode (Clip& c);
    juce::CriticalSection lock;
    std::vector<Clip::Ptr> queue;
    juce::WaitableEvent wake;
};

/** Escribe la mezcla de vídeo (fotogramas BGRA) a un MP4 con FFmpeg; al terminar une el audio grabado. */
class Recorder
{
public:
    ~Recorder() { stop ({}); }
    bool start (const juce::File& tempVideo, int w, int h, int fps);
    void pushFrame (const juce::Image& frame);        // desde el hilo del compositor
    /** Cierra el vídeo y, si se da un WAV, crea el MP4 final con audio. Devuelve el archivo final. */
    juce::File stop (const juce::File& wavToMux);
    bool isRecording() const { return pipe != nullptr; }
private:
    FILE* pipe = nullptr;
    juce::File temp;
    int width = 0, height = 0, rate = 30;
public:
    juce::String encoder;   // con qué se está codificando la grabación
private:
    double startTime = 0;
    juce::int64 written = 0;
    juce::CriticalSection lock;
    juce::HeapBlock<juce::uint8> row;
};
} // namespace torna::video
