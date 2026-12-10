#include "Fullscreen.h"
#include "SettingsWindow.h"
#include "Workspace.h"
#include "video/Video.h"
#include "midi/MidiMapper.h"
#include "BinaryData.h"
#include "engine/FFmpeg.h"
#include "engine/StemSeparator.h"
#include "engine/Components.h"
#include "engine/Broadcast.h"
#include "library/Library.h"

namespace torna
{
// ---- restaurar configuración (no toca biblioteca, historial, listas, grabaciones ni Demucs) ----
static juce::File backupFile (juce::ApplicationProperties& p)
{
    return p.getUserSettings()->getFile().getSiblingFile ("TornaDJ.settings.copia");
}

bool restoreDefaultSettings (juce::ApplicationProperties& props)
{
    auto* s = props.getUserSettings();
    s->saveIfNeeded();
    if (s->getFile().existsAsFile()) s->getFile().copyFileTo (backupFile (props));
    s->clear();
    return s->save();
}

bool undoRestoreSettings (juce::ApplicationProperties& props)
{
    const auto b = backupFile (props);
    if (! b.existsAsFile()) return false;
    props.closeFiles();
    return b.copyFileTo (props.getUserSettings()->getFile()) && props.getUserSettings()->reload();
}

void relaunchApplication()
{
    const auto exe = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
   #if JUCE_WINDOWS
    // «start» abre el programa aparte; el «timeout» de cmd deja que esta copia termine de cerrarse antes
    juce::ChildProcess p;
    p.start ("cmd.exe /c timeout /t 2 /nobreak >nul & start \"\" \"" + exe.getFullPathName() + "\"", 0);
   #else
    juce::ChildProcess p;
    p.start (juce::StringArray { "/bin/sh", "-c", "sleep 1.5; exec \"" + exe.getFullPathName() + "\" >/dev/null 2>&1 &" });
   #endif
    juce::JUCEApplication::getInstance()->systemRequestedQuit();
}

void applySavedSettings (AppContext& ctx)
{
    auto* s = ctx.props.getUserSettings();
    auto& g = ctx.engine.global();
    g.headphoneMode.store (s->getIntValue ("headphoneMode", 0));
    clock12h().store (s->getBoolValue ("clock12h", false));
    TrackData::compactInMemory().store (s->getBoolValue ("audio16", true));
    g.autoGain.store (s->getBoolValue ("autoGain", true));
    g.toneMatch.store (s->getBoolValue ("toneMatch", true));
    g.quantize.store (s->getBoolValue ("quantize", true));
    loadMasterEq (ctx);
    for (int d = 0; d < kNumDecks; ++d)
        ctx.engine.params (d).keylock.store (s->getBoolValue ("keylock" + juce::String (d), true));
    ctx.midi.fromString (s->getValue ("midiMap"));
    video::useGpu().store (s->getBoolValue ("vGpu", true));
    video::lowPower().store (s->getBoolValue ("vLowPower", false));
    stems::allowGpu().store (s->getBoolValue ("stemsGpu", true));
    launchBackground ([] { video::bestEncoder(); }, 15);   // prueba el codificador por GPU sin bloquear
}

namespace
{
class MixSettings : public juce::Component
{
public:
    explicit MixSettings (AppContext& c) : ctx (c)
    {
        auto* s = ctx.props.getUserSettings();
        headMode.addItemList ({ T ("Apagada"),
                                T ("Canales 3 y 4 de la tarjeta de sonido (tarjetas de DJ con 4 salidas)"),
                                T ("Dividida: izquierda = auriculares, derecha = master (un solo jack)") }, 1);
        headMode.setSelectedId (ctx.engine.global().headphoneMode.load() + 1, juce::dontSendNotification);
        headMode.onChange = [this, s]
        {
            ctx.engine.global().headphoneMode.store (headMode.getSelectedId() - 1);
            s->setValue ("headphoneMode", headMode.getSelectedId() - 1);
        };
        addAndMakeVisible (headMode);

        toneMatch.setButtonText (T ("Sonido parejo: ecualizar cada canción con la curva de su género (10 bandas, al sonar)"));
        toneMatch.setToggleState (ctx.engine.global().toneMatch.load(), juce::dontSendNotification);
        toneMatch.onClick = [this, s] { ctx.engine.global().toneMatch.store (toneMatch.getToggleState()); s->setValue ("toneMatch", toneMatch.getToggleState()); };
        addAndMakeVisible (toneMatch);
        autoGain.setButtonText (T ("Auto-gain: igualar el volumen de todas las canciones (EBU R128, −14 LUFS)"));
        autoGain.setToggleState (ctx.engine.global().autoGain.load(), juce::dontSendNotification);
        autoGain.onClick = [this, s] { ctx.engine.global().autoGain.store (autoGain.getToggleState()); s->setValue ("autoGain", autoGain.getToggleState()); };
        addAndMakeVisible (autoGain);

        quantize.setButtonText (T ("Cuantizar: hot cues y loops caen siempre en el golpe"));
        quantize.setToggleState (ctx.engine.global().quantize.load(), juce::dontSendNotification);
        quantize.onClick = [this, s] { ctx.engine.global().quantize.store (quantize.getToggleState()); s->setValue ("quantize", quantize.getToggleState()); };
        addAndMakeVisible (quantize);

        nativeBar.setButtonText (T ("Usar la barra de ventana del sistema (se aplica al reiniciar)"));
        nativeBar.setToggleState (s->getBoolValue ("nativeTitleBar", false), juce::dontSendNotification);
        nativeBar.onClick = [this, s] { s->setValue ("nativeTitleBar", nativeBar.getToggleState()); };
        addAndMakeVisible (nativeBar);
        clock12.setButtonText (T ("Reloj de 12 horas (2:05 p. m.) en lugar de 24 horas (14:05)"));
        clock12.setToggleState (s->getBoolValue ("clock12h", false), juce::dontSendNotification);
        clock12.onClick = [this, s] { s->setValue ("clock12h", clock12.getToggleState()); clock12h().store (clock12.getToggleState()); };
        addAndMakeVisible (clock12);
        deskNotify.setButtonText (T ("Avisar en el escritorio cuando termine algo largo (stems con IA, letras, análisis, descargas) y TornaDJ no esté delante"));
        deskNotify.setToggleState (s->getBoolValue ("desktopNotify", true), juce::dontSendNotification);
        deskNotify.onClick = [this, s] { s->setValue ("desktopNotify", deskNotify.getToggleState()); };
        addAndMakeVisible (deskNotify);
        audio16.setButtonText (T ("Canciones en memoria a 16 bits (la mitad de RAM; mismo sonido que un CD). Se aplica a las próximas que cargues"));
        audio16.setToggleState (s->getBoolValue ("audio16", true), juce::dontSendNotification);
        audio16.onClick = [this, s] { s->setValue ("audio16", audio16.getToggleState()); TrackData::compactInMemory().store (audio16.getToggleState()); };
        addAndMakeVisible (audio16);

        stemsMode.addItemList ({ T ("Desactivados"), T ("Separación propia (rápida, unos segundos por canción)"),
                                 T ("Propia al instante y Demucs (IA) por trozos, empezando por donde suena"),
                                 T ("Propia y después Demucs (IA) de la canción entera") }, 1);
        stemsMode.setSelectedId (s->getIntValue ("stemsMode", 2) + 1, juce::dontSendNotification);
        stemsMode.onChange = [this, s] { s->setValue ("stemsMode", stemsMode.getSelectedId() - 1); };
        addAndMakeVisible (stemsMode);
    }
    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        g.setColour (colours::text);
        g.setFont (uiFont (15.0f, true));
        g.drawText (T ("Salida de auriculares (preescucha)"), 20, 18, getWidth() - 40, 20, juce::Justification::centredLeft);
        g.setColour (colours::dim);
        g.setFont (uiFont (13.0f));
        g.drawFittedText (T ("Con una tarjeta de DJ de 4 salidas, activa los canales 3-4 en la pestaña Audio y elige la segunda opción. "
                             "Con la salida normal del ordenador, la opción «Dividida» te deja preescuchar con un cable divisor en Y."),
                          juce::Rectangle<int> (20, 80, getWidth() - 40, 48), juce::Justification::topLeft, 3);
        g.setColour (colours::text);
        g.setFont (uiFont (15.0f, true));
        g.drawText (T ("Mezcla"), 20, 146, getWidth() - 40, 20, juce::Justification::centredLeft);
        g.drawText (T ("Stems (voz, melodía, bajo, batería)"), 20, 250, getWidth() - 40, 20, juce::Justification::centredLeft);
        g.setFont (uiFont (13.0f));
        const bool ff = ffmpeg::available(), dm = stems::findDemucs().existsAsFile();
        g.setColour (dm ? colours::loop : colours::dim);
        g.drawFittedText (dm ? T ("Demucs detectado: los stems con IA se calculan en segundo plano (con la tarjeta gráfica si hay CUDA o ROCm) y se guardan en caché.")
                             : T ("Demucs no está instalado (opcional, libre). Para stems de calidad de estudio: pipx install demucs"),
                          juce::Rectangle<int> (20, 312, getWidth() - 40, 36), juce::Justification::topLeft, 2);
        g.setColour (colours::text);
        g.setFont (uiFont (15.0f, true));
        g.drawText (T ("Formatos de audio"), 20, 360, getWidth() - 40, 20, juce::Justification::centredLeft);
        g.setFont (uiFont (13.0f));
        g.setColour (ff ? colours::loop : colours::cue);
        g.drawFittedText (ff ? T ("FFmpeg detectado: además de MP3, WAV, FLAC, OGG y AIFF se abren M4A/AAC, ALAC, Opus, WMA, APE, WavPack y el audio de vídeos (MP4, MKV, WEBM…).")
                             : T ("FFmpeg no está instalado: solo se abren MP3, WAV, FLAC, OGG y AIFF. Instálalo para abrir M4A/AAC, Opus, WMA, ALAC y más."),
                          juce::Rectangle<int> (20, 386, getWidth() - 40, 40), juce::Justification::topLeft, 3);
    }
    void resized() override
    {
        headMode.setBounds (20, 44, getWidth() - 40, 28);
        autoGain.setBounds (20, 172, getWidth() - 40, 28);
        quantize.setBounds (20, 204, getWidth() - 40, 28);
        stemsMode.setBounds (20, 276, getWidth() - 40, 28);
        nativeBar.setBounds (20, 432, getWidth() - 40, 28);
        clock12.setBounds (20, 464, getWidth() - 40, 28);
        toneMatch.setBounds (20, 496, getWidth() - 40, 28);
        deskNotify.setBounds (20, 528, getWidth() - 40, 28);
        audio16.setBounds (20, 560, getWidth() - 40, 28);
    }
private:
    AppContext& ctx;
    juce::ComboBox headMode;
    juce::ToggleButton autoGain, quantize, toneMatch;
    juce::ComboBox stemsMode;
    juce::ToggleButton nativeBar, clock12, deskNotify, audio16;
};

class MidiSettings : public juce::Component, private juce::ListBoxModel
{
public:
    explicit MidiSettings (AppContext& c) : ctx (c)
    {
        list.setModel (this);
        list.setRowHeight (30);
        addAndMakeVisible (list);
        clearAll.setButtonText (T ("Borrar todas las asignaciones"));
        clearAll.onClick = [this] { ctx.midi.clearAll(); save(); list.repaint(); };
        addAndMakeVisible (clearAll);
        presetsBtn.setButtonText (T ("Presets de controladoras…"));
        presetsBtn.setTooltip (T ("Asignación lista para más de 200 controladoras (las libres de Mixxx)"));
        presetsBtn.onClick = [this] { if (ctx.openControllers) ctx.openControllers(); };
        addAndMakeVisible (presetsBtn);
    }
    ~MidiSettings() override { ctx.midi.cancelLearn(); }
    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        g.setColour (colours::dim);
        g.setFont (uiFont (13.0f));
        g.drawFittedText (T ("1) Activa tu controladora en «Entradas MIDI» (pestaña Audio).  2) Pulsa «Aprender» en una acción.  "
                             "3) Mueve el botón, perilla o fader de la controladora. Queda guardado."),
                          juce::Rectangle<int> (16, 10, getWidth() - 32, 40), juce::Justification::topLeft, 2);
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced (16);
        r.removeFromTop (44);
        {
            auto b = r.removeFromBottom (30);
            clearAll.setBounds (b.removeFromRight (240));
            b.removeFromRight (8);
            presetsBtn.setBounds (b.removeFromRight (220));
        }
        r.removeFromBottom (8);
        list.setBounds (r);
    }
    int getNumRows() override { return (int) ctx.midi.actions().size(); }
    void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool) override
    {
        const auto& a = ctx.midi.actions()[(size_t) row];
        if (row % 2) g.fillAll (colours::panel2.withAlpha (0.4f));
        g.setColour (a.deck < 0 ? colours::text : colours::forDeck (a.deck));
        g.fillRect (0, 6, 3, h - 12);
        g.setColour (colours::text);
        g.setFont (uiFont (13.5f));
        g.drawText (a.name, 12, 0, w / 2 - 12, h, juce::Justification::centredLeft, true);
        const bool learning = ctx.midi.learningAction() == row;
        g.setColour (learning ? colours::cue : colours::dim);
        g.drawText (learning ? T ("Mueve un control de la controladora…") : ctx.midi.describe (row), w / 2, 0, w / 2 - 190, h, juce::Justification::centredLeft, true);
    }
    juce::Component* refreshComponentForRow (int row, bool, juce::Component* existing) override
    {
        auto* rc = dynamic_cast<RowButtons*> (existing);
        if (rc == nullptr) { delete existing; rc = new RowButtons (*this); }
        rc->row = row;
        return rc;
    }
