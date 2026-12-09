#pragma once
#include <mutex>

#include "Video.h"
#include "engine/AudioEngine.h"
#include "engine/Lyrics.h"

namespace torna::video
{
enum class Transition : int { Fade = 0, Cut, Wipe, Slide, Zoom, Count };
enum Effect : int { FxMono = 1, FxInvert = 2, FxStrobe = 4, FxMirror = 8, FxPixel = 16, FxKaleido = 32 };

/**
    Mezclador de vídeo: compone 30 veces por segundo, en su propio hilo, la imagen de salida
    (1280×720) a partir de los dos platos. Cada plato aporta su vídeo, o un visualizador animado
    (carátula + ondas + pulso al ritmo) si la canción es solo audio. Transiciones, efectos,
    títulos automáticos y texto propio. La interfaz solo copia la última imagen.
*/
class Sources;
class Mixer : private juce::Thread
{
public:
    static constexpr int W = 1280, H = 720, FPS = 30;

    explicit Mixer (AudioEngine& e);
    ~Mixer() override;

    /** Cambia lo que muestra un plato (hilo de mensajes). */
    void setDeck (int deck, TrackData::Ptr track, Clip::Ptr clip);
    Clip::Ptr getClip (int deck) const { const juce::ScopedLock sl (lock); return decks[(size_t) deck].clip; }

    std::atomic<int> transition { 0 }, effects { 0 };
    std::atomic<bool> followAudio { true }, showTitles { true }, enabled { true };
    std::atomic<float> crossfader { 0.5f };
    std::atomic<bool> showLyrics { false };
    std::atomic<int> karaokeBg { 0 };                         // fondo de la letra: 0 el vídeo o la animación · 1 un color
    std::atomic<juce::uint32> karaokeBgColour { 0xff101830u };
    std::atomic<bool> lyricsOnScreen { false };
    std::atomic<bool> lyricsAuto { true };
    /** Solo se ve la vista previa pequeña (sin ventana de salida, grabación ni emisión): basta con 15 fotogramas/s. */
    std::atomic<bool> previewOnly { false };
    std::atomic<float> avgComposeMs { 0.0f };       // lo que tarda en componer cada imagen (media de 150): para avisar si el equipo no da       // sincronía automática de la letra con la voz separada
    /** Lo que tarda el sonido en salir por los altavoces (búfer + tarjeta), en segundos: la letra se retrasa
        eso para ir con lo que se OYE y no con lo que el motor acaba de calcular. Lo pone la ventana principal. */
    std::atomic<float> audioLatency { 0.0f };
    std::atomic<float> lyricsOffset { 0.0f };   // segundos: + la letra sale antes, − después (ajuste general)   // lo calcula el compositor: hay letra visible ahora
    void setLyrics (int deck, Lyrics::Ptr l) { const juce::ScopedLock sl (lock); decks[(size_t) deck].lyrics = l; }
    Lyrics::Ptr getLyrics (int deck) const { const juce::ScopedLock sl (lock); return decks[(size_t) deck].lyrics; }
    /** Plato que se está viendo/oyendo principalmente (según el crossfader). */
    int mainDeck() const { const int m = lastMain.load(); return m < 0 ? 0 : m; }
    void setText (const juce::String& t) { const juce::ScopedLock sl (lock); customText = t; }
    /** Imagen fija abajo a la derecha (el código QR de las peticiones) con un texto encima. */
    void setOverlay (const juce::Image& im, const juce::String& caption) { const juce::ScopedLock sl (lock); overlay = im; overlayCaption = caption; }
    juce::String getText() const { const juce::ScopedLock sl (lock); return customText; }
    /** Sampler de vídeo, cámaras, diapositivas y pantalla de karaoke entre canciones (encima de la mezcla). */
    Sources& sources() { return *extra; }

