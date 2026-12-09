#include "VideoView.h"
#include <iostream>
#include "BinaryData.h"
#include "engine/Components.h"
#include "library/Library.h"
#include "net/Http.h"
#include "Fullscreen.h"
#include "video/VideoSources.h"
#include <thread>

namespace torna
{
namespace { video::Mixer::Brand loadBrand (juce::PropertiesFile& s); }
class VideoOutputWindow::Overlay : public juce::Component
{
public:
    explicit Overlay (VideoOutputWindow& w) : win (w)
    {
        for (auto* b : { &minB, &maxB, &closeB })
        {
            b->setColour (juce::TextButton::buttonColourId, juce::Colours::black.withAlpha (0.55f));
            b->setColour (juce::TextButton::textColourOffId, juce::Colours::white);
            b->setWantsKeyboardFocus (false);
            addAndMakeVisible (*b);
        }
        minB.setButtonText (T ("—")); maxB.setButtonText (T ("▢")); closeB.setButtonText (T ("✕"));
        minB.setTooltip ("Minimizar"); maxB.setTooltip (T ("Pantalla completa / ventana (o doble clic)")); closeB.setTooltip (T ("Cerrar la salida de vídeo"));
        closeB.setColour (juce::TextButton::buttonColourId, juce::Colour (0xffd8344a).withAlpha (0.85f));
        minB.onClick = [this] { win.setMinimised (true); };
        maxB.onClick = [this] { win.toggleFull(); };
        closeB.onClick = [this] { win.setVisible (false); };
        setInterceptsMouseClicks (false, true);
    }
    void resized() override
    {
        auto r = getLocalBounds().removeFromTop (44).reduced (8);
        closeB.setBounds (r.removeFromRight (40)); r.removeFromRight (6);
        maxB.setBounds (r.removeFromRight (40)); r.removeFromRight (6);
        minB.setBounds (r.removeFromRight (40));
    }
private:
    VideoOutputWindow& win;
    juce::TextButton minB, maxB, closeB;
};

VideoOutputWindow::VideoOutputWindow (video::Mixer& m)
    : juce::DocumentWindow (T ("TornaDJ · Salida de vídeo"), juce::Colours::black, juce::DocumentWindow::allButtons)
{
    getProperties().set ("tornaFree", true);   // proyector: independiente de la ventana principal
    setUsingNativeTitleBar (false);
    setTitleBarHeight (0);
    setIcon (juce::ImageCache::getFromMemory (BinaryData::icon256_png, BinaryData::icon256_pngSize));
    screen = new VideoScreen (m, false);
    screen->onDoubleClick = [this] { toggleFull(); };
    screen->onRightClick = [this] (const juce::MouseEvent&)
    {
        juce::PopupMenu menu;
        const auto& displays = juce::Desktop::getInstance().getDisplays().displays;
        for (int i = 0; i < displays.size(); ++i)
            menu.addItem (T ("Pantalla completa en la pantalla ") + juce::String (i + 1) + "  (" + juce::String (displays[i].totalArea.getWidth())
                              + T ("×") + juce::String (displays[i].totalArea.getHeight()) + ")", [this, i] { goFullScreenOn (i); });
        menu.addItem (T ("Salir de pantalla completa"), isTrueFullScreen (*this), false, [this] { setTrueFullScreen (*this, false); });
        menu.addItem (T ("Llenar la pantalla (sin franjas negras; recorta un poco los bordes)"), true, VideoScreen::fill, [this]
        {
            VideoScreen::fill = ! VideoScreen::fill;
            if (onFillChanged) onFillChanged (VideoScreen::fill);
            screen->repaint();
        });
        menu.addSeparator();
        menu.addItem (T ("Cerrar la salida de vídeo"), [this] { setVisible (false); });
        menu.showMenuAsync ({});
    };
    // arrastrar la imagen mueve la ventana (no hay barra de título)
    screen->onDrag = [this] (const juce::MouseEvent& e, bool start)
    {
        if (isFullScreen() || isTrueFullScreen (*this)) return;
        if (start) dragger.startDraggingComponent (this, e.getEventRelativeTo (this));
        else dragger.dragComponent (this, e.getEventRelativeTo (this), nullptr);
    };
    setContentOwned (screen, false);
    overlay = std::make_unique<Overlay> (*this);
    screen->addChildComponent (*overlay);
    screen->onResized = [this] { overlay->setBounds (screen->getLocalBounds()); };
    setResizable (true, true);
    centreWithSize (960, 540);
    startTimer (250);
}

void VideoOutputWindow::timerCallback()
{
    // los botones aparecen al mover el ratón sobre la imagen y se esconden a los 2,5 s
    const auto mouse = juce::Desktop::getInstance().getMainMouseSource().getScreenPosition().toInt();
    const bool inside = isVisible() && getScreenBounds().contains (mouse);
    const auto now = juce::Time::getMillisecondCounter();
    if (inside && mouse != lastMouse) lastMove = now;
    lastMouse = mouse;
    const bool show = inside && now - lastMove < 2500;
    if (overlay->isVisible() != show) overlay->setVisible (show);
    if (screen != nullptr) screen->setMouseCursor (inside && ! show && isTrueFullScreen (*this) ? juce::MouseCursor::NoCursor : juce::MouseCursor::NormalCursor);
}

void VideoOutputWindow::toggleFull() { setTrueFullScreen (*this, ! isTrueFullScreen (*this)); }

void VideoOutputWindow::goFullScreenOn (int i)
{
    const auto& displays = juce::Desktop::getInstance().getDisplays().displays;
    if (i < 0 || i >= displays.size()) return;
    setTrueFullScreen (*this, false);
    setBounds (displays[i].totalArea.withSizeKeepingCentre (960, 540));
    setVisible (true);
    setBounds (displays[i].totalArea);
    setTrueFullScreen (*this, true);
}

// ------------------------------------------------------------------------------------------------
VideoPanel::VideoPanel (AppContext& c, video::Mixer& m) : ctx (c), mixer (m), preview (m, true)
{
    auto* s = ctx.props.getUserSettings();
    addAndMakeVisible (preview);
    preview.onDoubleClick = [this] { openOutput (true); };

    transition.addItemList ({ "Fundido", "Corte", "Barrido", "Deslizar", "Zoom" }, 1);
    transition.setSelectedId (s->getIntValue ("vTransition", 0) + 1, juce::dontSendNotification);
    mixer.transition.store (transition.getSelectedId() - 1);
    transition.onChange = [this, s] { mixer.transition.store (transition.getSelectedId() - 1); s->setValue ("vTransition", transition.getSelectedId() - 1); };
    transition.setTooltip (T ("Cómo pasa el vídeo de un plato al otro"));
    addAndMakeVisible (transition);

    follow.setToggleState (s->getBoolValue ("vFollow", true), juce::dontSendNotification);
    mixer.followAudio.store (follow.getToggleState());
    follow.onClick = [this, s] { mixer.followAudio.store (follow.getToggleState()); s->setValue ("vFollow", follow.getToggleState()); };
    follow.setTooltip (T ("El vídeo cambia de plato al mover el crossfader de audio. Desactívalo para usar el fader de vídeo propio."));
    addAndMakeVisible (follow);

    vfader.setSliderStyle (juce::Slider::LinearHorizontal);
    vfader.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    vfader.bind (&mixer.crossfader, 0.0, 1.0, 0.5);
    vfader.setTooltip (T ("Crossfader de vídeo (cuando no sigue al de audio)"));
    addAndMakeVisible (vfader);

    static const char* names[] = { "B/N", "NEGATIVO", "ESTROBO", "ESPEJO", "PIXEL", "CALEIDO" };
    static const int bits[] = { video::FxMono, video::FxInvert, video::FxStrobe, video::FxMirror, video::FxPixel, video::FxKaleido };
    static const char* tips[] = { "Blanco y negro", "Colores invertidos", "Destello blanco en cada golpe", "Imagen en espejo", "Efecto de píxeles grandes", "Caleidoscopio (cuatro espejos)" };
    for (int i = 0; i < 6; ++i)
    {
        auto& b = fx[(size_t) i];
        b.setButtonText (i == 4 ? T ("PÍXEL") : juce::String (names[i]));
        b.setTooltip (T (tips[i]));
        b.getProperties().set ("fontSize", 10.0f);
        b.getProperties().set ("bold", true);
        b.setWantsKeyboardFocus (false);
        setAccent (b, juce::Colour (0xff8e6cf0));
        const int bit = bits[i];
        b.onClick = [this, bit] { mixer.effects.store (mixer.effects.load() ^ bit); };
        addAndMakeVisible (b);
    }

    titles.setToggleState (s->getBoolValue ("vTitles", true), juce::dontSendNotification);
    mixer.showTitles.store (titles.getToggleState());
    titles.onClick = [this, s] { mixer.showTitles.store (titles.getToggleState()); s->setValue ("vTitles", titles.getToggleState()); };
    titles.setTooltip (T ("Muestra el título y el artista unos segundos cuando cambia la canción"));
    addAndMakeVisible (titles);

    // LETRA: la letra sincronizada en el vídeo, con o sin karaoke
    lyricsOn.setClickingTogglesState (true);
    setAccent (lyricsOn, juce::Colour (0xffffc857));
    lyricsOn.setToggleState (s->getBoolValue ("vLyrics", false), juce::dontSendNotification);
    lyricsOn.setTooltip (T ("Muestra la letra sincronizada en el vídeo sin quitar la voz (el karaoke la activa también)"));
    lyricsOn.onClick = [this, s]
    {
        s->setValue ("vLyrics", lyricsOn.getToggleState());
        applyLyricsVisibility();
        if (lyricsOn.getToggleState() && ctx.engine.getTrack (mixer.mainDeck()) != nullptr && mixer.getLyrics (mixer.mainDeck()) == nullptr)
            ctx.notify (T ("Esta canción no tiene letra todavía: pulsa ▾ › Buscar en Internet (o clic derecho en la biblioteca)"));
    };
    addAndMakeVisible (lyricsOn);
    karaoke.setClickingTogglesState (true);
    setAccent (karaoke, juce::Colour (0xffff5fa2));
    karaoke.setTooltip (T ("Modo karaoke: la letra sincronizada sale en el vídeo y se quita la voz (cuando los stems están listos)"));
    karaoke.onClick = [this] { setKaraokeOn (karaoke.getToggleState()); };
    addAndMakeVisible (karaoke);
    lyricsMenu.setTooltip (T ("Buscar o cargar la letra sincronizada (.lrc) de la canción que suena"));
    lyricsMenu.onClick = [this]
    {
        const int d = mixer.mainDeck();
        auto t = ctx.engine.getTrack (d);
        juce::PopupMenu m;
        m.addItem (T ("Buscar la letra en Internet (LRCLIB, libre)"), t != nullptr, false, [this, d, t]
        {
            ctx.notify (T ("Buscando la letra de «") + t->title + T ("»…"));
            juce::Component::SafePointer<VideoPanel> safe (this);
            auto* mx = &mixer;
            launchBackground ([safe, mx, d, t]
            {
                juce::String err;
                auto l = Lyrics::download (t->file, t->artist, t->title, t->durationSeconds(), err);
                juce::MessageManager::callAsync ([safe, mx, d, t, l, err]
                {
                    if (safe == nullptr) return;
                    if (l != nullptr) mx->setLyrics (d, l);
                    safe->ctx.marks.invalidate (t->file.getFullPathName());
                    if (safe->ctx.marksChanged) safe->ctx.marksChanged();
                    safe->ctx.notify (l != nullptr ? T ("Letra encontrada y guardada: ") + juce::String ((int) l->lines.size()) + T (" líneas")
                                                   : T ("Sin letra: ") + err);
                });
            });
        });
        m.addItem (T ("Crear la letra con IA (Whisper, sin Internet)"), t != nullptr && ctx.makeLyrics != nullptr, false, [this, t]
        {
            if (t != nullptr) ctx.makeLyrics (t->file);
        });
        m.addItem (T ("Cargar un archivo .lrc…"), t != nullptr, false, [this, d, t]
        {
            chooser = std::make_unique<juce::FileChooser> (T ("Letra sincronizada (.lrc)"), t->file.getParentDirectory(), "*.lrc");
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this, d, t] (const juce::FileChooser& fc)
            {
                const auto f = fc.getResult();
                if (! f.existsAsFile()) return;
                auto l = Lyrics::parse (f.loadFileAsString());
                if (l == nullptr) { ctx.notify (T ("Ese archivo no tiene marcas de tiempo [mm:ss]")); return; }
                Lyrics::folder().createDirectory();
                f.copyFileTo (Lyrics::cachedFileFor (t->file));
                mixer.setLyrics (d, l);
                ctx.notify (T ("Letra cargada: ") + juce::String ((int) l->lines.size()) + T (" líneas"));
            });
        });
        m.addItem (T ("Escribir o corregir la letra de esta canción…"), t != nullptr && ctx.editLyrics != nullptr, false, [this, t]
        {
            if (ctx.editLyrics) ctx.editLyrics (t->file);
        });
        m.addItem (T ("Quitar la letra de esta canción"), t != nullptr && mixer.getLyrics (d) != nullptr, false, [this, d, t]
        {
            Lyrics::cachedFileFor (t->file).deleteFile();
            mixer.setLyrics (d, nullptr);
            ctx.marks.invalidate (t->file.getFullPathName());
            if (ctx.marksChanged) ctx.marksChanged();
        });
        m.addItem (T ("Abrir la carpeta de letras"), [] { Lyrics::folder().createDirectory(); openExternal (Lyrics::folder().getFullPathName()); });
        m.addSeparator();
        {
            const bool fast = ctx.props.getUserSettings()->getBoolValue ("karaokeFast", false);
            m.addItem (T ("Karaoke: quitar la voz también sin IA (más rápido, pero se lleva parte de la melodía)"), true, fast, [this, fast]
            {
                ctx.props.getUserSettings()->setValue ("karaokeFast", ! fast);
                for (int d = 0; d < kNumDecks; ++d) ctx.engine.params (d).vocalsHqOnly.store (ctx.karaoke && fast);
            });
        }
        {
            // fondo de la letra: el vídeo o la animación de la canción, o solo la letra sobre un color
            juce::PopupMenu bg;
            const int mode = mixer.karaokeBg.load();
            bg.addItem (T ("El vídeo o la animación de la canción (de fábrica)"), true, mode == 0, [this] { setKaraokeBg (0); });
            bg.addItem (T ("Solo la letra, sobre un color"), true, mode == 1, [this] { setKaraokeBg (1); });
            bg.addSeparator();
            bg.addItem (T ("Elegir el color del fondo…"), [this] { chooseKaraokeColour(); });
            m.addSubMenu (T ("Fondo de la letra (karaoke)"), bg);
        }
        {
            // sincronía de la letra: para esta canción (se guarda en su .lrc) y en general
            juce::PopupMenu sync;
            const int d = mixer.mainDeck();
            auto l = mixer.getLyrics (d);
            const bool file = l != nullptr && juce::File (l->source).existsAsFile();
            const int cur = l != nullptr ? l->offsetMs : 0;
            auto shift = [this, d, l] (int deltaMs)
            {
                if (l == nullptr) return;
                const int v = l->offsetMs + deltaMs;
                if (Lyrics::saveOffset (l->source, v))
                    if (auto t = ctx.engine.getTrack (d)) mixer.setLyrics (d, Lyrics::findFor (t->file));
                ctx.notify (T ("Letra de esta canción: ") + juce::String (v / 1000.0, 1) + T (" s (guardado)"));
            };
            {
                // ajuste automático: con la voz separada (stems) la letra se engancha sola al canto
                const bool on = mixer.lyricsAuto.load();
                sync.addItem (T ("Ajuste automático con la voz (recomendado)"), true, on, [this, on]
                {
                    mixer.lyricsAuto.store (! on);
                    ctx.props.getUserSettings()->setValue ("lyricsAuto", ! on);
                    ctx.notify (! on ? T ("La letra se sincroniza sola con la voz") : T ("Sincronía automática apagada: la letra sale como viene en el archivo"));
                });
                juce::String info;
                if (l == nullptr) info = T ("Sin letra cargada");
                else if (cur != 0) info = T ("Esta canción la ajustaste a mano: se respeta tu ajuste");
                else if (! on) info = T ("Apagado");
                else if (l->voiceReliable) info = T ("Ajustada sola: ") + (std::abs (l->autoShift) >= 0.05 ? juce::String (l->autoShift, 1) + T (" s y ") : juce::String())
                                                 + juce::String (l->linesSnapped) + T (" líneas enganchadas al canto");
                else if (l->voiceAnalysed) info = T ("La voz separada no se distingue bien de la música: se usan los tiempos del archivo");
                else info = T ("Aún sin voz separada (stems): en cuanto esté, la letra se ajusta sola");
                sync.addItem (T ("   ") + info, false, false, nullptr);
            }
            sync.addSectionHeader (T ("Esta canción (") + juce::String (cur / 1000.0, 1) + " s)");
            sync.addItem (T ("La letra va tarde: que salga 0,2 s antes"), file, false, [shift] { shift (200); });
            sync.addItem (T ("La letra va adelantada: que salga 0,2 s después"), file, false, [shift] { shift (-200); });
            sync.addItem (T ("Como venía"), file && cur != 0, false, [shift, cur] { shift (-cur); });
            const float g = mixer.lyricsOffset.load();
            sync.addSectionHeader (T ("Todas las canciones (") + juce::String (g, 1) + " s)");
            auto general = [this] (float v)
            {
                mixer.lyricsOffset.store (v);
                ctx.props.getUserSettings()->setValue ("lyricsOffset", v);
                ctx.notify (T ("Ajuste general de las letras: ") + juce::String (v, 1) + " s");
            };
            sync.addItem (T ("Todas van tarde: 0,1 s antes"), [general, g] { general (g + 0.1f); });
            sync.addItem (T ("Todas van adelantadas: 0,1 s después"), [general, g] { general (g - 0.1f); });
            sync.addItem (T ("Sin ajuste general"), g != 0.0f, false, [general] { general (0.0f); });
            m.addSubMenu (T ("Sincronía de la letra"), sync);
        }
        m.addItem (T ("Cola de cantantes, tono y puntuación…"), [this] { if (ctx.openKaraoke) ctx.openKaraoke(); });
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&lyricsMenu));
    };
    addAndMakeVisible (lyricsMenu);
    applyLyricsVisibility();
    mixer.setBrand (loadBrand (*ctx.props.getUserSettings()));
    VideoScreen::fill = ctx.props.getUserSettings()->getBoolValue ("vFill", false);
    mixer.karaokeBg.store (ctx.props.getUserSettings()->getIntValue ("karaokeBg", 0));
    mixer.karaokeBgColour.store ((juce::uint32) ctx.props.getUserSettings()->getIntValue ("karaokeBgColour", (int) 0xff101830u));
    mixer.lyricsOffset.store ((float) ctx.props.getUserSettings()->getDoubleValue ("lyricsOffset", 0.0));
    mixer.lyricsAuto.store (ctx.props.getUserSettings()->getBoolValue ("lyricsAuto", true));
    more.setTooltip (T ("Títulos automáticos, texto en pantalla y grabar vídeo con REC"));
    more.onClick = [this]
    {
        juce::PopupMenu m;
        m.addItem (T ("Títulos automáticos al cambiar de canción"), true, titles.getToggleState(), [this] { titles.setToggleState (! titles.getToggleState(), juce::sendNotification); });
        m.addItem (T ("Grabar también vídeo (MP4) al pulsar REC"), true, recVideo.getToggleState(), [this] { recVideo.setToggleState (! recVideo.getToggleState(), juce::sendNotification); });
        m.addItem (T ("Modo para PC con poca potencia (15 imágenes por segundo, menos nitidez)"), true, video::lowPower().load(), [this]
        {
            const bool on = ! video::lowPower().load();
            video::lowPower().store (on);
            ctx.props.getUserSettings()->setValue ("vLowPower", on);
            ctx.notify (on ? T ("Vídeo en modo para PC con poca potencia: 15 imágenes por segundo y vídeos a 640×360")
                           : T ("Vídeo a calidad normal (30 imágenes por segundo)"));
        });
        const auto enc = video::knownEncoder();
        m.addItem (T ("Usar la tarjeta gráfica para el vídeo (") + (! video::useGpu().load() ? T ("desactivada") : (enc.isEmpty() ? T ("comprobando…") : T ("graba con ") + video::encoderDescription (enc))) + ")",
                   true, video::useGpu().load(), [this]
        {
            video::useGpu().store (! video::useGpu().load());
            ctx.props.getUserSettings()->setValue ("vGpu", video::useGpu().load());
            ctx.notify (video::useGpu().load() ? T ("Vídeo con la tarjeta gráfica cuando sea posible (decodificar y grabar)")
                                               : T ("Vídeo solo con el procesador"));
        });
        {
            const bool glOn = ctx.props.getUserSettings()->getBoolValue ("vGl", true);
            m.addItem (T ("Salida de vídeo dibujada por la tarjeta gráfica (OpenGL)")
                           + (VideoScreen::gpuBroken ? T (" — no funcionó en este equipo") : (window != nullptr && window->usingGpu() ? T (" — en uso") : juce::String())),
                       video::useGpu().load() && ! VideoScreen::gpuBroken, glOn, [this, glOn]
            {
                ctx.props.getUserSettings()->setValue ("vGl", ! glOn);
                if (window != nullptr) window->setGpu (! glOn && video::useGpu().load());
                ctx.notify (! glOn ? T ("La salida de vídeo la dibuja la tarjeta gráfica") : T ("La salida de vídeo la dibuja el procesador"));
            });
        }
        m.addItem (T ("Decodificar los vídeos con la tarjeta gráfica (VA-API, Intel/AMD; de prueba)"), video::useGpu().load(), video::hwDecodeEnabled().load(), [this]
        {
            const bool on = ! video::hwDecodeEnabled().load();
            video::hwDecodeEnabled().store (on);
            ctx.props.getUserSettings()->setValue ("vHwDec", on);
            juce::Component::SafePointer<VideoPanel> safe (this);
            launchBackground ([safe, on]
            {
                const bool ok = ! on || video::hwDecodeAvailable();
                juce::MessageManager::callAsync ([safe, on, ok]
                {
                    if (safe == nullptr) return;
                    safe->ctx.notify (! on ? T ("Los vídeos se decodifican con el procesador")
                                     : ok ? T ("Los vídeos se decodifican con la tarjeta gráfica (se nota en los próximos que cargues). Si ves franjas o colores raros, apágalo.")
                                          : T ("Esta tarjeta gráfica no ofrece VA-API: los vídeos siguen con el procesador (instala intel-media-driver o mesa-va-drivers)"));
                });
            });
        });
        m.addItem (T ("Mi marca: logo y nombre en el vídeo…"), [this] { openBrandEditor(); });
        m.addItem ((streamer != nullptr && streamer->isLive() ? T ("● Emitiendo vídeo en directo… (ver / detener)") : T ("Emitir el vídeo en directo (YouTube, Twitch, Facebook)…")), [this] { openStreamDialog(); });
        addSourcesMenu (m);
        m.addSeparator();
        m.addItem (T ("Texto en pantalla…"), [this]
        {
            auto* w = new juce::AlertWindow (T ("Texto en pantalla"), T ("Aparece arriba a la derecha del vídeo (déjalo vacío para quitarlo):"), juce::MessageBoxIconType::NoIcon, this);
            w->addTextEditor ("t", text.getText());
            w->addButton ("Aceptar", 1, juce::KeyPress (juce::KeyPress::returnKey));
            w->addButton ("Cancelar", 0, juce::KeyPress (juce::KeyPress::escapeKey));
            juce::Component::SafePointer<VideoPanel> safe (this);
            w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w] (int r) { if (r == 1 && safe != nullptr) safe->text.setText (w->getTextEditorContents ("t"), true); }), true);
        });
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&more));
    };
    addAndMakeVisible (more);

    restoreSources();
    recVideo.setToggleState (s->getBoolValue ("vRecord", false), juce::dontSendNotification);
    recVideo.onClick = [this, s] { s->setValue ("vRecord", recVideo.getToggleState()); };
    recVideo.setTooltip (T ("Al pulsar REC se guarda también un MP4 con la mezcla de vídeo y el audio"));
    addAndMakeVisible (recVideo);

    text.setTextToShowWhenEmpty (T ("Texto en pantalla (tu nombre, el evento…)"), colours::dim);
    text.setText (s->getValue ("vText"), juce::dontSendNotification);
    mixer.setText (text.getText());
    text.onTextChange = [this, s] { mixer.setText (text.getText()); s->setValue ("vText", text.getText()); };
    text.setFont (uiFont (13.0f));
    text.setIndents (6, 4);
    addAndMakeVisible (text);

    for (auto* b : { &output, &fullscreen }) { b->setWantsKeyboardFocus (false); addAndMakeVisible (*b); }
    output.setTooltip (T ("Abre la ventana de vídeo para el proyector o la segunda pantalla"));
    fullscreen.setTooltip (T ("Pone la salida de vídeo a pantalla completa en la última pantalla conectada"));
    output.onClick = [this] { openOutput (false); };
    fullscreen.onClick = [this] { openOutput (true); };
}