private:
    struct RowButtons : public juce::Component
    {
        explicit RowButtons (MidiSettings& o) : owner (o)
        {
            learn.setButtonText ("Aprender"); clear.setButtonText ("Borrar");
            learn.onClick = [this]
            {
                juce::Component::SafePointer<MidiSettings> safe (&owner);
                owner.ctx.midi.learn (row, [safe] { if (safe != nullptr) { safe->save(); safe->list.repaint(); } });
                owner.list.repaint();
            };
            clear.onClick = [this] { owner.ctx.midi.clear (row); owner.save(); owner.list.repaint(); };
            addAndMakeVisible (learn); addAndMakeVisible (clear);
            setInterceptsMouseClicks (false, true);
        }
        void resized() override
        {
            auto r = getLocalBounds().reduced (2, 3);
            clear.setBounds (r.removeFromRight (70));
            r.removeFromRight (6);
            learn.setBounds (r.removeFromRight (100));
        }
        MidiSettings& owner;
        juce::TextButton learn, clear;
        int row = 0;
    };
    void save() { ctx.props.getUserSettings()->setValue ("midiMap", ctx.midi.toString()); }
    AppContext& ctx;
    juce::ListBox list;
    juce::TextButton clearAll, presetsBtn;
};

class ComponentsPage : public juce::Component, private juce::Timer
{
public:
    ComponentsPage()
    {
        for (auto* b : { &ffBtn, &dmInstall, &dmUpdate, &dmRemove, &dmExisting, &dmManual }) addAndMakeVisible (*b);
        dmExisting.onClick = [this]
        {
            chooser = std::make_unique<juce::FileChooser> (T ("Elige el programa «demucs»"), juce::File::getSpecialLocation (juce::File::userHomeDirectory));
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& fc)
            {
                if (fc.getResult().existsAsFile() && components::useExistingDemucs (fc.getResult()))
                    sharedLog << T ("■ TornaDJ usará este Demucs: ") << fc.getResult().getFullPathName() << "\n\n";
                log.setText (sharedLog); update();
            });
        };
        dmManual.onClick = [this]
        {
            const auto txt = components::manualInstructions();
            juce::SystemClipboard::copyTextToClipboard (txt);
            sharedLog << txt << T ("\n\n(Órdenes copiadas al portapapeles)\n\n");
            log.setText (sharedLog); log.moveCaretToEnd();
        };
        ffBtn.onClick = [this] { run (components::ffmpegVersion().isEmpty() ? components::Installer::Task::InstallFfmpeg : components::Installer::Task::UpdateFfmpeg); };
        dmInstall.onClick = [this] { run (components::Installer::Task::InstallDemucs); };
        dmUpdate.onClick = [this] { run (components::Installer::Task::UpdateDemucs); };
        dmRemove.onClick = [this] { run (components::Installer::Task::RemoveDemucs); };
        log.setMultiLine (true); log.setReadOnly (true); log.setScrollbarsShown (true);
        log.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 12.0f, juce::Font::plain)));
        log.setText (sharedLog);
        addAndMakeVisible (log);
        update();
        startTimer (500);
    }
    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        const auto r = getLocalBounds().reduced (20, 16);
        auto section = [&] (int y, int buttonsWidth, const juce::String& title, const juce::String& state, const juce::String& help, bool good)
        {
            const int w = r.getWidth() - buttonsWidth - 12;
            g.setColour (colours::text); g.setFont (uiFont (15.0f, true));
            g.drawText (title, r.getX(), y, w, 22, juce::Justification::centredLeft, true);
            g.setColour (good ? colours::loop : colours::cue); g.setFont (uiFont (13.5f, true));
            g.drawText (state, r.getX(), y + 22, w, 20, juce::Justification::centredLeft, true);
            g.setColour (colours::dim); g.setFont (uiFont (13.0f));
            g.drawFittedText (help, juce::Rectangle<int> (r.getX(), y + 48, r.getWidth(), 40), juce::Justification::topLeft, 2);
            g.setColour (colours::line);
            g.fillRect (r.getX(), y + 100, r.getWidth(), 1);
        };
        section (r.getY(), 220, "FFmpeg", ffVer.isNotEmpty() ? T ("Instalado · versión ") + ffVer : T ("No instalado"),
                 T ("Abre todos los formatos de audio y vídeo y graba la mezcla en vídeo. Se instala con TornaDJ y se actualiza "
                    "con las actualizaciones del sistema; el botón las fuerza ahora mismo."), ffVer.isNotEmpty());
        section (r.getY() + 116, 470, juce::String ("Demucs"), dmVer.isNotEmpty() ? T ("Instalado · versión ") + dmVer : T ("No instalado · stems de calidad de estudio"),
                 T ("Separa voz, batería, bajo y melodía con inteligencia artificial libre (licencia MIT). Se instala dentro de TornaDJ, "
                    "sin tocar el sistema (≈ 1 GB de descarga una sola vez)."), dmVer.isNotEmpty());
        g.setColour (colours::dim); g.setFont (uiFont (12.0f, true));
        g.drawText (T ("REGISTRO"), r.getX(), r.getY() + 272, 200, 16, juce::Justification::centredLeft);
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced (20, 16);
        ffBtn.setBounds (r.getRight() - 220, r.getY() + 6, 220, 30);
        auto d = juce::Rectangle<int> (r.getX(), r.getY() + 116 + 6, r.getWidth(), 30);
        dmRemove.setBounds (d.removeFromRight (110)); d.removeFromRight (8);
        dmUpdate.setBounds (d.removeFromRight (190)); d.removeFromRight (8);
        dmInstall.setBounds (d.removeFromRight (150));
        auto e = juce::Rectangle<int> (r.getX(), r.getY() + 116 + 96, r.getWidth(), 28);
        dmExisting.setBounds (e.removeFromLeft (230)); e.removeFromLeft (8);
        dmManual.setBounds (e.removeFromLeft (280));
        log.setBounds (r.withTrimmedTop (292));
    }