    /** Marca propia (logo + nombre del bar, discoteca o DJ) en una esquina. */
    struct Brand
    {
        juce::Image logo;
        juce::String name, tagline;
        int corner = 0;                 // 0 arriba izq., 1 arriba der., 2 abajo izq., 3 abajo der.
        bool onScreen = false, onStream = false;
        float scale = 1.0f;
        juce::Colour accent { 0xffd4af37 };   // dorado
        bool any() const { return name.isNotEmpty() || logo.isValid(); }
        // logo ya reducido al tamaño exacto en pantalla (con filtro de área: sin dientes de sierra)
        // (caché compartida entre las copias de la marca; cada tamaño se prepara una sola vez)
        std::shared_ptr<std::map<juce::int64, juce::Image>> logoCache = std::make_shared<std::map<juce::int64, juce::Image>>();
        bool logoRound = true;   // logo cuadrado y opaco → círculo; si no (transparente o alargado), entero
    };
    void setBrand (const Brand& b) { const juce::ScopedLock sl (lock); brand = b; }
    Brand getBrand() const { const juce::ScopedLock sl (lock); return brand; }
    /** Dibuja la marca. 'px' = píxeles de pantalla por píxel de 1280×720 (1,5 a 1920×1080): se dibuja nítida a ese tamaño. */
    static void drawBrand (juce::Graphics& g, Brand& b, int W, int H, float px = 1.0f);
    static std::mutex& logoCacheLock() { static std::mutex m; return m; }
    /** Cómo cabe el lema: 0 en una línea, 1 en dos líneas, 2 no cabe ni en dos (se recorta). */
    static int brandFit (const Brand& b);
    /** Reducción de calidad (promedio de áreas, por mitades) para logos grandes. */
    static juce::Image downscale (const juce::Image& src, int w, int h);

    /** Tamaño de la ventana de salida (proyector) en píxeles físicos; 0×0 si está cerrada. El compositor deja
        además la imagen ya escalada a ese tamaño (escalado bilineal propio, en su hilo): así la ventana solo la
        copia, sin escalar en el hilo de la interfaz (a pantalla completa era lo que más CPU gastaba). */
    void setScreenSize (int w, int h, bool fillScreen) { screenW.store (w); screenH.store (h); screenFill.store (fillScreen); }
    juce::Image latestScaled() const { const juce::ScopedLock sl (outLock); return scaledOut; }
    /** Escalado bilineal rápido de ARGB a ARGB (encaja o llena, centrado; el resto en negro). */
    static void scaleInto (const juce::Image& src, juce::Image& dst, bool fillDst);
    /** Última imagen compuesta para la pantalla / el proyector (copia barata: las imágenes de JUCE comparten datos). */
    juce::Image latest() const { const juce::ScopedLock sl (outLock); return output; }
    /** La misma imagen para grabar y emitir (con o sin la marca, según se elija). */
    juce::Image latestStream() const { const juce::ScopedLock sl (outLock); return streamOut.isValid() ? streamOut : output; }
    /** Llamada (en el hilo del compositor) con cada fotograma para emitir. */
    void setStreamSink (std::function<void (const juce::Image&)> f) { const juce::ScopedLock sl (lock); onStreamFrame = std::move (f); }
    std::atomic<juce::uint32> frameCounter { 0 };

    Recorder recorder;

private:
    void run() override;
    void compose (juce::Image& target);
    void renderDeck (juce::Graphics& g, int d, juce::Rectangle<int> area, double pos);
    void renderVisualizer (juce::Graphics& g, int d, juce::Rectangle<int> area, double pos);
    void applyEffects (juce::Image& im, int fx, float strobe);

    struct DeckIn
    {
        TrackData::Ptr track;
        Clip::Ptr clip;
        Lyrics::Ptr lyrics;
        double shownSince = 0;
        // análisis de la voz para el barrido de la letra (se repite si cambian la letra o los stems)
        const Lyrics* voiceLyrics = nullptr; const void* voiceStems = nullptr; bool voiceFull = false, voiceAuto = true;
        double lastPos = -1, lastPosTime = 0;
    };
    AudioEngine& engine;
    mutable juce::CriticalSection lock, outLock;
    std::array<DeckIn, kNumDecks> decks;
    juce::String customText, overlayCaption;
    juce::Image overlay;
    juce::Image output, work, deckImg[2], streamOut, streamWork, scaledOut, scaledWork;
    std::atomic<int> screenW { 0 }, screenH { 0 };
    std::atomic<bool> screenFill { false };
    Brand brand;
    double profDeck = 0, profLyrics = 0, profDecode = 0;
    std::function<void (const juce::Image&)> onStreamFrame;
    std::atomic<int> lastMain { -1 };
    void renderLyrics (juce::Graphics& g, const Lyrics& l, double pos, juce::Colour accent);
    double titleStart = -100;
    juce::Image logo;
    std::unique_ptr<Sources> extra;
};
} // namespace torna::video