VideoPanel::~VideoPanel() { mixer.setStreamSink ({}); if (streamer != nullptr) streamer->stop(); streamer.reset(); window.reset(); }

void VideoPanel::openOutput (bool full)
{
    if (window == nullptr)
    {
        window = std::make_unique<VideoOutputWindow> (mixer);
        window->onFillChanged = [this] (bool f) { ctx.props.getUserSettings()->setValue ("vFill", f); };
        window->setGpuMessage ([this] (const juce::String& m) { ctx.notify (m); });
    }
    window->setVisible (true);
    // salida por la tarjeta gráfica (OpenGL) si está activada; TORNADJ_GL=0/1 para las pruebas
    {
        const auto env = juce::SystemStats::getEnvironmentVariable ("TORNADJ_GL", {});
        window->setGpu (env.isNotEmpty() ? env == "1" : (video::useGpu().load() && ctx.props.getUserSettings()->getBoolValue ("vGl", true)));
    }
    window->toFront (true);
    if (full) window->goFullScreenOn (juce::Desktop::getInstance().getDisplays().displays.size() - 1);
}

void VideoPanel::paint (juce::Graphics& g)
{
    auto b = getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (colours::panel);
    g.fillRoundedRectangle (b, 8.0f);
    g.setColour (colours::line);
    g.drawRoundedRectangle (b, 8.0f, 1.0f);
    g.setColour (colours::dim);
    g.setFont (uiFont (10.0f, true));
    g.drawText (T ("VÍDEO"), titleArea, juce::Justification::centredLeft);
    g.drawText (T ("doble clic: pantalla completa"), titleArea, juce::Justification::centredRight);
    g.setFont (uiFont (11.5f));
    g.drawText (lyricsInfo, lyricsArea, juce::Justification::centredLeft, true);
}