private:
    void run (components::Installer::Task t)
    {
        juce::Component::SafePointer<ComponentsPage> safe (this);
        auto& inst = components::sharedInstaller();
        const bool ok = inst.start (t,
            [safe] (const juce::String& line) { sharedLog << line << "\n"; if (safe != nullptr) { safe->log.setText (sharedLog); safe->log.moveCaretToEnd(); } },
            [safe] (bool, const juce::String& summary)
            {
                sharedLog << juce::String::fromUTF8 ("■ ") << summary << "\n\n";
                ffmpeg::rescan();
                if (safe != nullptr) { safe->log.setText (sharedLog); safe->log.moveCaretToEnd(); safe->update(); }
            });
        if (! ok) sharedLog << T ("Ya hay una tarea en marcha; espera a que termine.\n");
        update();
    }
    void update()
    {
        // las versiones se averiguan en segundo plano (ejecutar pip y ffmpeg congelaba la ventana ~1 s en Windows)
        juce::Component::SafePointer<ComponentsPage> safe (this);
        components::refreshVersionsAsync ([safe] { if (safe != nullptr) safe->applyVersions(); });
        applyVersions();
    }
    void applyVersions()
    {
        ffVer = components::ffmpegVersion();
        dmVer = components::demucsVersion();
        const bool busy = components::sharedInstaller().isBusy();
        ffBtn.setButtonText (ffVer.isEmpty() ? T ("Instalar FFmpeg") : T ("Buscar actualizaciones"));
        dmInstall.setButtonText (dmVer.isEmpty() ? T ("Instalar Demucs") : T ("Reinstalar"));
        for (auto* b : { &ffBtn, &dmInstall, &dmUpdate, &dmRemove }) b->setEnabled (! busy);
        dmUpdate.setEnabled (! busy && dmVer.isNotEmpty());
        dmRemove.setEnabled (! busy && dmVer.isNotEmpty());
        dmExisting.setEnabled (! busy);
        repaint();
    }
    void timerCallback() override
    {
        const bool busy = components::sharedInstaller().isBusy();
        if (busy != wasBusy) { wasBusy = busy; update(); }
    }
    static inline juce::String sharedLog;
    juce::TextButton ffBtn, dmInstall, dmUpdate { T ("Buscar actualizaciones") }, dmRemove { "Desinstalar" },
                     dmExisting { T ("Usar uno ya instalado…") }, dmManual { T ("Instalación manual (copiar órdenes)") };
    std::unique_ptr<juce::FileChooser> chooser;
    juce::TextEditor log;
    juce::String ffVer, dmVer;
    bool wasBusy = false;
};

class AboutPage : public juce::Component
{
public:
    explicit AboutPage (AppContext& c) : ctx (c)
    {
        icon = juce::ImageCache::getFromMemory (BinaryData::icon256_png, BinaryData::icon256_pngSize);
        reset.setButtonText (T ("Restaurar configuración original…"));
        undo.setButtonText (T ("Recuperar la configuración anterior"));
        reset.setTooltip (T ("Vuelve a dejar los ajustes como recién instalado. No toca tu música, biblioteca, listas, historial, grabaciones ni Demucs."));
        undo.setTooltip (T ("Deshace la última restauración"));
        addAndMakeVisible (reset); addAndMakeVisible (undo);
        reset.onClick = [this]
        {
            juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, T ("Restaurar configuración original"),
                T ("Se restablecerán tarjeta de sonido, auriculares, controladora MIDI, vídeo, sampler y ventana.\n\n"
                   "NO se tocan tu música, la biblioteca (BPM, tonos, cues), las listas, el historial, las grabaciones ni Demucs.\n\n"
                   "Se guarda una copia para poder deshacerlo. TornaDJ se reiniciará."),
                "Restaurar", "Cancelar", nullptr,
                juce::ModalCallbackFunction::create ([this] (int r) { if (r == 1 && restoreDefaultSettings (ctx.props)) relaunchApplication(); }));
        };
        undo.onClick = [this]
        {
            if (undoRestoreSettings (ctx.props)) relaunchApplication();
            else ctx.notify (T ("No hay ninguna copia de la configuración anterior"));
        };
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced (30).removeFromBottom (34);
        reset.setBounds (r.removeFromLeft (290)); r.removeFromLeft (10);
        undo.setBounds (r.removeFromLeft (290));
    }
    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        g.drawImageWithin (icon, 30, 30, 120, 120, juce::RectanglePlacement::centred);
        g.setColour (colours::text);
        g.setFont (uiFont (30.0f, true));
        g.drawText ("TornaDJ", 170, 40, 400, 36, juce::Justification::centredLeft);
        g.setColour (colours::dim);
        g.setFont (uiFont (14.0f));
        g.drawText (T ("Versión ") + TORNADJ_VERSION, 170, 78, 400, 20, juce::Justification::centredLeft);
        g.setColour (colours::text);
        g.setFont (uiFont (14.0f));
        g.drawFittedText (T ("TornaDJ es un programa de DJ libre para eventos, bares y fiestas: mezcla a mano o sola, "
                             "con sonido profesional y pensado para quien no es DJ.\n\n"
                             "•  Mezcla: 2 o 4 platos, SYNC, key lock, BPM, rejilla y tonalidad, loops, hot cues, efectos, stems con IA, "
                             "sampler, controladoras MIDI con luces y grabación de la mezcla.\n"
                             "•  Automix: cola inteligente por tono y energía, mezcla como la harías tú, lista de respaldo (nunca silencio), "
                             "guion del evento con hora, peticiones desde el celular y control por voz.\n"
                             "•  Karaoke y vídeo: letra sincronizada, quitar la voz, karaoke CD+G (MP3+G), cola de cantantes con tono, mezcla de vídeo, proyector y emisión en directo.\n"
                             "•  Tu música: biblioteca con listas, favoritas, historial, duplicados, copias de seguridad, CD (escuchar, "
                             "pasar a tu música y grabar), importación desde otros programas, vistas por género, recientes y compatibles, "
                             "exportar la lista de canciones y convertidor de audio (MP3, FLAC, WAV, M4A, OGG).\n"
                             "•  Cuidar y mejorar tu música: salud de cada canción e «Intentar reparar», taller de restauración de "
                             "vinilos y casetes, sonido parejo por género, ecualizador del master de 10 bandas y prueba A/B y a ciegas.\n"
                             "•  Para el negocio: modo bar con clave, explícitas por horario, límite de volumen por horario, "
                             "perfiles de evento y lista de comprobación antes de empezar.\n\n"
                             "Software libre bajo licencia GNU AGPL v3. Construido con JUCE (AGPLv3). El procesado de audio, el análisis "
                             "y la restauración son propios de TornaDJ."),
                          juce::Rectangle<int> (30, 165, getWidth() - 60, juce::jmax (120, getHeight() - 165 - 80)), juce::Justification::topLeft, 40);
    }
private:
    AppContext& ctx;
    juce::Image icon;
    juce::TextButton reset, undo;
};

