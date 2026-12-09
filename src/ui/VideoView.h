#pragma once

#include "Ui.h"
#include "video/VideoMixer.h"
#include "video/VideoStream.h"
#include <juce_opengl/juce_opengl.h>

namespace torna
{
/** Muestra la salida del mezclador de vídeo, ajustada al tamaño y sin deformar. */
class VideoScreen : public juce::Component, private juce::Timer, private juce::OpenGLRenderer
{
public:
    explicit VideoScreen (video::Mixer& m, bool lightweight) : mixer (m), light (lightweight)
    {
        setOpaque (true);
        startTimerHz (light ? 15 : 30);
    }
    ~VideoScreen() override { setGpu (false); }

    /** Salida por la tarjeta gráfica (OpenGL): la imagen se escala en la GPU en vez de en la CPU.
        Si en 4 s no ha dibujado nada (controlador roto), se vuelve sola al dibujo normal. */
    void setGpu (bool on)
    {
        if (on == (gl != nullptr)) return;
        if (on && gpuBroken) return;
        if (on)
        {
            gl = std::make_unique<juce::OpenGLContext>();
            gl->setRenderer (this);
            gl->setComponentPaintingEnabled (true);
            gl->setContinuousRepainting (false);
            glFrames.store (0);
            glSince = juce::Time::getMillisecondCounter();
            gl->attachTo (*this);
        }
        else
        {
            gl->detach();
            gl.reset();
        }
        repaint();
    }
    bool usingGpu() const { return gl != nullptr; }
    int gpuFrames() const { return glFrames.load(); }
    static inline bool gpuBroken = false;   // falló una vez: no se vuelve a intentar hasta reiniciar
    std::function<void (const juce::String&)> onGpuMessage;

    void paint (juce::Graphics& g) override
    {
        if (gl != nullptr && ! light)
        {
            // por la tarjeta gráfica: el mezclador no escala nada, la GPU lo lleva al tamaño de la pantalla
            mixer.setScreenSize (0, 0, false);
            g.fillAll (juce::Colours::black);
            const auto im = mixer.latest();
            if (! im.isValid()) return;
            g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
            g.drawImage (im, getLocalBounds().toFloat(), fill ? juce::RectanglePlacement (juce::RectanglePlacement::centred | juce::RectanglePlacement::fillDestination)
                                                                : juce::RectanglePlacement (juce::RectanglePlacement::centred));
            return;
        }
        if (! light)
        {
            // ventana de salida: el compositor ya la dejó escalada a este tamaño (en píxeles físicos)
            const float sc = (float) juce::Component::getApproximateScaleFactorForComponent (this);
            const int pw = juce::roundToInt (getWidth() * sc), ph = juce::roundToInt (getHeight() * sc);
            mixer.setScreenSize (isShowing() ? pw : 0, isShowing() ? ph : 0, fill);
            const auto sim = mixer.latestScaled();
            if (sim.getWidth() == pw && sim.getHeight() == ph)
            {
                if (sc == 1.0f) g.drawImageAt (sim, 0, 0);
                else g.drawImage (sim, getLocalBounds().toFloat());
                return;
            }
        }
        g.fillAll (juce::Colours::black);
        const auto im = mixer.latest();
        if (! im.isValid()) return;
        g.setImageResamplingQuality (light ? juce::Graphics::lowResamplingQuality : juce::Graphics::mediumResamplingQuality);
        // «llenar»: sin franjas negras en pantallas que no son 16:9 (recorta un poco los bordes)
        g.drawImage (im, getLocalBounds().toFloat(), (fill && ! light) ? juce::RectanglePlacement (juce::RectanglePlacement::centred | juce::RectanglePlacement::fillDestination)
                                                                       : juce::RectanglePlacement (juce::RectanglePlacement::centred));
    }
    static inline bool fill = false;
    std::function<void()> onDoubleClick;
    std::function<void (const juce::MouseEvent&)> onRightClick;
    std::function<void (const juce::MouseEvent&, bool start)> onDrag;
    std::function<void()> onResized;
    void resized() override { if (onResized) onResized(); }
    void mouseDoubleClick (const juce::MouseEvent&) override { if (onDoubleClick) onDoubleClick(); }
    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu()) { if (onRightClick) onRightClick (e); return; }
        if (onDrag) onDrag (e, true);
    }
    void mouseDrag (const juce::MouseEvent& e) override { if (! e.mods.isPopupMenu() && onDrag) onDrag (e, false); }