// ------------------------------------------------------------------------------------------------
// Mi marca: logo y nombre del bar, discoteca o DJ en una esquina del vídeo
namespace
{
const juce::Colour kBrandColours[] = { juce::Colour (0xffd4af37), juce::Colour (0xffc0c6cf), juce::Colours::white, juce::Colour (0xffe14b52),
                                       juce::Colour (0xff29b0d4), juce::Colour (0xffb06bff), juce::Colour (0xff2fd27a) };
const char* kBrandColourNames[] = { "Dorado", "Plateado", "Blanco", "Rojo", "Azul", "Violeta", "Verde" };

// Abre el logo: PNG, JPG, WEBP… o SVG (dibujo vectorial, se pasa a 1024 px: nítido a cualquier tamaño)
juce::Image loadLogoImage (const juce::File& lf)
{
    if (! lf.existsAsFile()) return {};
    juce::Image im;
    if (lf.hasFileExtension ("svg"))
    {
        if (auto d = juce::Drawable::createFromSVGFile (lf))
        {
            auto bounds = d->getDrawableBounds();
            if (! bounds.isEmpty())
            {
                const float f = 1024.0f / juce::jmax (bounds.getWidth(), bounds.getHeight());
                im = juce::Image (juce::Image::ARGB, juce::jmax (1, juce::roundToInt (bounds.getWidth() * f)), juce::jmax (1, juce::roundToInt (bounds.getHeight() * f)), true);
                juce::Graphics g (im);
                d->drawWithin (g, im.getBounds().toFloat(), juce::RectanglePlacement::centred, 1.0f);
            }
        }
    }
    else im = juce::ImageFileFormat::loadFrom (lf);
    // se guarda grande (hasta 1024 px): se reduce con filtro de área al tamaño exacto al dibujarlo
    if (im.isValid() && juce::jmax (im.getWidth(), im.getHeight()) > 1024)
    {
        const float f = 1024.0f / juce::jmax (im.getWidth(), im.getHeight());
        im = video::Mixer::downscale (im, juce::roundToInt (im.getWidth() * f), juce::roundToInt (im.getHeight() * f));
    }
    return im;
}

// ¿Va bien en un círculo? Cuadrado y sin transparencias en las esquinas
bool logoIsRound (const juce::Image& im)
{
    if (! im.isValid()) return true;
    const float aspect = (float) im.getWidth() / (float) im.getHeight();
    if (aspect < 0.9f || aspect > 1.1f) return false;
    if (! im.hasAlphaChannel()) return true;
    const int w = im.getWidth() - 1, h = im.getHeight() - 1;
    for (auto p : { juce::Point<int> (1, 1), juce::Point<int> (w - 1, 1), juce::Point<int> (1, h - 1), juce::Point<int> (w - 1, h - 1),
                    juce::Point<int> (w / 2, 1), juce::Point<int> (1, h / 2) })
        if (im.getPixelAt (p.x, p.y).getAlpha() < 200) return false;
    return true;
}

video::Mixer::Brand loadBrandFields (juce::PropertiesFile& s);
video::Mixer::Brand loadBrand (juce::PropertiesFile& s)
{
    auto b = loadBrandFields (s);
    b.logo = loadLogoImage (juce::File (s.getValue ("brandLogo")));
    const int shape = s.getIntValue ("brandLogoShape", 0);   // 0 automático, 1 círculo, 2 entero
    b.logoRound = shape == 1 || (shape == 0 && logoIsRound (b.logo));
    return b;
}

video::Mixer::Brand loadBrandFields (juce::PropertiesFile& s)
{
    video::Mixer::Brand b;
    b.name = s.getValue ("brandName"); b.tagline = s.getValue ("brandTag");
    b.corner = s.getIntValue ("brandCorner", 0);
    b.scale = (float) s.getDoubleValue ("brandScale", 1.0);
    b.onScreen = s.getBoolValue ("brandScreen", false);
    b.onStream = s.getBoolValue ("brandStream", false);
    b.accent = kBrandColours[juce::jlimit (0, 6, s.getIntValue ("brandAccent", 0))];
    return b;
}

class BrandEditor : public juce::Component, private juce::Timer
{
public:
    BrandEditor (AppContext& c, video::Mixer& m) : ctx (c), mixer (m)
    {
        auto* s = ctx.props.getUserSettings();
        name.setText (s->getValue ("brandName"), false); name.setTextToShowWhenEmpty (T ("Nombre: «Bar La Esquina», «DJ Andrés»…"), colours::dim);
        tag.setText (s->getValue ("brandTag"), false); tag.setTextToShowWhenEmpty (T ("Lema o red social (opcional): «Bogotá · @laesquina»"), colours::dim);
        for (auto* e : { &name, &tag }) e->onTextChange = [this] { save(); };
        logoBtn.setButtonText (s->getValue ("brandLogo").isEmpty() ? T ("Elegir el logo (PNG, JPG o SVG)…") : T ("Logo: ") + juce::File (s->getValue ("brandLogo")).getFileName());
        logoBtn.onClick = [this]
        {
            chooser = std::make_unique<juce::FileChooser> (T ("Logo"), juce::File::getSpecialLocation (juce::File::userPicturesDirectory), "*.png;*.jpg;*.jpeg;*.webp;*.svg");
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& fc)
            {
                if (! fc.getResult().existsAsFile()) return;
                useLogoFile (fc.getResult(), fc.getResult().getFileName());
            });
        };
        urlBtn.setButtonText (T ("Desde un enlace…"));
        urlBtn.setTooltip (T ("Pega la dirección de la imagen: Google Drive (compartida con «cualquiera con el enlace»), Blogger, tu web…"));
        urlBtn.onClick = [this] { askLogoUrl(); };
        shape.addItemList ({ T ("Forma: automática"), T ("Forma: círculo"), T ("Forma: logo entero") }, 1);
        shape.setSelectedItemIndex (s->getIntValue ("brandLogoShape", 0), juce::dontSendNotification);
        shape.onChange = [this] { ctx.props.getUserSettings()->setValue ("brandLogoShape", shape.getSelectedItemIndex()); reloadLogo = true; save(); };
        fitInfo.setColour (juce::Label::textColourId, colours::dim);
        fitInfo.setFont (uiFont (12.0f));
        addAndMakeVisible (fitInfo);
        addAndMakeVisible (urlBtn); addAndMakeVisible (shape);
        noLogo.setButtonText (T ("Sin logo"));
        noLogo.onClick = [this] { ctx.props.getUserSettings()->setValue ("brandLogo", juce::String()); logoBtn.setButtonText (T ("Elegir el logo (PNG, JPG o SVG)…")); reloadLogo = true; save(); };
        corner.addItemList ({ T ("Arriba a la izquierda"), T ("Arriba a la derecha"), T ("Abajo a la izquierda"), T ("Abajo a la derecha") }, 1);
        corner.setSelectedItemIndex (s->getIntValue ("brandCorner", 0), juce::dontSendNotification);
        for (int i = 0; i < 7; ++i) colour.addItem (T (kBrandColourNames[i]), i + 1);
        colour.setSelectedItemIndex (s->getIntValue ("brandAccent", 0), juce::dontSendNotification);
        for (auto* cb : { &corner, &colour }) cb->onChange = [this] { save(); };
        size.setRange (0.6, 1.6, 0.05); size.setValue (s->getDoubleValue ("brandScale", 1.0), juce::dontSendNotification);
        size.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        size.onValueChange = [this] { save(); };
        onScreen.setButtonText (T ("Mostrar en la pantalla y el proyector"));
        onStream.setButtonText (T ("Mostrar en las grabaciones de vídeo y la emisión en vídeo"));
        onScreen.setToggleState (s->getBoolValue ("brandScreen", false), juce::dontSendNotification);
        onStream.setToggleState (s->getBoolValue ("brandStream", false), juce::dontSendNotification);
        for (auto* t : { &onScreen, &onStream }) t->onClick = [this] { save(); };
        for (auto* x : std::initializer_list<juce::Component*> { &name, &tag, &logoBtn, &noLogo, &corner, &colour, &size, &onScreen, &onStream }) addAndMakeVisible (x);
        startTimerHz (10);
        setSize (680, 640);
        save();
    }
    void save()
    {
        auto* s = ctx.props.getUserSettings();
        s->setValue ("brandName", name.getText().trim()); s->setValue ("brandTag", tag.getText().trim());
        s->setValue ("brandCorner", corner.getSelectedItemIndex()); s->setValue ("brandAccent", colour.getSelectedItemIndex());
        s->setValue ("brandScale", size.getValue());
        s->setValue ("brandScreen", onScreen.getToggleState()); s->setValue ("brandStream", onStream.getToggleState());
        // el logo solo se vuelve a leer del disco si cambió (escribir el nombre no lo recarga)
        auto nb = loadBrandFields (*s);
        if (reloadLogo || ! current.logo.isValid() != s->getValue ("brandLogo").isEmpty())
        {
            current = loadBrand (*s);
            reloadLogo = false;
        }
        nb.logo = current.logo; nb.logoRound = current.logoRound; nb.logoCache = current.logoCache;
        current = nb;
        mixer.setBrand (current);
        const int fit = video::Mixer::brandFit (current);
        fitInfo.setText (fit == 0 ? juce::String() : fit == 1 ? T ("El lema es largo: se verá en dos líneas.")
                                                         : T ("El lema es demasiado largo: se recortará. Acórtalo o baja el tamaño."), juce::dontSendNotification);
        fitInfo.setColour (juce::Label::textColourId, fit == 2 ? colours::cue : colours::dim);
        repaint();
    }
    void useLogoFile (const juce::File& src, const juce::String& shownName)
    {
        // copia propia: si el original se mueve, la marca sigue
        if (! loadLogoImage (src).isValid())
        {
            ctx.notify (T ("Ese archivo no es una imagen que TornaDJ sepa abrir (usa PNG, JPG, WEBP o SVG)"));
            return;
        }
        auto dir = Library::dataDirectory().getChildFile ("marca");
        dir.createDirectory();
        for (auto& old : dir.findChildFiles (juce::File::findFiles, false, "logo.*")) if (old != src) old.deleteFile();
        auto dst = dir.getChildFile ("logo" + src.getFileExtension().toLowerCase());
        if (src != dst) src.copyFileTo (dst);
        ctx.props.getUserSettings()->setValue ("brandLogo", dst.getFullPathName());
        logoBtn.setButtonText (T ("Logo: ") + shownName);
        reloadLogo = true;
        save();
    }
    /** Enlaces de Google Drive y Blogger a su imagen directa (y a tamaño original). */
    static juce::String directImageUrl (juce::String u)
    {
        u = u.trim();
        // https://drive.google.com/file/d/ID/view?usp=sharing  ·  https://drive.google.com/open?id=ID
        if (u.contains ("drive.google.com"))
        {
            juce::String id;
            if (u.contains ("/d/")) id = u.fromFirstOccurrenceOf ("/d/", false, false).upToFirstOccurrenceOf ("/", false, false).upToFirstOccurrenceOf ("?", false, false);
            else if (u.contains ("id=")) id = u.fromFirstOccurrenceOf ("id=", false, false).upToFirstOccurrenceOf ("&", false, false);
            if (id.isNotEmpty()) return "https://drive.google.com/uc?export=download&id=" + id;
        }
        // Blogger / Google Fotos: …/s320/foto.png o …=w400-h300 → tamaño original
        if (u.contains ("blogger.googleusercontent.com") || u.contains ("bp.blogspot.com") || u.contains ("googleusercontent.com"))
        {
            juce::StringArray parts; parts.addTokens (u, "/", {});
            for (auto& p : parts)
                if (p.length() >= 2 && p.length() <= 12 && (p.startsWith ("s") || p.startsWith ("w")) && p.substring (1).upToFirstOccurrenceOf ("-", false, false).containsOnly ("0123456789"))
                    p = "s0";
            u = parts.joinIntoString ("/");
            if (u.contains ("=w") || u.contains ("=s")) u = u.upToLastOccurrenceOf ("=", false, false) + "=s0";
        }
        return u;
    }
    void askLogoUrl()
    {
        auto* aw = new juce::AlertWindow (T ("Logo desde un enlace"),
                                          T ("Pega la dirección de la imagen. Sirven enlaces de Google Drive (la imagen compartida con «Cualquier persona con el enlace»), "
                                             "de Blogger y de cualquier web. Se descarga una vez y se guarda en tu equipo."), juce::MessageBoxIconType::NoIcon);
        aw->addTextEditor ("url", {}, T ("Dirección"));
        aw->addButton (T ("Descargar"), 1, juce::KeyPress (juce::KeyPress::returnKey));
        aw->addButton (T ("Cancelar"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
        juce::Component::SafePointer<BrandEditor> safe (this);
        aw->enterModalState (true, juce::ModalCallbackFunction::create ([safe, aw] (int r)
        {
            const auto url = directImageUrl (aw->getTextEditorContents ("url"));
            if (r != 1 || safe == nullptr || ! url.startsWithIgnoreCase ("http")) return;
            safe->ctx.notify (T ("Descargando el logo…"));
            const auto tmp = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tornadj-logo-descarga");
            std::thread ([safe, url, tmp]
            {
                const auto res = net::download (url, tmp, 60);
                juce::MessageManager::callAsync ([safe, res, tmp, url]
                {
                    if (safe == nullptr) return;
                    if (! res.ok()) { safe->ctx.notify (T ("No se pudo descargar el logo: ") + (res.error.isNotEmpty() ? res.error : juce::String (res.status))); return; }
                    // la extensión según lo que llegó de verdad (Drive no la dice)
                    juce::MemoryBlock head; tmp.loadFileAsData (head);
                    const auto* b = static_cast<const unsigned char*> (head.getData());
                    const auto n = head.getSize();
                    juce::String ext = ".png";
                    if (n > 3 && b[0] == 0xFF && b[1] == 0xD8) ext = ".jpg";
                    else if (n > 12 && memcmp (b + 8, "WEBP", 4) == 0) ext = ".webp";
                    else if (head.toString().substring (0, 400).containsIgnoreCase ("<svg")) ext = ".svg";
                    else if (head.toString().substring (0, 400).containsIgnoreCase ("<html"))
                    {
                        safe->ctx.notify (T ("El enlace lleva a una página, no a una imagen. En Drive, compártela con «Cualquier persona con el enlace»."));
                        tmp.deleteFile();
                        return;
                    }
                    const auto named = tmp.withFileExtension (ext);
                    tmp.moveFileTo (named);
                    safe->useLogoFile (named, url.fromLastOccurrenceOf ("/", false, false).upToFirstOccurrenceOf ("?", false, false).substring (0, 40));
                    named.deleteFile();
                });
            }).detach();
        }), true);
    }
    void timerCallback() override { repaint (previewArea); }
    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        g.setColour (colours::dim); g.setFont (uiFont (12.0f));
        for (auto& [lab, y] : labels) g.drawText (lab, 16, y, 150, 26, juce::Justification::centredLeft);
        // vista previa sobre el vídeo de verdad
        const auto im = mixer.latest();
        g.setColour (juce::Colours::black); g.fillRect (previewArea);
        if (im.isValid()) g.drawImage (im, previewArea.toFloat(), juce::RectanglePlacement::centred);
        auto b = current;
        if (b.any() && ! b.onScreen)
        {
            // la pantalla no la lleva: se dibuja aquí igualmente para ver cómo queda
            juce::Image tmp (juce::Image::ARGB, video::Mixer::W, video::Mixer::H, true);
            { juce::Graphics gt (tmp); video::Mixer::drawBrand (gt, b, video::Mixer::W, video::Mixer::H); }
            g.drawImage (tmp, previewArea.toFloat(), juce::RectanglePlacement::centred);
        }
    }
    void resized() override
    {
        labels.clear();
        auto r = getLocalBounds().reduced (16);
        auto row = [&] (const char* lab) { auto x = r.removeFromTop (26); labels.push_back ({ T (lab), x.getY() }); r.removeFromTop (6); return x.withTrimmedLeft (150); };
        name.setBounds (row ("Nombre"));
        tag.setBounds (row ("Lema"));
        fitInfo.setBounds (tag.getBounds().translated (0, 24).withHeight (18));
        r.removeFromTop (14);
        { auto x = row ("Logo"); noLogo.setBounds (x.removeFromRight (80)); x.removeFromRight (6); urlBtn.setBounds (x.removeFromRight (140)); x.removeFromRight (6); logoBtn.setBounds (x); }
        { auto x = row ("Forma del logo"); shape.setBounds (x.removeFromLeft (260)); }
        { auto x = row ("Esquina y color"); colour.setBounds (x.removeFromRight (140)); x.removeFromRight (6); corner.setBounds (x); }
        size.setBounds (row ("Tamaño"));
        onScreen.setBounds (r.removeFromTop (24)); onStream.setBounds (r.removeFromTop (24));
        r.removeFromTop (8);
        const int pw = juce::jmin (r.getWidth(), (int) (r.getHeight() * 16.0 / 9.0));
        previewArea = r.withSizeKeepingCentre (pw, pw * 9 / 16);
    }
private:
    AppContext& ctx;
    video::Mixer& mixer;
    juce::TextEditor name, tag;
    juce::TextButton logoBtn, noLogo, urlBtn;
    juce::ComboBox corner, colour, shape;
    juce::Label fitInfo;
    video::Mixer::Brand current;
    bool reloadLogo = true;
    juce::Slider size;
    juce::ToggleButton onScreen, onStream;
    std::unique_ptr<juce::FileChooser> chooser;
    std::vector<std::pair<juce::String, int>> labels;
    juce::Rectangle<int> previewArea;
};
} // namespace