class BroadcastPage : public juce::Component, private juce::Timer
{
public:
    explicit BroadcastPage (AppContext& c) : ctx (c)
    {
        cfg.load (*ctx.props.getUserSettings());
        auto field = [this] (juce::TextEditor& e, const juce::String& v, const juce::String& tip)
        {
            e.setText (v, false); e.setTooltip (tip); addAndMakeVisible (e);
            e.onTextChange = [this] { store(); };
        };
        field (host, cfg.host, T ("Dirección del servidor Icecast (por ejemplo radio.miemisora.org o 192.168.1.20)"));
        field (port, juce::String (cfg.port), T ("Puerto (Icecast usa 8000 por defecto)"));
        field (mount, cfg.mount, T ("Punto de montaje: la parte final de la dirección de escucha"));
        field (user, cfg.user, T ("Casi siempre «source»"));
        field (pass, cfg.password, T ("Contraseña de emisión (source-password en icecast.xml)"));
        pass.setPasswordCharacter ((juce::juce_wchar) 0x2022);
        field (name, cfg.station, T ("Nombre que verán los oyentes"));
        field (genre, cfg.genre, T ("Género de la emisora"));
        field (desc, cfg.description, T ("Descripción breve"));
        port.setInputRestrictions (5, "0123456789");
        kind.addItemList ({ "Icecast", T ("Shoutcast (1 o 2)") }, 1);
        kind.setSelectedItemIndex (cfg.shoutcast ? 1 : 0, juce::dontSendNotification);
        kind.setTooltip (T ("Tipo de servidor. Shoutcast: pon el puerto de los oyentes (TornaDJ manda la emisión al puerto + 1); "
                            "en Shoutcast 2 con varios streams, escribe la contraseña como clave:#número"));
        kind.onChange = [this] { store(); };
        addAndMakeVisible (kind);
        format.addItemList ({ "MP3", "Ogg Vorbis", "Ogg Opus" }, 1);
        format.setSelectedItemIndex (cfg.format, juce::dontSendNotification);
        format.onChange = [this] { store(); };
        addAndMakeVisible (format);
        bitrate.addItemList ({ "64 kbps", "96 kbps", "128 kbps", "160 kbps", "192 kbps", "256 kbps", "320 kbps" }, 1);
        const int rates[] = { 64, 96, 128, 160, 192, 256, 320 };
        for (int i = 0; i < 7; ++i) if (rates[i] == cfg.bitrate) bitrate.setSelectedItemIndex (i, juce::dontSendNotification);
        bitrate.onChange = [this] { store(); };
        addAndMakeVisible (bitrate);
        titles.setButtonText (T ("Enviar el título de cada canción a los oyentes (MP3)"));
        titles.setToggleState (cfg.sendTitles, juce::dontSendNotification);
        titles.onClick = [this] { store(); };
        addAndMakeVisible (titles);
        listed.setButtonText (T ("Aparecer en directorios públicos de emisoras"));
        listed.setToggleState (cfg.publicListing, juce::dontSendNotification);
        listed.onClick = [this] { store(); };
        addAndMakeVisible (listed);
        go.onClick = [this] { if (ctx.toggleBroadcast) ctx.toggleBroadcast(); };
        addAndMakeVisible (go);
        copyUrl.setButtonText (T ("Copiar enlace de escucha"));
        copyUrl.onClick = [this] { juce::SystemClipboard::copyTextToClipboard (cfg.listenUrl()); ctx.notify (T ("Enlace copiado: ") + cfg.listenUrl()); };
        addAndMakeVisible (copyUrl);
        startTimerHz (4);
        timerCallback();
        mount.setEnabled (! cfg.shoutcast); user.setEnabled (! cfg.shoutcast); format.setEnabled (! cfg.shoutcast);
    }
    void store()
    {
        const int rates[] = { 64, 96, 128, 160, 192, 256, 320 };
        cfg.host = host.getText().trim(); cfg.port = juce::jlimit (1, 65535, port.getText().getIntValue());
        cfg.mount = mount.getText().trim(); cfg.user = user.getText().trim(); cfg.password = pass.getText();
        cfg.station = name.getText(); cfg.genre = genre.getText(); cfg.description = desc.getText();
        cfg.format = juce::jmax (0, format.getSelectedItemIndex());
        cfg.bitrate = rates[juce::jlimit (0, 6, bitrate.getSelectedItemIndex())];
        cfg.sendTitles = titles.getToggleState(); cfg.publicListing = listed.getToggleState();
        cfg.shoutcast = kind.getSelectedItemIndex() == 1;
        // Shoutcast: siempre MP3 y sin usuario ni punto de montaje
        mount.setEnabled (! cfg.shoutcast); user.setEnabled (! cfg.shoutcast); format.setEnabled (! cfg.shoutcast);
        if (cfg.shoutcast) format.setSelectedItemIndex (0, juce::dontSendNotification);
        cfg.save (*ctx.props.getUserSettings());
        repaint();
    }
    void timerCallback() override
    {
        const bool on = ctx.broadcaster != nullptr && ctx.broadcaster->isActive();
        const auto txt = on ? T ("Terminar la emisión") : T ("Empezar a emitir");
        if (go.getButtonText() != txt) go.setButtonText (txt);
        const auto m = ctx.broadcaster != nullptr ? ctx.broadcaster->getMessage() : juce::String();
        if (m != lastMsg) { lastMsg = m; repaint(); }
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced (20);
        r.removeFromTop (34);
        auto row = [&r] { auto x = r.removeFromTop (28); r.removeFromTop (8); return x; };
        auto lab = [] (juce::Rectangle<int>& x) { x.removeFromLeft (150); };
        auto a = row(); lab (a); host.setBounds (a.removeFromLeft (300)); a.removeFromLeft (10); port.setBounds (a.removeFromLeft (80));
        a.removeFromLeft (10); kind.setBounds (a.removeFromLeft (170));
        a = row(); lab (a); mount.setBounds (a.removeFromLeft (180));
        a = row(); lab (a); user.setBounds (a.removeFromLeft (180)); a.removeFromLeft (10); pass.setBounds (a.removeFromLeft (200));
        a = row(); lab (a); format.setBounds (a.removeFromLeft (140)); a.removeFromLeft (10); bitrate.setBounds (a.removeFromLeft (120));
        a = row(); lab (a); name.setBounds (a.removeFromLeft (390));
        a = row(); lab (a); genre.setBounds (a.removeFromLeft (180)); a.removeFromLeft (10); desc.setBounds (a.removeFromLeft (200));
        a = row(); titles.setBounds (a.removeFromLeft (520));
        a = row(); listed.setBounds (a.removeFromLeft (520));
        r.removeFromTop (6);
        a = r.removeFromTop (34); go.setBounds (a.removeFromLeft (200)); a.removeFromLeft (10); copyUrl.setBounds (a.removeFromLeft (200));
        msgArea = r.reduced (0, 6);
    }
    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        g.setColour (colours::text);
        g.setFont (uiFont (15.0f, true));
        g.drawText (T ("Emisión en directo (radio por Internet: Icecast o Shoutcast)"), 20, 16, getWidth() - 40, 20, juce::Justification::centredLeft);
        g.setColour (colours::dim);
        g.setFont (uiFont (13.0f));
        const char* labels[] = { "Servidor y puerto", "Punto de montaje", "Usuario / contraseña", "Formato y calidad", "Nombre de la emisora", "Género / descripción" };
        int y = 54;
        for (auto* l : labels) { g.drawText (T (l), 20, y, 145, 28, juce::Justification::centredLeft); y += 36; }
        g.setColour (colours::text.withAlpha (0.8f));
        g.drawFittedText (T ("Los oyentes escuchan en: ") + cfg.listenUrl() + "\n" + lastMsg, msgArea, juce::Justification::topLeft, 4);
    }
private:
    AppContext& ctx;
    BroadcastSettings cfg;
    juce::TextEditor host, port, mount, user, pass, name, genre, desc;
    juce::ComboBox format, bitrate, kind;
    juce::ToggleButton titles, listed;
    juce::TextButton go, copyUrl;
    juce::Rectangle<int> msgArea;
    juce::String lastMsg;
};

class VolumePage : public juce::Component, private juce::Timer
{
public:
    explicit VolumePage (AppContext& c) : ctx (c)
    {
        auto* p = ctx.props.getUserSettings();
        limitOn.setButtonText (T ("Limitar el volumen máximo por horario (normas de ruido, vecinos)"));
        limitOn.setToggleState (p->getBoolValue ("limitOn", false), juce::dontSendNotification);
        from.setText (p->getValue ("limitFrom", "22:00"), false);
        to.setText (p->getValue ("limitTo", "06:00"), false);
        level.addItemList ({ T ("-3 dB (un poco)"), T ("-6 dB (la mitad de fuerte)"), T ("-10 dB"), T ("-15 dB"), T ("-20 dB (muy bajo)") }, 1);
        level.setSelectedItemIndex (p->getIntValue ("limitLevel", 1), juce::dontSendNotification);
        earOn.setButtonText (T ("Cuidar mis oídos: avisarme cuando lleve demasiado volumen en los auriculares"));
        earOn.setToggleState (p->getBoolValue ("earOn", true), juce::dontSendNotification);
        phones.addItemList ({ T ("Auriculares de DJ (sensibles, ~105 dB)"), T ("Auriculares normales (~100 dB)"), T ("Auriculares de estudio (~95 dB)") }, 1);
        phones.setSelectedItemIndex (p->getIntValue ("earPhones", 0), juce::dontSendNotification);
        auto store = [this]
        {
            auto* q = ctx.props.getUserSettings();
            q->setValue ("limitOn", limitOn.getToggleState()); q->setValue ("limitFrom", from.getText()); q->setValue ("limitTo", to.getText());
            q->setValue ("limitLevel", level.getSelectedItemIndex()); q->setValue ("earOn", earOn.getToggleState()); q->setValue ("earPhones", phones.getSelectedItemIndex());
        };
        limitOn.onClick = store; earOn.onClick = store;
        from.onTextChange = store; to.onTextChange = store;
        level.onChange = store; phones.onChange = store;
        for (auto* c2 : { (juce::Component*) &limitOn, (juce::Component*) &from, (juce::Component*) &to, (juce::Component*) &level,
                          (juce::Component*) &earOn, (juce::Component*) &phones }) addAndMakeVisible (c2);
        startTimer (1000);
    }
    void timerCallback() override { repaint(); }
    void resized() override
    {
        limitOn.setBounds (20, 50, getWidth() - 40, 26);
        from.setBounds (100, 84, 80, 26); to.setBounds (240, 84, 80, 26); level.setBounds (400, 84, 220, 26);
        earOn.setBounds (20, 170, getWidth() - 40, 26);
        phones.setBounds (160, 204, 300, 26);
    }
    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        g.setColour (colours::text);
        g.setFont (uiFont (15.0f, true));
        g.drawText (T ("Volumen por horario"), 20, 18, 400, 24, juce::Justification::centredLeft);
        g.drawText (T ("Cuidado del oído"), 20, 140, 400, 24, juce::Justification::centredLeft);
        g.setColour (colours::dim);
        g.setFont (uiFont (13.0f));
        g.drawText (T ("Desde"), 40, 84, 60, 26, juce::Justification::centredLeft);
        g.drawText (T ("hasta"), 190, 84, 50, 26, juce::Justification::centredLeft);
        g.drawText (T ("bajar a"), 330, 84, 70, 26, juce::Justification::centredLeft);
        g.drawText (T ("Tus auriculares:"), 40, 204, 120, 26, juce::Justification::centredLeft);
        const float dose = (float) ctx.props.getUserSettings()->getDoubleValue ("earDose", 0.0);
        g.setFont (uiFont (12.5f));
        g.drawFittedText (T ("El límite baja todo lo que sale por los altavoces (y lo que se graba o emite) mientras dure el horario; "
                             "el limitador sigue protegiendo los picos.\n\n"),
                          20, 114, getWidth() - 40, 26, juce::Justification::topLeft, 2);
        g.drawFittedText (T ("Dosis de sonido de hoy en los auriculares: ") + juce::String (juce::roundToInt (dose * 100.0f)) + T (" %  (100 % = el máximo diario recomendado: "
                             "85 dB durante 8 horas; cada 3 dB más, la mitad de tiempo). Es una estimación: depende del volumen de tus auriculares y de tu tarjeta."),
                          20, 240, getWidth() - 40, 60, juce::Justification::topLeft, 4);
    }