private:
    void newOpenGLContextCreated() override {}
    void renderOpenGL() override { glFrames.fetch_add (1); }
    void openGLContextClosing() override {}

    void timerCallback() override
    {
        if (gl != nullptr && isShowing() && glFrames.load() == 0 && juce::Time::getMillisecondCounter() - glSince > 4000)
        {
            gpuBroken = true;
            setGpu (false);
            if (onGpuMessage) onGpuMessage (juce::String::fromUTF8 ("La tarjeta gráfica no dibuja la salida de vídeo: se usa el dibujo normal (CPU)"));
        }
        if (! isShowing()) glSince = juce::Time::getMillisecondCounter();
        if (! light && ! isShowing()) { mixer.setScreenSize (0, 0, false); return; }   // ventana cerrada: no se escala para nadie
        const auto f = mixer.frameCounter.load();
        if (f != lastFrame) { lastFrame = f; repaint(); }
    }
    video::Mixer& mixer;
    bool light;
    juce::uint32 lastFrame = 0;
    std::unique_ptr<juce::OpenGLContext> gl;
    std::atomic<int> glFrames { 0 };
    juce::uint32 glSince = 0;
};

/** Ventana de salida de vídeo para el proyector o una segunda pantalla. */
class VideoOutputWindow : public juce::DocumentWindow, private juce::Timer
{
public:
    explicit VideoOutputWindow (video::Mixer& m);
    void closeButtonPressed() override { setVisible (false); }
    void goFullScreenOn (int displayIndex);
    void toggleFull();
    std::function<void (bool)> onFillChanged;
    /** Dibujar por la tarjeta gráfica (OpenGL). */
    void setGpu (bool on) { if (screen != nullptr) screen->setGpu (on); }
    bool usingGpu() const { return screen != nullptr && screen->usingGpu(); }
    int gpuFrames() const { return screen != nullptr ? screen->gpuFrames() : 0; }
    void setGpuMessage (std::function<void (const juce::String&)> f) { if (screen != nullptr) screen->onGpuMessage = std::move (f); }
private:
    // sin barra del sistema: minimizar / maximizar / cerrar flotan dentro de la imagen y se esconden solos
    class Overlay;
    void timerCallback() override;
    VideoScreen* screen = nullptr;
    std::unique_ptr<Overlay> overlay;
    juce::ComponentDragger dragger;
    juce::Point<int> lastMouse;
    juce::uint32 lastMove = 0;
};

/** Panel de vídeo integrado en la ventana principal. */
class VideoPanel : public juce::Component
{
public:
    /** Para las pruebas: emite a una dirección (o archivo .flv) y para a los «seconds» segundos. */
    void streamForTest (const juce::String& url, double seconds);
    VideoPanel (AppContext& c, video::Mixer& m);
    ~VideoPanel() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    void refresh();
    bool recordVideo() const { return recVideo.getToggleState() || ctx.props.getUserSettings()->getBoolValue ("vRecord", false); }
    void openOutput (bool fullScreen);
    bool outputVisible() const { return window != nullptr && window->isVisible(); }
    void toggleLyrics() { lyricsOn.triggerClick(); }     // Ctrl+L
    /** Vuelve a leer marca, letra y opciones de vídeo de los ajustes (al cargar un perfil de evento). */
    void reloadFromSettings();
    void toggleKaraoke() { karaoke.triggerClick(); }     // Ctrl+J
    void setKaraokeOn (bool on);
    void setKaraokeBg (int mode);       // 0 vídeo o animación · 1 solo la letra sobre un color
    void chooseKaraokeColour();
    /** Ajuste fino en vivo de la letra que suena: +ms = sale antes. Se guarda en su .lrc (o en general si no hay archivo). */
    void nudgeLyrics (int deltaMs);
    void showBrandEditor() { openBrandEditor(); }
    void showStreamDialog() { openStreamDialog(); }
    bool streamingVideo() const { return streamer != nullptr && streamer->isLive(); }

private:
    AppContext& ctx;
    video::Mixer& mixer;
    VideoScreen preview;
    juce::ComboBox transition;
    juce::ToggleButton follow { "Sigue al crossfader" }, titles { T ("Títulos") }, recVideo { T ("Grabar vídeo con REC") };
    BoundSlider vfader;
    std::atomic<float> vfaderValue { 0.5f };
    std::array<juce::TextButton, 6> fx;
    juce::TextEditor text;
    juce::TextButton output { T ("Ventana de salida") }, fullscreen { "Pantalla completa" };
    juce::TextButton karaoke { "KARAOKE" }, lyricsOn { "LETRA" }, lyricsMenu { T ("▾") }, more { T ("Más ▾") };
    void applyLyricsVisibility();
    void addSourcesMenu (juce::PopupMenu& m);   // sampler de vídeo, cámara, diapositivas
public:
    void openVideoSampler();
private:
    void restoreSources();
    std::unique_ptr<juce::DocumentWindow> samplerWindow;
    void openBrandEditor();
    void openStreamDialog();

    std::unique_ptr<video::Streamer> streamer;
    juce::String lyricsInfo;
    juce::Rectangle<int> lyricsArea;
    std::unique_ptr<juce::FileChooser> chooser;
    std::unique_ptr<VideoOutputWindow> window;
public:
    VideoOutputWindow* outputWindow() const { return window.get(); }
private:
    juce::Rectangle<int> titleArea;
};
} // namespace torna