namespace
{
class StreamEditor : public juce::Component, private juce::Timer
{
public:
    StreamEditor (AppContext& c, video::Mixer& m, std::unique_ptr<video::Streamer>& st) : ctx (c), mixer (m), streamer (st)
    {
        auto* s = ctx.props.getUserSettings();
        service.addItemList (video::StreamTarget::serviceNames(), 1);
        service.setSelectedItemIndex (s->getIntValue ("rtmpService", 0), juce::dontSendNotification);
        service.onChange = [this] { save(); resized(); };
        key.setText (s->getValue ("rtmpKey"), false); key.setPasswordCharacter ((juce::juce_wchar) 0x2022);
        key.setTextToShowWhenEmpty (T ("Clave de emisión (la da la plataforma: YouTube Studio › Emitir en directo)"), colours::dim);
        url.setText (s->getValue ("rtmpUrl"), false); url.setTextToShowWhenEmpty ("rtmp://servidor/app", colours::dim);
        for (auto* e : { &key, &url }) e->onTextChange = [this] { save(); };
        quality.addItemList ({ T ("Calidad 720p normal (3 Mbit/s: conexiones modestas)"), T ("Calidad 720p alta (4,5 Mbit/s, recomendado)"), T ("Calidad 720p máxima (6 Mbit/s)") }, 1);
        quality.setSelectedItemIndex (s->getIntValue ("rtmpQuality", 1), juce::dontSendNotification);
        quality.onChange = [this] { save(); };
        go.onClick = [this]
        {
            if (streamer != nullptr && streamer->isLive()) { streamer->stop(); mixer.setStreamSink ({}); ctx.notify (T ("Emisión de vídeo detenida")); return; }
            if (streamer == nullptr) streamer = std::make_unique<video::Streamer> (ctx.engine);
            video::StreamTarget t; t.service = service.getSelectedItemIndex(); t.key = key.getText(); t.customUrl = url.getText();
            const int kbps[] = { 3000, 4500, 6000 };
            juce::String err;
            if (t.key.trim().isEmpty() && t.service < 3) { ctx.notify (T ("Pega la clave de emisión de la plataforma")); return; }
            if (! streamer->start (t.url(), kbps[quality.getSelectedItemIndex()], err)) { ctx.notify (err); return; }
            auto* st = streamer.get();
            mixer.setStreamSink ([st] (const juce::Image& im) { st->pushFrame (im); });
            ctx.notify (T ("Emitiendo vídeo en directo: la plataforma tarda unos 10-20 s en mostrarlo"));
        };
        for (auto* x : std::initializer_list<juce::Component*> { &service, &key, &url, &quality, &go }) addAndMakeVisible (x);
        startTimerHz (2);
        setSize (600, 320);
    }
    void save()
    {
        auto* s = ctx.props.getUserSettings();
        s->setValue ("rtmpService", service.getSelectedItemIndex()); s->setValue ("rtmpKey", key.getText().trim());
        s->setValue ("rtmpUrl", url.getText().trim()); s->setValue ("rtmpQuality", quality.getSelectedItemIndex());
    }
    void timerCallback() override
    {
        const bool live = streamer != nullptr && streamer->isLive();
        go.setButtonText (live ? T ("Detener la emisión") : T ("Empezar a emitir"));
        setAccent (go, live ? colours::rec : colours::loop);
        repaint();
    }
    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        g.setColour (colours::text); g.setFont (uiFont (13.0f, true));
        g.drawFittedText (streamer != nullptr ? streamer->status() : juce::String(), statusArea, juce::Justification::centredLeft, 2);
        g.setColour (colours::dim); g.setFont (uiFont (12.0f));
        g.drawFittedText (T ("Se emite la imagen de la salida de vídeo (con tu marca si la activaste para la emisión) y el sonido del master. ")
                          + T ("Necesitas una subida de al menos 1,5 veces la calidad elegida. La clave es secreta: con ella cualquiera emitiría en tu canal."),
                          help, juce::Justification::topLeft, 4);
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced (16);
        service.setBounds (r.removeFromTop (28)); r.removeFromTop (8);
        url.setVisible (service.getSelectedItemIndex() == 3);
        if (url.isVisible()) { url.setBounds (r.removeFromTop (28)); r.removeFromTop (8); }
        key.setBounds (r.removeFromTop (28)); r.removeFromTop (8);
        quality.setBounds (r.removeFromTop (28)); r.removeFromTop (12);
        auto row = r.removeFromTop (34);
        go.setBounds (row.removeFromLeft (200)); row.removeFromLeft (12);
        statusArea = row;
        r.removeFromTop (10);
        help = r;
    }
private:
    AppContext& ctx;
    video::Mixer& mixer;
    std::unique_ptr<video::Streamer>& streamer;
    juce::ComboBox service, quality;
    juce::TextEditor key, url;
    juce::TextButton go;
    juce::Rectangle<int> statusArea, help;
};
} // namespace