private:
    AppContext& ctx;
    juce::ToggleButton limitOn, earOn;
    juce::TextEditor from, to;
    juce::ComboBox level, phones;
};

/** Opciones de vídeo y karaoke que no dependen de la ventana de vídeo abierta. */
class VideoOptions : public juce::Component
{
public:
    explicit VideoOptions (AppContext& c) : ctx (c)
    {
        auto* s = ctx.props.getUserSettings();
        auto setup = [this, s] (juce::ToggleButton& b, const juce::String& text, const char* key, bool def)
        {
            b.setButtonText (text);
            b.setToggleState (s->getBoolValue (key, def), juce::dontSendNotification);
            b.onClick = [this, &b, key] { ctx.props.getUserSettings()->setValue (key, b.getToggleState()); if (ctx.settingsChanged) ctx.settingsChanged(); };
            addAndMakeVisible (b);
        };
        setup (gpu, T ("Usar la tarjeta gráfica para el vídeo (decodificar y grabar; si ves franjas o parpadeos, apágalo)"), "vGpu", true);
        setup (autoLyrics, T ("Sincronía automática de la letra con la voz (recomendado)"), "lyricsAuto", true);
        setup (showLyrics, T ("Mostrar la letra en el vídeo aunque el karaoke esté apagado (botón LETRA)"), "vLyrics", false);
        setup (fill, T ("Vídeo a pantalla llena (recorta los bordes en vez de dejar franjas negras)"), "vFill", false);
        setup (fast, T ("Karaoke con la separación rápida si no hay stems de IA (quita la voz, pero también parte de la música)"), "karaokeFast", false);
        tabAuto.addItemList ({ T ("Nunca"), T ("Solo la primera vez en cada sesión (recomendado)"), T ("Siempre") }, 1);
        tabAuto.setSelectedItemIndex (s->getIntValue ("videoTabAuto", 1), juce::dontSendNotification);
        tabAuto.onChange = [this] { ctx.props.getUserSettings()->setValue ("videoTabAuto", tabAuto.getSelectedItemIndex()); };
        addAndMakeVisible (tabAuto);
    }
    void resized() override
    {
        int y = 20;
        for (auto* b : { &gpu, &autoLyrics, &showLyrics, &fill, &fast }) { b->setBounds (20, y, getWidth() - 40, 28); y += 38; }
        tabAuto.setBounds (360, y + 4, juce::jmin (420, getWidth() - 380), 28);
    }
    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        g.setColour (colours::dim);
        g.setFont (uiFont (12.5f));
        g.drawFittedText (T ("Configuración recomendada para karaoke: Demucs instalado (Componentes de IA), sincronía automática encendida y la ventana de salida "
                             "en el proyector o TV a pantalla completa. Ajustes finos de la letra (±0,2 s por canción): botón ▾ junto a LETRA en el panel de vídeo."),
                          20, 270, getWidth() - 40, 80, juce::Justification::topLeft, 4);
        g.setColour (colours::text); g.setFont (uiFont (13.5f));
        g.drawText (T ("Abrir la pestaña VÍDEO al cargar un vídeo (nunca en automix):"), 20, 214, 340, 28, juce::Justification::centredLeft);
    }
private:
    AppContext& ctx;
    juce::ToggleButton gpu, autoLyrics, showLyrics, fill, fast;
    juce::ComboBox tabAuto;
};

/** Ajustes ordenados por TAREA (lo que quieres hacer), con un buscador arriba. Los ajustes que viven
    en otras ventanas (vídeo, luces, peticiones…) aparecen aquí como accesos directos. */
/** «Lo que TornaDJ hace solo»: cada función automática, qué hace y su interruptor. Lo que no se puede apagar
    (porque protege el equipo o tus datos) también se explica aquí. */
class AutoPage : public juce::Component
{
public:
    explicit AutoPage (AppContext& c) : ctx (c)
    {
        struct Def { const char* key; bool def; const char* title; const char* detail; };
        static const Def defs[] = {
            { "autoGain", true, "Volumen automático entre canciones",
              "Al sonar, cada canción se sube o se baja para que todas suenen igual de fuerte. El archivo no se toca." },
            { "toneMatch", true, "Sonido parejo por género",
              "Al sonar, corrige un poco graves, medios y agudos para que cada canción suene como las de su género (60 %, nunca más de 4 dB por banda). Se ajusta en MÚSICA ▾ › Sonido parejo por género. El archivo no se toca." },
            { "quantize", true, "Cuantizar (hot cues y loops en el golpe)",
              "Los hot cues y los loops caen justo en el golpe más cercano, aunque pulses un poco antes o después." },
            { "earOn", true, "Cuidar mis oídos",
              "Avisa cuando llevas demasiado tiempo y volumen en los auriculares." },
            { "desktopNotify", true, "Avisos en el escritorio",
              "Cuando termina una tarea larga (stems, letras, restauración…) y TornaDJ no está delante, avisa también en el escritorio." },
            { "audioInfo", true, "Mostrar arriba la salida de audio",
              "Tarjeta de sonido, frecuencia y latencia en la barra de arriba. Si hay un problema de audio, se muestra siempre." },
            { "miniOnTop", true, "Mini reproductor siempre encima",
              "El mini reproductor queda por encima de las demás ventanas." },
        };
        for (const auto& d : defs)
        {
            auto* b = toggles.add (new juce::ToggleButton (T (d.title)));
            b->setToggleState (ctx.props.getUserSettings()->getBoolValue (d.key, d.def), juce::dontSendNotification);
            const juce::String key (d.key);
            b->onClick = [this, b, key]
            {
                ctx.props.getUserSettings()->setValue (key, b->getToggleState());
                applySavedSettings (ctx);
                if (key == "toneMatch" && ctx.curvesChanged) ctx.curvesChanged();
                if (ctx.settingsChanged) ctx.settingsChanged();
                if (auto* top = getTopLevelComponent()) top->repaint();
            };
            addAndMakeVisible (b);
            auto* l = details.add (new juce::Label ({}, T (d.detail)));
            l->setColour (juce::Label::textColourId, colours::dim);
            l->setFont (uiFont (12.5f));
            l->setJustificationType (juce::Justification::topLeft);
            addAndMakeVisible (l);
        }
        always.setText (T ("Siempre activo (protege el sonido o tus datos, no se apaga):\n"
                           "•  Limitador del master (LIM): solo actúa en el instante en que un pico distorsionaría.\n"
                           "•  Copia de seguridad diaria de la biblioteca (Herramientas › Copias de seguridad para volver a una).\n"
                           "•  Revisión de tus carpetas de música: encuentra canciones nuevas y las que cambiaron de sitio.\n"
                           "•  Canal invertido y desvío de continua: si la revisión de salud los encontró, se corrigen al sonar.\n\n"
                           "El consumo de CPU y memoria arriba se elige en AJUSTES ▾ › Consumo arriba."), juce::dontSendNotification);
        always.setColour (juce::Label::textColourId, colours::text.withAlpha (0.85f));
        always.setFont (uiFont (12.5f));
        always.setJustificationType (juce::Justification::topLeft);
        addAndMakeVisible (always);
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced (20, 12);
        for (int i = 0; i < toggles.size(); ++i)
        {
            toggles[i]->setBounds (r.removeFromTop (28));
            details[i]->setBounds (r.removeFromTop (38).withTrimmedLeft (26));
            r.removeFromTop (6);
        }
        r.removeFromTop (8);
        always.setBounds (r.removeFromTop (130));
    }
private:
    AppContext& ctx;
    juce::OwnedArray<juce::ToggleButton> toggles;
    juce::OwnedArray<juce::Label> details;
    juce::Label always;
};

/** Biblioteca › Quitadas: las canciones y carpetas que se quitaron de la biblioteca (sin borrarlas del disco),
    para verlas y devolverlas con lo que se sabía de cada una (BPM, cues, valoración…). */
class IgnoredPage : public juce::Component, private juce::ListBoxModel
{
public:
    explicit IgnoredPage (AppContext& c) : ctx (c)
    {
        list.setModel (this);
        list.setRowHeight (44);
        list.setMultipleSelectionEnabled (true);
        list.setColour (juce::ListBox::backgroundColourId, colours::panel2);
        addAndMakeVisible (list);
        for (auto* b : { &giveBack, &giveBackAll, &reveal }) addAndMakeVisible (b);
        giveBack.setButtonText (T ("Devolver a la biblioteca"));
        giveBack.setTooltip (T ("Las elegidas vuelven a la biblioteca con su BPM, cues y valoración (Ctrl o Mayús + clic para elegir varias)"));
        giveBack.onClick = [this]
        {
            juce::StringArray paths;
            const auto sel = list.getSelectedRows();
            for (int i = 0; i < sel.size(); ++i) if (sel[i] < (int) items.size()) paths.add (items[(size_t) sel[i]].path);
            restore (paths);
        };
        giveBackAll.setButtonText (T ("Devolver todas"));
        giveBackAll.onClick = [this]
        {
            juce::StringArray paths;
            for (const auto& it : items) paths.add (it.path);
            restore (paths);
        };
        reveal.setButtonText (T ("Mostrar en la carpeta"));
        reveal.onClick = [this]
        {
            if (const int r = list.getSelectedRow(); r >= 0 && r < (int) items.size()) revealInFileManager (juce::File (items[(size_t) r].path));
        };
        reload();
        setSize (700, 460);
    }
    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        g.setColour (colours::dim);
        g.setFont (uiFont (13.0f));
        g.drawFittedText (T ("Canciones y carpetas que quitaste de la biblioteca con «Quitar de la biblioteca» (clic derecho o Supr). Sus archivos siguen en el disco, "
                             "pero no vuelven a entrar solos al buscar canciones nuevas. Devuélvelas desde aquí: vuelven con su BPM, cues y valoración. "
                             "Añadir a mano una carpeta con «+ Añadir carpeta» también devuelve lo que se había quitado de ella."),
                          juce::Rectangle<int> (16, 10, getWidth() - 32, 58), juce::Justification::topLeft, 4);
        if (items.empty())
        {
            g.setColour (colours::text.withAlpha (0.8f));
            g.setFont (uiFont (14.0f));
            g.drawText (T ("No has quitado ninguna canción ni carpeta de la biblioteca."), list.getBounds().reduced (12), juce::Justification::centred);
        }
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced (16);
        r.removeFromTop (64);
        auto b = r.removeFromBottom (32);
        giveBack.setBounds (b.removeFromLeft (220)); b.removeFromLeft (8);
        giveBackAll.setBounds (b.removeFromLeft (160)); b.removeFromLeft (8);
        reveal.setBounds (b.removeFromLeft (200));
        r.removeFromBottom (8);
        list.setBounds (r);
    }
private:
    int getNumRows() override { return (int) items.size(); }
    void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected) override
    {
        if (row < 0 || row >= (int) items.size()) return;
        const auto& it = items[(size_t) row];
        if (selected) { g.setColour (colours::deckA.withAlpha (0.25f)); g.fillRect (0, 0, w, h); }
        const juce::File f (it.path);
        const bool exists = it.folder ? f.isDirectory() : f.existsAsFile();
        g.setColour (it.folder ? colours::deckA : colours::deckB);
        g.setFont (uiFont (15.0f, true));
        g.drawText (it.folder ? T ("▣") : T ("♪"), 6, 0, 24, h, juce::Justification::centred);
        g.setColour (colours::text);
        g.setFont (uiFont (14.0f, true));
        g.drawText (it.folder ? T ("Carpeta «") + f.getFileName() + T ("»") : f.getFileNameWithoutExtension(), 36, 3, w - 250, h / 2, juce::Justification::centredLeft, true);
        g.setColour (colours::dim);
        g.setFont (uiFont (12.0f));
        g.drawText (f.getParentDirectory().getFullPathName(), 36, h / 2, w - 250, h / 2 - 3, juce::Justification::centredLeft, true);
        juce::String right = T ("quitada el ") + juce::Time (it.when).formatted ("%d/%m/%Y");
        if (it.folder) right = juce::String (it.songs) + (it.songs == 1 ? T (" canción · ") : T (" canciones · ")) + right;
        if (! exists) right = T ("ya no está en el disco · ") + right;
        g.drawText (right, w - 210, 0, 200, h, juce::Justification::centredRight, true);
    }
    void restore (const juce::StringArray& paths)
    {
        if (paths.isEmpty()) return;
        const int back = ctx.library.unignore (paths);
        for (const auto& p : paths)
            if (juce::File (p).isDirectory() && ctx.addLibraryFolder) ctx.addLibraryFolder (juce::File (p));   // vuelve también a «Carpetas de música»
        if (ctx.libraryChanged) ctx.libraryChanged();
        ctx.notify (juce::String (back) + (back == 1 ? T (" canción devuelta a la biblioteca") : T (" canciones devueltas a la biblioteca"))
                    + T (" (las que no tenían datos entran al buscar canciones nuevas)"));
        reload();
    }
    void reload()
    {
        items = ctx.library.ignoredItems();
        list.updateContent();
        list.deselectAllRows();
        repaint();
    }
    AppContext& ctx;
    std::vector<Library::Ignored> items;
    juce::ListBox list;
    juce::TextButton giveBack, giveBackAll, reveal;
};

class SettingsContent : public juce::Component, private juce::TextEditor::Listener
{
public:
    struct Launcher { juce::String title, detail, command; };
    struct Section
    {
        juce::String title, subtitle;
        std::vector<std::pair<juce::String, std::function<juce::Component*()>>> pages;
        std::vector<Launcher> launchers;
    };
    struct IndexEntry { int section, page; juce::String title, words; };