void VideoPanel::streamForTest (const juce::String& url, double seconds)
{
    if (streamer == nullptr) streamer = std::make_unique<video::Streamer> (ctx.engine);
    juce::String err;
    if (! streamer->start (url, 3000, err)) { std::cout << "emision: " << err << std::endl; return; }
    auto* st = streamer.get();
    mixer.setStreamSink ([st] (const juce::Image& im) { st->pushFrame (im); });
    juce::Component::SafePointer<VideoPanel> safe (this);
    juce::Timer::callAfterDelay ((int) (seconds * 1000), [safe]
    {
        if (safe == nullptr) return;
        std::cout << "emision: " << safe->streamer->status() << std::endl;
        safe->mixer.setStreamSink ({}); safe->streamer->stop();
    });
}

void VideoPanel::openStreamDialog()
{
    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned (new StreamEditor (ctx, mixer, streamer));
    o.dialogTitle = T ("Emitir el vídeo en directo");
    o.dialogBackgroundColour = colours::panel;
    o.useNativeTitleBar = false; o.resizable = true;
    launchWithAllButtons (o);
}

void VideoPanel::openBrandEditor()
{
    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned (new BrandEditor (ctx, mixer));
    o.dialogTitle = T ("Mi marca en el vídeo");
    o.dialogBackgroundColour = colours::panel;
    o.useNativeTitleBar = false; o.resizable = true;
    launchWithAllButtons (o);
}