    SettingsContent (AppContext& c, int oldTab) : ctx (c)
    {
        auto add = [this] (Section s) { sections.push_back (std::move (s)); };
        add ({ T ("Sonido"), T ("Tarjeta de sonido, auriculares, volumen parejo y cuidado del oído"),
               { { T ("Tarjeta de sonido"), [this] { return (juce::Component*) new juce::AudioDeviceSelectorComponent (ctx.devices, 0, 2, 2, 8, true, true, true, false); } },
                 { T ("Mezcla y auriculares"), [this] { return (juce::Component*) new MixSettings (ctx); } },
                 { T ("Volumen y oído"), [this] { return (juce::Component*) new VolumePage (ctx); } } },
               { { T ("Efectos externos (plugins LV2, VST3, LADSPA)"), T ("Reverbs, compresores y más de otros programas libres"), "plugins lv2 vst3" },
                 { T ("Sonido de otra aplicación"), T ("Spotify, el navegador o YouTube a un plato, como una radio (EQUIPO ▾)"), "otra aplicacion spotify" } } });
        add ({ T ("Vídeo y karaoke"), T ("Vídeos musicales, letra en pantalla, karaoke, tu marca y emisión de vídeo"),
               { { T ("Vídeo"), [this] { return (juce::Component*) new VideoOptions (ctx); } } },
               { { T ("Panel de vídeo y karaoke"), T ("KARAOKE, LETRA (y su ▾: sincronía, buscar letra), transiciones y salida para el proyector"), "panel de video y karaoke" },
                 { T ("Mi marca: logo y nombre en el vídeo"), T ("Tu logo y el nombre del bar o DJ en una esquina, en pantalla y en la emisión"), "mi marca logo" },
                 { T ("Cola de cantantes del karaoke"), T ("Turnos, tono de cada cantante y puntuación"), "karaoke cola de cantantes" },
                 { T ("Emitir el vídeo en directo"), T ("YouTube, Twitch o Facebook (RTMP)"), "emitir el video en directo" } } });
        add ({ T ("Fiesta y público"), T ("Radio por Internet, peticiones, control desde el celular, luces y perfiles de evento"),
               { { T ("Emisión de audio"), [this] { return (juce::Component*) new BroadcastPage (ctx); } } },
               { { T ("Peticiones del público desde el celular"), T ("Un código QR: los invitados piden canciones (también por nombre)"), "peticiones del publico" },
                 { T ("Control remoto desde el celular"), T ("Maneja TornaDJ y el automix desde el móvil"), "control remoto desde el celular" },
                 { T ("Luces al ritmo"), T ("DMX, Art-Net, sACN y WLED siguiendo la música"), "luces al ritmo" },
                 { T ("Lista de comprobación antes del evento"), T ("Revisa sonido, micrófono, disco, componentes, guion y automix (Ctrl+T)"), "lista de comprobacion" },
                 { T ("Mapa de energía y sugerencias"), T ("Cómo sube y baja la fiesta y qué poner después"), "mapa de energia" } } });
        add ({ T ("Controladoras"), T ("MIDI, HID, presets de más de 200 modelos, vinilo de control y sincronía"),
               { { T ("Controladora MIDI"), [this] { return (juce::Component*) new MidiSettings (ctx); } } },
               { { T ("Presets de controladoras"), T ("Asignaciones listas (las libres de Mixxx)"), "controladoras presets" },
                 { T ("Vinilo de control (timecode)"), T ("Tocadiscos o CDJ con disco de timecode"), "vinilo de control" },
                 { T ("Sincronía: reloj MIDI y OSC"), T ("Que otras máquinas sigan el tempo de TornaDJ"), "sincronia reloj midi" },
                 { T ("Control por voz"), T ("«TornaDJ, siguiente canción»"), "control por voz" } } });
        add ({ T ("Componentes de IA"), T ("FFmpeg, Demucs (stems), Whisper (letras), voces e inteligencia artificial libre"),
               { { T ("Componentes"), [] { return (juce::Component*) new ComponentsPage(); } } },
               { { T ("Inteligencia artificial libre"), T ("Letras, voces del locutor y asistente, todo en tu equipo"), "inteligencia artificial libre" },
                 { T ("Asistente DJ"), T ("Arma un set con una frase"), "asistente dj" } } });
        add ({ T ("Vista y organización"), T ("Vistas, tu propia vista, perfiles de evento, atajos de teclado y primera configuración"),
               {},
               { { T ("Editor de vista"), T ("Crea tu propia vista arrastrando paneles; se guarda y se puede compartir (Ctrl+E)"), "editor de vista" },
                 { T ("Vista Clásica"), T ("Ctrl+1"), "vista clasica" }, { T ("Vista Pro (ondas grandes)"), T ("Ctrl+2"), "vista pro" },
                 { T ("Vista Karaoke"), T ("Ctrl+3"), "vista karaoke" }, { T ("Vista Escenario (botones grandes)"), T ("Ctrl+4"), "vista escenario" },
                 { T ("Vista Táctil"), T ("Ctrl+5"), "vista tactil" }, { T ("Mi vista"), T ("La que armaste con el editor (Ctrl+6)"), "vista mi vista" },
                 { T ("Atajos de teclado"), T ("Todos, en la ayuda rápida (F1) y en el manual"), "atajos de teclado" },
                 { T ("Modo ahorro de CPU (encender / apagar)"), T ("La ventana se anima a 30 fotogramas/s: menos CPU en equipos modestos; el sonido no cambia"), "modo ahorro de cpu" },
                 { T ("Asistente de configuración"), T ("Esencial, Profesional o Personalizado: sonido, música, CD, controladora, IA y vista, paso a paso"), "asistente de configuraci" },
                 { T ("Registro de rendimiento"), T ("Bloqueos de la interfaz, cortes de audio y memoria anotados solos (para diagnosticar)"), "registro de rendimiento" } } });
        add ({ T ("Acerca de"), T ("Versión, licencia, restaurar ajustes y créditos"),
               { { T ("Acerca de"), [this] { return (juce::Component*) new AboutPage (ctx); } } }, {} });
        add ({ T ("Lo que TornaDJ hace solo"), T ("Las funciones automáticas: qué hace cada una y su interruptor"),
               { { T ("Funciones automáticas"), [this] { return (juce::Component*) new AutoPage (ctx); } } }, {} });
        add ({ T ("Biblioteca"), T ("Canciones y carpetas quitadas de la biblioteca: verlas y devolverlas"),
               { { T ("Quitadas de la biblioteca"), [this] { return (juce::Component*) new IgnoredPage (ctx); } } }, {} });

        // índice para el buscador: lo que hay DENTRO de cada página
        index = {
            { 0, 0, T ("Tarjeta de sonido y latencia"), "tarjeta sonido salida audio latencia bufer buffer frecuencia muestreo dispositivo pipewire alsa jack pulse entrada microfono" },
            { 0, 1, T ("Auriculares (preescucha)"), "auriculares preescucha cue canales 3 4 dividida jack split" },
            { 0, 1, T ("Sonido parejo (Match EQ)"), "sonido parejo match eq graves agudos igualar tono" },
            { 0, 1, T ("Auto-gain: mismo volumen en todas"), "auto gain volumen igualar loudness lufs r128 normalizar" },
            { 0, 1, T ("Cuantizar"), "cuantizar quantize hot cues loops golpe" },
            { 0, 1, T ("Stems (voz, melodía, bajo, batería)"), "stems separacion voz melodia bajo bateria demucs" },
            { 0, 1, T ("Reloj de 12 / 24 horas"), "reloj hora 12 24" },
            { 0, 1, T ("Canciones en memoria a 16 bits"), "memoria ram 16 bits rendimiento ahorro" },
            { 0, 1, T ("Avisos del escritorio al terminar tareas largas"), "aviso notificacion escritorio terminado demucs whisper" },
            { 0, 1, T ("Barra de ventana del sistema"), "barra ventana titulo sistema" },
            { 0, 2, T ("Volumen por horario"), "volumen horario limite noche vecinos" },
            { 0, 2, T ("Cuidado del oído (dosis en auriculares)"), "oido dosis auriculares salud" },
            { 1, 0, T ("Usar la tarjeta gráfica para el vídeo"), "gpu tarjeta grafica video aceleracion vaapi nvenc" },
            { 1, 0, T ("Sincronía automática de la letra"), "letra sincronia automatica karaoke desfase" },
            { 2, 0, T ("Radio por Internet (Icecast)"), "emision radio internet icecast stream directo servidor" },
            { 3, 0, T ("Asignar botones de la controladora (aprender)"), "midi aprender asignar controladora botones hid" },
            { 4, 0, T ("Instalar FFmpeg, Demucs, Whisper, Piper"), "componentes instalar ffmpeg demucs whisper piper ia actualizaciones" },
            { 6, 0, T ("Restaurar los ajustes de fábrica"), "restaurar fabrica reiniciar ajustes version licencia" },
            { 8, 0, T ("Canciones quitadas de la biblioteca (devolverlas)"), "quitadas ignoradas biblioteca devolver eliminar borrar papelera canciones carpetas" },
            { 7, 0, T ("Lo que TornaDJ hace solo (funciones automáticas)"), "automatico solo volumen automatico sonido parejo cuantizar oidos avisos escritorio apagar encender limitador copia" },
        };
        for (int si = 0; si < (int) sections.size(); ++si)
            for (const auto& l : sections[(size_t) si].launchers) index.push_back ({ si, -1, l.title, (l.detail + " " + l.command).toLowerCase() });

        search.setTextToShowWhenEmpty (T ("Buscar un ajuste (auriculares, latencia, logo, luces, letra…)"), colours::dim);
        search.onEscapeKey = [this] { search.clearSearch(); };   // Esc o la ✕ vacían la búsqueda
        search.addListener (this);
        search.setFont (uiFont (15.0f));
        addAndMakeVisible (search);
        for (int i = 0; i < (int) sections.size(); ++i)
        {
            auto* b = sectionButtons.add (new juce::TextButton (sections[(size_t) i].title));
            b->setClickingTogglesState (false);
            b->getProperties().set ("bold", true);
            b->onClick = [this, i] { search.clear(); select (i, 0); };
            addAndMakeVisible (b);
        }
        results.setScrollBarsShown (true, false);
        results.setViewedComponent (&resultList, false);
        addChildComponent (results);
        launcherView.setScrollBarsShown (true, false);
        launcherView.setViewedComponent (&launcherList, false);
        addChildComponent (launcherView);
        // pestañas antiguas (0-6) → sección y página nuevas
        static const int map[7][2] = { { 0, 0 }, { 0, 1 }, { 3, 0 }, { 4, 0 }, { 2, 0 }, { 0, 2 }, { 6, 0 } };
        const int t = juce::jlimit (0, 6, oldTab);
        select (map[t][0], map[t][1]);
        {
            const auto* d = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
            const int maxH = d != nullptr ? d->userArea.getHeight() - 90 : 780;
            setSize (1000, juce::jlimit (520, 780, maxH));
        }
        if (const auto q = juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_SEARCH", {}); q.isNotEmpty()) search.setText (q, true);   // pruebas
        if (const auto sec = juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_SECTION", {}); sec.isNotEmpty()) select (sec.getIntValue(), juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_PAGE", "0").getIntValue());
    }

    /** Abre una pestaña «antigua» (0 audio · 1 mezcla · 2 MIDI · 3 componentes · 4 emisión · 5 volumen · 6 acerca de). */
    void selectOld (int oldTab)
    {
        static const int map[7][2] = { { 0, 0 }, { 0, 1 }, { 3, 0 }, { 4, 0 }, { 2, 0 }, { 0, 2 }, { 6, 0 } };
        const int t = juce::jlimit (0, 6, oldTab);
        search.clear();
        select (map[t][0], map[t][1]);
    }

    void openAt (int section, int page) { search.clear(); select (section, page); }

    /** Los accesos directos («Abrir») de todas las secciones: título y orden que ejecutan (para la revisión). */
    std::vector<std::pair<juce::String, juce::String>> launcherCommands() const
    {
        std::vector<std::pair<juce::String, juce::String>> out;
        for (const auto& sec : sections) for (const auto& l : sec.launchers) out.push_back ({ l.title, l.command });
        return out;
    }

    void select (int s, int page)
    {
        current = juce::jlimit (0, (int) sections.size() - 1, s);
        for (int i = 0; i < sectionButtons.size(); ++i)
        {
            sectionButtons[i]->setToggleState (i == current, juce::dontSendNotification);
            setAccent (*sectionButtons[i], i == current ? colours::deckA : colours::dim);
        }
        const auto& sec = sections[(size_t) current];
        tabs.reset();
        launcherButtons.clear();
        if (! sec.pages.empty())
        {
            tabs = std::make_unique<juce::TabbedComponent> (juce::TabbedButtonBar::TabsAtTop);
            tabs->setTabBarDepth (32);
            for (const auto& [name, make] : sec.pages) tabs->addTab (name, colours::panel, new ScrollWrap (make()), true);   // con scroll si no cabe
            if (! sec.launchers.empty()) tabs->addTab (T ("Más en «") + sec.title + T ("»"), colours::panel, makeLauncherPage (sec), true);
            tabs->setCurrentTabIndex (juce::jlimit (0, tabs->getNumTabs() - 1, page));
            addAndMakeVisible (*tabs);
            launcherView.setVisible (false);
        }
        else
        {
            buildLaunchers (launcherList, sec);
            launcherView.setVisible (search.isEmpty());
        }
        showResults (false);
        resized(); repaint();
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::bg);
        g.setColour (colours::panel);
        g.fillRect (side);
        if (! resultsVisible)
        {
            const auto& sec = sections[(size_t) current];
            auto h = head;
            g.setColour (colours::text);
            g.setFont (uiFont (20.0f, true));
            g.drawText (sec.title, h.removeFromTop (28), juce::Justification::centredLeft);
            g.setColour (colours::dim);
            g.setFont (uiFont (13.0f));
            g.drawText (sec.subtitle, head.withTrimmedTop (28), juce::Justification::centredLeft, true);
        }
        g.setColour (colours::dim);
        g.setFont (uiFont (11.5f));
        g.drawFittedText (T ("Ajustes ordenados por lo que quieres hacer. Todo lo de TornaDJ también se encuentra con Ctrl+K."),
                          side.reduced (12, 0).removeFromBottom (54), juce::Justification::centredLeft, 3);
    }

    void resized() override
    {
        auto r = getLocalBounds();
        side = r.removeFromLeft (210);
        auto sb = side.reduced (10, 12);
        search.setBounds (r.removeFromTop (52).reduced (14, 10));
        for (auto* b : sectionButtons) { b->setBounds (sb.removeFromTop (40)); sb.removeFromTop (6); }
        head = r.removeFromTop (58).reduced (18, 4);
        auto body = r.reduced (10, 0).withTrimmedBottom (10);
        if (tabs != nullptr) tabs->setBounds (body);
        launcherView.setBounds (body);
        layoutList (launcherList, launcherButtons, launcherView.getMaximumVisibleWidth());
        results.setBounds (getLocalBounds().withTrimmedLeft (210).withTrimmedTop (52).reduced (10, 6));
        layoutList (resultList, resultButtons, results.getMaximumVisibleWidth());
    }

private:
    // ---- página de accesos directos ----
    struct LauncherList : juce::Component
    {
        std::vector<std::pair<juce::String, juce::String>> rows;   // título, detalle
        void paint (juce::Graphics& g) override
        {
            for (size_t i = 0; i < rows.size(); ++i)
            {
                const int y = (int) i * 58;
                if (i % 2 == 0) { g.setColour (colours::well.withAlpha (0.45f)); g.fillRect (0, y, getWidth(), 58); }
                g.setColour (colours::text); g.setFont (uiFont (14.5f, true));
                g.drawText (rows[i].first, 16, y + 8, getWidth() - 200, 20, juce::Justification::centredLeft);
                g.setColour (colours::dim); g.setFont (uiFont (12.5f));
                g.drawFittedText (rows[i].second, 16, y + 28, getWidth() - 200, 24, juce::Justification::topLeft, 2);
            }
        }
    };
    struct LauncherPage : juce::Component
    {
        juce::Viewport vp; LauncherList list; juce::OwnedArray<juce::TextButton> buttons;
        void resized() override
        {
            vp.setBounds (getLocalBounds());
            const int w = vp.getMaximumVisibleWidth();
            list.setSize (w, (int) list.rows.size() * 58);
            for (int i = 0; i < buttons.size(); ++i) buttons[i]->setBounds (w - 170, i * 58 + 14, 150, 30);
        }
    };
    juce::Component* makeLauncherPage (const Section& sec)
    {
        auto* p = new LauncherPage();
        p->vp.setViewedComponent (&p->list, false);
        p->vp.setScrollBarsShown (true, false);
        p->addAndMakeVisible (p->vp);
        for (const auto& l : sec.launchers)
        {
            p->list.rows.push_back ({ l.title, l.detail });
            auto* b = p->buttons.add (new juce::TextButton (T ("Abrir")));
            const auto cmd = l.command;
            b->onClick = [this, cmd] { if (ctx.runCommand) ctx.runCommand (cmd); };
            p->list.addAndMakeVisible (b);
        }
        return p;
    }
    void buildLaunchers (LauncherList& list, const Section& sec)
    {
        list.rows.clear();
        for (const auto& l : sec.launchers)
        {
            list.rows.push_back ({ l.title, l.detail });
            auto* b = launcherButtons.add (new juce::TextButton (T ("Abrir")));
            const auto cmd = l.command;
            b->onClick = [this, cmd] { if (ctx.runCommand) ctx.runCommand (cmd); };
            list.addAndMakeVisible (b);
        }
    }
    static void layoutList (LauncherList& list, juce::OwnedArray<juce::TextButton>& buttons, int w)
    {
        list.setSize (juce::jmax (100, w), (int) list.rows.size() * 58);
        for (int i = 0; i < buttons.size(); ++i) buttons[i]->setBounds (list.getWidth() - 170, i * 58 + 14, 150, 30);
    }

    // ---- buscador ----
    void textEditorTextChanged (juce::TextEditor&) override
    {
        const auto q = CommandPalette::fold (search.getText());
        const auto words = juce::StringArray::fromTokens (q, " ", "");
        if (words.isEmpty()) { select (current, 0); return; }
        resultList.rows.clear();
        resultButtons.clear();
        for (const auto& e : index)
        {
            if (! CommandPalette::matches (e.title + " " + e.words + " " + sections[(size_t) e.section].title, words)) continue;
            resultList.rows.push_back ({ e.title, sections[(size_t) e.section].title + (e.page >= 0 && e.page < (int) sections[(size_t) e.section].pages.size()
                                                     ? T ("  ›  ") + sections[(size_t) e.section].pages[(size_t) e.page].first : T ("  ›  acceso directo")) });
            auto* b = resultButtons.add (new juce::TextButton (e.page >= 0 ? T ("Ir") : T ("Abrir")));
            const auto ent = e;
            b->onClick = [this, ent]
            {
                if (ent.page >= 0) { search.clear (); select (ent.section, ent.page); return; }
                for (const auto& l : sections[(size_t) ent.section].launchers)
                    if (l.title == ent.title && ctx.runCommand) ctx.runCommand (l.command);
            };
            resultList.addAndMakeVisible (b);
            if (resultList.rows.size() >= 40) break;
        }
        if (resultList.rows.empty()) resultList.rows.push_back ({ T ("Nada con ese nombre aquí"), T ("Prueba con Ctrl+K en la ventana principal: busca en todas las acciones de TornaDJ") });
        showResults (true);
        resized(); repaint();
    }
    void textEditorReturnKeyPressed (juce::TextEditor&) override { if (resultButtons.size() > 0) resultButtons[0]->triggerClick(); }
    void showResults (bool on)
    {
        resultsVisible = on;
        results.setVisible (on);
        if (tabs != nullptr) tabs->setVisible (! on);
        launcherView.setVisible (! on && tabs == nullptr);
    }

    AppContext& ctx;
    std::vector<Section> sections;
    std::vector<IndexEntry> index;
    int current = 0;
    bool resultsVisible = false;
    SearchBox search;
    juce::OwnedArray<juce::TextButton> sectionButtons, launcherButtons, resultButtons;
    std::unique_ptr<juce::TabbedComponent> tabs;
    juce::Viewport launcherView, results;
    LauncherList launcherList, resultList;
    juce::Rectangle<int> side, head;
};
} // namespace

namespace
{
/** Ventana normal (no un diálogo): se puede maximizar, minimizar y redimensionar, y no bloquea el resto. */
class SettingsWindowImpl : public juce::DocumentWindow
{
public:
    SettingsWindowImpl (AppContext& ctx, int tab)
        : juce::DocumentWindow (T ("Ajustes de TornaDJ"), colours::panel, juce::DocumentWindow::allButtons)
    {
        setUsingNativeTitleBar (true);
        setContentOwned (new SettingsContent (ctx, tab), true);
        setResizable (true, false);
        setResizeLimits (760, 520, 8000, 8000);
    }
    void closeButtonPressed() override { juce::MessageManager::callAsync ([] { instance().reset(); }); }
    bool keyPressed (const juce::KeyPress& k) override
    {
        if (k == juce::KeyPress::escapeKey) { closeButtonPressed(); return true; }
        return juce::DocumentWindow::keyPressed (k);
    }
    static std::unique_ptr<SettingsWindowImpl>& instance() { static std::unique_ptr<SettingsWindowImpl> w; return w; }
};
}

void showSettingsWindow (AppContext& ctx, juce::Component* parent, int initialTab)
{
    auto& w = SettingsWindowImpl::instance();
    if (w != nullptr)
    {
        if (auto* c = dynamic_cast<SettingsContent*> (windowContent (*w)); c != nullptr && initialTab >= 0)
            c->selectOld (initialTab);
        w->setMinimised (false);
        w->toFront (true);
        return;
    }
    w = std::make_unique<SettingsWindowImpl> (ctx, initialTab);
    if (parent != nullptr) w->centreAroundComponent (parent, w->getWidth(), w->getHeight());
    else w->centreWithSize (w->getWidth(), w->getHeight());
    setupToolWindow (*w);
    w->setVisible (true);
    w->toFront (true);
}

void showSettingsAt (AppContext& ctx, juce::Component* parent, int section, int page)
{
    showSettingsWindow (ctx, parent, -1);
    if (auto& w = SettingsWindowImpl::instance(); w != nullptr)
        if (auto* c = dynamic_cast<SettingsContent*> (windowContent (*w))) c->openAt (section, page);
}

void closeSettingsWindow() { SettingsWindowImpl::instance().reset(); }

std::vector<std::pair<juce::String, juce::String>> settingsLauncherCommands (AppContext& ctx)
{
    SettingsContent c (ctx, 0);
    return c.launcherCommands();
}
} // namespace torna