void VideoPanel::setKaraokeBg (int mode)
{
    mixer.karaokeBg.store (mode);
    ctx.props.getUserSettings()->setValue ("karaokeBg", mode);
    ctx.notify (mode == 1 ? T ("Karaoke: solo la letra sobre un color (el karaoke CD+G se ve igual que siempre)")
                          : T ("Karaoke: la letra sobre el vídeo o la animación de la canción"));
}

void VideoPanel::chooseKaraokeColour()
{
    struct Picker : juce::Component, juce::ChangeListener
    {
        Picker (VideoPanel& p) : panel (p)
        {
            sel.setCurrentColour (juce::Colour (p.mixer.karaokeBgColour.load()), juce::dontSendNotification);
            sel.addChangeListener (this);
            addAndMakeVisible (sel);
            for (auto [name, c] : { std::pair { "Azul noche", 0xff101830u }, std::pair { "Negro", 0xff000000u }, std::pair { "Morado", 0xff2a1040u },
                                    std::pair { "Verde oscuro", 0xff0c2a1cu }, std::pair { "Vino", 0xff3a0c18u } })
            {
                auto* b = quick.add (new juce::TextButton (T (name)));
                b->setColour (juce::TextButton::buttonColourId, juce::Colour (c));
                b->onClick = [this, c] { sel.setCurrentColour (juce::Colour (c)); };
                addAndMakeVisible (b);
            }
            setSize (360, 380);
        }
        void resized() override
        {
            auto r = getLocalBounds().reduced (8);
            auto row = r.removeFromBottom (28);
            const int w = row.getWidth() / juce::jmax (1, quick.size());
            for (auto* b : quick) b->setBounds (row.removeFromLeft (w).reduced (2, 0));
            sel.setBounds (r.withTrimmedBottom (6));
        }
        void changeListenerCallback (juce::ChangeBroadcaster*) override
        {
            const auto c = sel.getCurrentColour().withAlpha (1.0f);
            panel.mixer.karaokeBgColour.store (c.getARGB());
            panel.ctx.props.getUserSettings()->setValue ("karaokeBgColour", (int) c.getARGB());
            if (panel.mixer.karaokeBg.load() != 1) panel.setKaraokeBg (1);   // elegir un color es querer el fondo de color
        }
        VideoPanel& panel;
        juce::ColourSelector sel { juce::ColourSelector::showColourAtTop | juce::ColourSelector::showSliders | juce::ColourSelector::showColourspace };
        juce::OwnedArray<juce::TextButton> quick;
    };
    juce::CallOutBox::launchAsynchronously (std::make_unique<Picker> (*this), lyricsMenu.getScreenBounds(), nullptr);
}

void VideoPanel::reloadFromSettings()
{
    auto& s = *ctx.props.getUserSettings();
    mixer.karaokeBg.store (s.getIntValue ("karaokeBg", 0));
    mixer.karaokeBgColour.store ((juce::uint32) s.getIntValue ("karaokeBgColour", (int) 0xff101830u));
    mixer.setBrand (loadBrand (s));
    mixer.lyricsOffset.store ((float) s.getDoubleValue ("lyricsOffset", 0.0));
    mixer.lyricsAuto.store (s.getBoolValue ("lyricsAuto", true));
    lyricsOn.setToggleState (s.getBoolValue ("vLyrics", false), juce::dontSendNotification);
    VideoScreen::fill = s.getBoolValue ("vFill", false);
    video::useGpu().store (s.getBoolValue ("vGpu", true));
    video::hwDecodeEnabled().store (s.getBoolValue ("vHwDec", false));
    applyLyricsVisibility();
    repaint();
}

void VideoPanel::applyLyricsVisibility()
{
    mixer.showLyrics.store (ctx.karaoke || lyricsOn.getToggleState());
}

void VideoPanel::resized()
{
    auto r = getLocalBounds().reduced (8);
    titleArea = r.removeFromTop (14);
    r.removeFromTop (4);
    const int rowH = 26, gap = 5;
    if (getWidth() > 620 && getWidth() > getHeight() * 2)
    {
        // panel ancho y bajo (VISTA: VÍDEO): vista previa grande a la izquierda y controles en columna
        auto col = r.removeFromRight (juce::jlimit (300, 400, getWidth() / 3));
        r.removeFromRight (8);
        const int pw = juce::jmin (r.getWidth(), (int) (r.getHeight() * 16.0 / 9.0));
        preview.setBounds (r.withSizeKeepingCentre (pw, (int) (pw * 9.0 / 16.0)));
        titles.setVisible (false); text.setVisible (false); recVideo.setVisible (false); more.setVisible (true);
        const int h = juce::jmin (rowH, (col.getHeight() - 5 * gap) / 6);
        auto row = col.removeFromTop (h);
        transition.setBounds (row.removeFromLeft (110)); row.removeFromLeft (6); follow.setBounds (row);
        col.removeFromTop (gap);
        vfader.setBounds (col.removeFromTop (h));
        for (int line = 0; line < 2; ++line)
        {
            col.removeFromTop (gap);
            row = col.removeFromTop (h);
            const int bw = (row.getWidth() - 2 * 4) / 3;
            for (int i = 0; i < 3; ++i) { fx[(size_t) (line * 3 + i)].setBounds (row.removeFromLeft (bw)); row.removeFromLeft (4); }
        }
        col.removeFromTop (gap);
        row = col.removeFromTop (h);
        const int w3 = (row.getWidth() - 2 * 4) / 3;
        karaoke.setBounds (row.removeFromLeft (w3)); row.removeFromLeft (4);
        { auto lb = row.removeFromLeft (w3); lyricsMenu.setBounds (lb.removeFromRight (24)); lb.removeFromRight (2); lyricsOn.setBounds (lb); } row.removeFromLeft (4);
        more.setBounds (row);
        col.removeFromTop (gap);
        row = col.removeFromTop (h);
        output.setButtonText (T ("Ventana de salida")); fullscreen.setButtonText (T ("Pantalla completa"));
        output.setBounds (row.removeFromLeft (row.getWidth() / 2 - 2)); row.removeFromLeft (4); fullscreen.setBounds (row);
        lyricsArea = titleArea.withTrimmedLeft (50).withTrimmedRight (160);
        return;
    }
    // con poca altura (pantallas de 768 px) se agrupan las opciones raras en «Más ▾» y la vista previa crece
    const bool compact = getHeight() < 360;
    const int rows = compact ? 3 : 5;
    auto bottom = r.removeFromBottom (rows * rowH + rows * gap);
    const int pw = juce::jmin (r.getWidth(), (int) (r.getHeight() * 16.0 / 9.0));
    preview.setBounds (r.withSizeKeepingCentre (pw, (int) (pw * 9.0 / 16.0)));

    bottom.removeFromTop (gap);
    auto row = bottom.removeFromTop (rowH);
    transition.setBounds (row.removeFromLeft (110));
    row.removeFromLeft (6);
    follow.setBounds (row.removeFromLeft (150));
    row.removeFromLeft (4);
    vfader.setBounds (row);
    bottom.removeFromTop (gap);
    row = bottom.removeFromTop (rowH);
    const int bw = (row.getWidth() - 5 * 4) / 6;
    for (auto& b : fx) { b.setBounds (row.removeFromLeft (bw)); row.removeFromLeft (4); }
    titles.setVisible (! compact); text.setVisible (! compact); recVideo.setVisible (! compact); more.setVisible (compact);
    if (! compact)
    {
        output.setButtonText (T ("Ventana de salida"));
        fullscreen.setButtonText (T ("Pantalla completa"));
        bottom.removeFromTop (gap);
        row = bottom.removeFromTop (rowH);
        titles.setBounds (row.removeFromLeft (80));
        text.setBounds (row);
        bottom.removeFromTop (gap);
        row = bottom.removeFromTop (rowH);
        recVideo.setBounds (row.removeFromLeft (row.getWidth() - 2 * 112 - 8));
        output.setBounds (row.removeFromLeft (112));
        row.removeFromLeft (8);
        fullscreen.setBounds (row);
        bottom.removeFromTop (gap);
        row = bottom.removeFromTop (rowH);
        karaoke.setBounds (row.removeFromLeft (100));
        row.removeFromLeft (6);
        { auto lb = row.removeFromLeft (90); lyricsMenu.setBounds (lb.removeFromRight (24)); lb.removeFromRight (2); lyricsOn.setBounds (lb); }
        lyricsArea = row.withTrimmedLeft (8);
        return;
    }
    bottom.removeFromTop (gap);
    row = bottom.removeFromTop (rowH);
    const int w5 = (row.getWidth() - 4 * 4) / 5;
    karaoke.setBounds (row.removeFromLeft (w5)); row.removeFromLeft (4);
    { auto lb = row.removeFromLeft (w5); lyricsMenu.setBounds (lb.removeFromRight (24)); lb.removeFromRight (2); lyricsOn.setBounds (lb); } row.removeFromLeft (4);
    output.setBounds (row.removeFromLeft (w5)); row.removeFromLeft (4);
    fullscreen.setBounds (row.removeFromLeft (w5)); row.removeFromLeft (4);
    more.setBounds (row);
    output.setButtonText (T ("Salida"));
    fullscreen.setButtonText (T ("Completa"));
    lyricsArea = titleArea.withTrimmedLeft (50).withTrimmedRight (160);
}

void VideoPanel::nudgeLyrics (int deltaMs)
{
    const int d = mixer.mainDeck();
    auto l = mixer.getLyrics (d);
    if (l == nullptr) { ctx.notify (T ("No hay letra sonando para ajustar")); return; }
    if (juce::File (l->source).existsAsFile())
    {
        const int v = l->offsetMs + deltaMs;
        if (Lyrics::saveOffset (l->source, v))
            if (auto t = ctx.engine.getTrack (d)) mixer.setLyrics (d, Lyrics::findFor (t->file));
        ctx.notify (T ("Letra de esta canción: ") + (v > 0 ? T ("antes ") : v < 0 ? T ("después ") : juce::String())
                    + juce::String (std::abs (v)) + T (" ms (guardado; Alt+← / Alt+→)"));
        return;
    }
    const float g = mixer.lyricsOffset.load() + deltaMs / 1000.0f;
    mixer.lyricsOffset.store (g);
    ctx.props.getUserSettings()->setValue ("lyricsOffset", g);
    ctx.notify (T ("Letra (ajuste general): ") + juce::String ((int) std::lround (g * 1000)) + " ms");
}

/** Encender o apagar el karaoke: lo mismo desde el botón KARAOKE, la ventana de cantantes, el menú o Ctrl+J. */
void VideoPanel::setKaraokeOn (bool on)
{
    karaoke.setToggleState (on, juce::dontSendNotification);
    ctx.karaoke = on;
    applyLyricsVisibility();
    // la voz se quita solo donde ya hay stems de alta calidad (IA): la separación rápida se lleva la melodía
    const bool fast = ctx.props.getUserSettings()->getBoolValue ("karaokeFast", false);
    for (int d = 0; d < kNumDecks; ++d) ctx.engine.params (d).vocalsHqOnly.store (ctx.karaoke && ! fast);
    if (! ctx.karaoke) for (int d = 0; d < kNumDecks; ++d) ctx.engine.params (d).stem[0].store (1.0f);
    if (ctx.karaoke)
    {
        if (! components::demucsExecutable().existsAsFile() && ! fast)
            ctx.notify (T ("Para quitar la voz sin dañar la música instala «Stems de alta calidad (Demucs)» en Ajustes › Componentes. Mientras tanto, la letra sale y la voz suena (salvo en las canciones que ya tienen stems de IA guardados)."));
        if (ctx.wantHqStems) for (int d = 0; d < kNumDecks; ++d) ctx.wantHqStems (d);   // las que ya los tienen guardados, al momento
    }
    if (ctx.karaoke)
    {
        const int d = mixer.mainDeck();
        if (ctx.engine.getTrack (d) != nullptr && mixer.getLyrics (d) == nullptr)
            ctx.notify (T ("Esta canción no tiene letra sincronizada todavía: «Letra ▾» › Buscar en Internet"));
    }
}

void VideoPanel::refresh()
{
    const int bits[] = { video::FxMono, video::FxInvert, video::FxStrobe, video::FxMirror, video::FxPixel, video::FxKaleido };
    const int fxv = mixer.effects.load();
    for (int i = 0; i < 6; ++i) fx[(size_t) i].setToggleState ((fxv & bits[i]) != 0, juce::dontSendNotification);
    vfader.setEnabled (! follow.getToggleState());
    vfader.refresh();
    if (karaoke.getToggleState() != ctx.karaoke) karaoke.setToggleState (ctx.karaoke, juce::dontSendNotification);
    const int d = mixer.mainDeck();
    auto l = mixer.getLyrics (d);
    auto info = ctx.engine.getTrack (d) == nullptr ? juce::String()
                      : (l != nullptr ? T ("Letra: ") + juce::String ((int) l->lines.size()) + T (" líneas") : T ("Sin letra"));
    if (ctx.karaoke && ctx.engine.getTrack (d) != nullptr)
    {
        const auto* st = ctx.engine.getTrack (d)->stems.load();
        if (ctx.engine.params (d).vocalsHqOnly.load())
            info << (st == nullptr || st->method != "Demucs" ? T (" · voz: esperando la IA")
                     : st->readyFraction() < 0.999f ? T (" · voz IA ") + juce::String ((int) (st->readyFraction() * 100)) + " %" : T (" · voz quitada (IA)"));
    }
    if (info != lyricsInfo) { lyricsInfo = info; repaint (lyricsArea); }
}
} // namespace torna

// ================================================================================================
// Sampler de vídeo, cámaras y diapositivas
namespace torna
{
namespace
{
class VideoSamplerContent : public juce::Component, private juce::Timer
{
public:
    VideoSamplerContent (AppContext& c, video::Sources& s) : ctx (c), src (s)
    {
        for (int i = 0; i < video::Sources::kSlots; ++i)
        {
            auto& b = pads[(size_t) i];
            b.onClick = [this, i] { src.trigger (i); };
            b.setTooltip (T ("Clic: mostrar este clip encima del vídeo (otro clic lo quita)"));
            addAndMakeVisible (b);
            auto& m = menus[(size_t) i];
            m.setButtonText (T ("…"));
            m.setTooltip (T ("Cargar un vídeo o una imagen, grabar de la salida, ajustar o quitar"));
            m.onClick = [this, i] { slotMenu (i); };
            addAndMakeVisible (m);
        }
        stop.setButtonText (T ("Quitar lo que se muestra"));
        stop.onClick = [this] { src.stopAll(); };
        addAndMakeVisible (stop);
        src.onChanged = [this] { save(); refresh(); };
        refresh();
        startTimerHz (5);
        setSize (560, 330);
    }
    ~VideoSamplerContent() override { src.onChanged = nullptr; }
    void timerCallback() override { refresh(); }
    void refresh()
    {
        for (int i = 0; i < video::Sources::kSlots; ++i)
        {
            const auto info = src.sampleInfo (i);
            juce::String t = juce::String (i + 1) + ". ";
            if (info.file == juce::File() && info.name.isEmpty()) t += T ("(vacío)");
            else if (info.failed) t += info.name + T (" — ") + info.error;
            else if (! info.ready) t += info.name + T (" (preparando…)");
            else t += info.name + (info.loop ? T ("  ⟳") : juce::String()) + (info.place == 1 ? T ("  ▣") : juce::String()) + (info.beatSync ? T ("  ♩") : juce::String());
            if (src.isRecording()) t = t.startsWith (juce::String (i + 1) + ". ") ? t : t;
            auto& b = pads[(size_t) i];
            if (b.getButtonText() != t) b.setButtonText (t);
            b.setToggleState (src.playingSlot() == i, juce::dontSendNotification);
            b.setEnabled (info.ready);
        }
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced (12);
        stop.setBounds (r.removeFromBottom (30).removeFromLeft (220));
        r.removeFromBottom (8);
        const int h = r.getHeight() / 4;
        for (int i = 0; i < video::Sources::kSlots; ++i)
        {
            auto cell = juce::Rectangle<int> (r.getX() + (i % 2) * (r.getWidth() / 2), r.getY() + (i / 2) * h, r.getWidth() / 2, h).reduced (3);
            menus[(size_t) i].setBounds (cell.removeFromRight (30));
            pads[(size_t) i].setBounds (cell);
        }
    }
    void paint (juce::Graphics& g) override { g.fillAll (colours::panel); }
    void save() { ctx.props.getUserSettings()->setValue ("vSampler", juce::JSON::toString (src.samplerState(), true)); }
private:
    void slotMenu (int i)
    {
        const auto info = src.sampleInfo (i);
        juce::PopupMenu m;
        m.addItem (T ("Cargar un vídeo, GIF o imagen…"), [this, i] { choose (i); });
        juce::PopupMenu rec;
        for (int secs : { 4, 8, 15 })
            rec.addItem (juce::String (secs) + T (" segundos"), [this, i, secs]
            {
                src.recordInto (i, secs, T ("Grabación ") + juce::String (i + 1));
                ctx.notify (T ("Grabando ") + juce::String (secs) + T (" s de la salida de vídeo en el hueco ") + juce::String (i + 1) + T ("…"));
            });
        m.addSubMenu (T ("Grabar de la salida de vídeo"), rec);
        m.addItem (T ("Ajustes de este clip (inicio, duración, repetir, lugar, al ritmo)…"), info.file != juce::File(), false, [this, i] { edit (i); });
        m.addItem (T ("Quitar"), info.file != juce::File() || info.ready, false, [this, i] { src.clearSample (i); save(); refresh(); });
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&menus[(size_t) i]));
    }
    void choose (int i)
    {
        chooser = std::make_unique<juce::FileChooser> (T ("Vídeo, GIF o imagen para el sampler de vídeo"), juce::File(),
                                                       "*.mp4;*.mkv;*.webm;*.mov;*.avi;*.gif;*.jpg;*.jpeg;*.png;*.webp;*.bmp");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this, i] (const juce::FileChooser& fc)
        {
            const auto f = fc.getResult();
            if (! f.existsAsFile()) return;
            video::Sources::Sample s;
            s.file = f; s.name = f.getFileNameWithoutExtension();
            s.loop = f.hasFileExtension ("gif;jpg;jpeg;png;webp;bmp");
            src.loadSample (i, s);
            save(); refresh();
        });
    }
    void edit (int i)
    {
        auto info = src.sampleInfo (i);
        auto* w = new juce::AlertWindow (T ("Clip ") + juce::String (i + 1), T ("Ajustes del clip del sampler de vídeo"), juce::MessageBoxIconType::NoIcon, this);
        w->addTextEditor ("name", info.name, T ("Nombre:"));
        w->addTextEditor ("start", juce::String (info.start, 2), T ("Empieza en (segundos del archivo):"));
        w->addTextEditor ("len", juce::String (info.length, 2), T ("Dura (segundos; 0 = hasta 20 s):"));
        w->addComboBox ("loop", { T ("Una vez y se quita"), T ("Repetir hasta que lo vuelvas a pulsar") }, T ("Al dispararlo:"));
        w->getComboBoxComponent ("loop")->setSelectedItemIndex (info.loop ? 1 : 0);
        w->addComboBox ("place", { T ("Pantalla completa"), T ("Recuadro arriba a la derecha") }, T ("Dónde se ve:"));
        w->getComboBoxComponent ("place")->setSelectedItemIndex (info.place);
        w->addComboBox ("sync", { T ("A su velocidad"), T ("Al ritmo: que dure 1, 2, 4 u 8 compases de la canción") }, T ("Velocidad:"));
        w->getComboBoxComponent ("sync")->setSelectedItemIndex (info.beatSync ? 1 : 0);
        w->addButton ("Aceptar", 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton ("Cancelar", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        juce::Component::SafePointer<VideoSamplerContent> safe (this);
        w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w, i, info] (int r) mutable
        {
            if (r != 1 || safe == nullptr) return;
            const bool reprepare = std::abs (w->getTextEditorContents ("start").getDoubleValue() - info.start) > 1e-3
                                || std::abs (w->getTextEditorContents ("len").getDoubleValue() - info.length) > 1e-3;
            info.name = w->getTextEditorContents ("name").trim();
            info.start = juce::jmax (0.0, w->getTextEditorContents ("start").getDoubleValue());
            info.length = juce::jlimit (0.0, 20.0, w->getTextEditorContents ("len").getDoubleValue());
            info.loop = w->getComboBoxComponent ("loop")->getSelectedItemIndex() == 1;
            info.place = w->getComboBoxComponent ("place")->getSelectedItemIndex();
            info.beatSync = w->getComboBoxComponent ("sync")->getSelectedItemIndex() == 1;
            if (! reprepare) info.length = info.length;   // (la duración mostrada sale de los fotogramas)
            safe->src.loadSample (i, info);
            safe->save(); safe->refresh();
        }), true);
    }
    AppContext& ctx;
    video::Sources& src;
    std::array<juce::TextButton, video::Sources::kSlots> pads;
    std::array<juce::TextButton, video::Sources::kSlots> menus;
    juce::TextButton stop;
    std::unique_ptr<juce::FileChooser> chooser;
};

class VideoSamplerWindow : public juce::DocumentWindow
{
public:
    VideoSamplerWindow (AppContext& c, video::Sources& s) : juce::DocumentWindow (T ("Sampler de vídeo"), colours::panel, allButtons)
    {
        setUsingNativeTitleBar (true);
        setContentOwned (new VideoSamplerContent (c, s), true);
        setResizable (true, false);
        centreWithSize (getWidth(), getHeight()); setupToolWindow (*this);
    }
    void closeButtonPressed() override { setVisible (false); }
};
} // namespace

void VideoPanel::openVideoSampler()
{
    if (samplerWindow == nullptr) samplerWindow.reset (new VideoSamplerWindow (ctx, mixer.sources()));
    samplerWindow->setVisible (true);
    samplerWindow->toFront (true);
}

void VideoPanel::addSourcesMenu (juce::PopupMenu& m)
{
    auto& src = mixer.sources();
    m.addSeparator();
    m.addItem (T ("Sampler de vídeo (clips e imágenes que se disparan)…"), [this] { openVideoSampler(); });
    juce::PopupMenu cams;
    if (src.cameraOn())
        cams.addItem (T ("Apagar la cámara «") + src.cameraName() + T ("»"), [this] { mixer.sources().stopCamera(); ctx.notify (T ("Cámara apagada")); });
    cams.addItem (T ("Buscar cámaras…"), [this]
    {
        juce::Component::SafePointer<VideoPanel> safe (this);
        launchBackground ([safe]
        {
            auto list = video::Sources::listCameras();
            juce::MessageManager::callAsync ([safe, list]
            {
                if (safe == nullptr) return;
                if (list.empty()) { safe->ctx.notify (T ("No se encontró ninguna cámara (webcam, capturadora HDMI…). Conéctala y vuelve a buscar.")); return; }
                juce::PopupMenu pick;
                for (auto& c : list)
                {
                    juce::PopupMenu where;
                    for (int place : { 0, 1 })
                        where.addItem (place == 0 ? T ("Pantalla completa") : T ("Recuadro arriba a la derecha"), [safe, c, place]
                        {
                            if (safe == nullptr) return;
                            safe->ctx.notify (T ("Abriendo la cámara «") + c.name + T ("»…"));
                            launchBackground ([safe, c, place]
                            {
                                juce::String err;
                                bool ok = false;
                                if (safe != nullptr) ok = safe->mixer.sources().startCamera (c, place, err);
                                juce::MessageManager::callAsync ([safe, ok, err, c]
                                {
                                    if (safe != nullptr) safe->ctx.notify (ok ? T ("Cámara «") + c.name + T ("» en el vídeo") : T ("No se pudo abrir la cámara: ") + err);
                                });
                            });
                        });
                    pick.addSubMenu (c.name, where);
                }
                pick.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&safe->more));
            });
        });
    });
    m.addSubMenu (src.cameraOn() ? T ("Cámara (encendida)") : T ("Cámara (webcam, capturadora)"), cams);
    if (src.slidesOn())
        m.addItem (T ("Parar el pase de diapositivas (") + juce::String (src.slideCount()) + T (" fotos)"), [this] { mixer.sources().stopSlides(); });
    else
        m.addItem (T ("Pase de diapositivas (fotos de una carpeta)…"), [this]
        {
            chooser = std::make_unique<juce::FileChooser> (T ("Carpeta con las fotos"), juce::File::getSpecialLocation (juce::File::userPicturesDirectory));
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories, [this] (const juce::FileChooser& fc)
            {
                const auto dir = fc.getResult();
                if (! dir.isDirectory()) return;
                auto* w = new juce::AlertWindow (T ("Pase de diapositivas"), dir.getFullPathName(), juce::MessageBoxIconType::NoIcon, this);
                w->addTextEditor ("secs", ctx.props.getUserSettings()->getValue ("slidesSecs", "6"), T ("Segundos por foto:"));
                w->addComboBox ("order", { T ("En orden (por nombre)"), T ("Al azar") }, T ("Orden:"));
                w->addComboBox ("place", { T ("Pantalla completa"), T ("Recuadro arriba a la derecha") }, T ("Dónde se ve:"));
                w->addButton ("Empezar", 1, juce::KeyPress (juce::KeyPress::returnKey));
                w->addButton ("Cancelar", 0, juce::KeyPress (juce::KeyPress::escapeKey));
                juce::Component::SafePointer<VideoPanel> safe (this);
                w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w, dir] (int r)
                {
                    if (r != 1 || safe == nullptr) return;
                    const double secs = juce::jlimit (1.0, 600.0, w->getTextEditorContents ("secs").getDoubleValue());
                    safe->ctx.props.getUserSettings()->setValue ("slidesSecs", secs);
                    auto& s = safe->mixer.sources();
                    s.startSlides (dir, secs, w->getComboBoxComponent ("order")->getSelectedItemIndex() == 1, w->getComboBoxComponent ("place")->getSelectedItemIndex());
                    safe->ctx.notify (s.slidesOn() ? juce::String (s.slideCount()) + T (" fotos en pantalla, ") + juce::String (secs, 0) + T (" s cada una")
                                                   : T ("Esa carpeta no tiene fotos (JPG, PNG, WebP o BMP)"));
                }), true);
            });
        });
}

void VideoPanel::restoreSources()
{
    const auto v = juce::JSON::parse (ctx.props.getUserSettings()->getValue ("vSampler"));
    if (v.isArray()) mixer.sources().restoreSampler (v);
}
} // namespace torna
