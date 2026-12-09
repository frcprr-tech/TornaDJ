#include <csignal>
#include "engine/Platform.h"
#ifndef _WIN32
 #include <unistd.h>
#endif
#include <thread>
#include "ui/MainComponent.h"
#include "ui/PluginHost.h"
#include "party/QrCode.h"
#include "ui/TornaLookAndFeel.h"
#include "ui/Theme.h"
#include "ui/Fullscreen.h"
#include "ui/SettingsWindow.h"
#include "ui/Translations.h"
#include "engine/Components.h"
#include "midi/MidiMapper.h"
#include "library/Library.h"
#include "BinaryData.h"

namespace torna
{
/** Sin tarjeta de sonido (o con --null-audio): el motor sigue funcionando en silencio y a tiempo real. */
class SilentAudioThread : public juce::Thread
{
public:
    SilentAudioThread (AudioEngine& e, juce::AudioDeviceManager& d) : juce::Thread ("TornaDJ audio silencioso"), engine (e), devices (d) {}
    void run() override
    {
        constexpr int block = 512;
        constexpr double sr = 48000.0;
        engine.prepareOffline (sr, block);
        juce::AudioBuffer<float> buf (2, block);
        double next = juce::Time::getMillisecondCounterHiRes();
        // solo para pruebas: TORNADJ_DEMO_SPEED=4 procesa el audio 4 veces más rápido que el tiempo real
        const double speed = juce::jlimit (1.0, 50.0, juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_SPEED", "1").getDoubleValue());
        while (! threadShouldExit())
        {
            auto* dev = devices.getCurrentAudioDevice();
            if (dev == nullptr || ! dev->isPlaying())   // nunca a la vez que una tarjeta real
                engine.renderOffline (buf.getArrayOfWritePointers(), 2, block);
            next += 1000.0 * block / sr / speed;
            const double wait = next - juce::Time::getMillisecondCounterHiRes();
            if (wait > 0) juce::Thread::sleep ((int) wait);
        }
    }
private:
    AudioEngine& engine;
    juce::AudioDeviceManager& devices;
};

class MainWindow : public juce::DocumentWindow
{
public:
    MainWindow (juce::Component* content, juce::PropertiesFile& settings)
        : juce::DocumentWindow ("TornaDJ", colours::bg, juce::DocumentWindow::allButtons), props (settings)
    {
        // barra de ventana integrada en la interfaz (opción en Ajustes para volver a la del sistema)
        const bool native = props.getBoolValue ("nativeTitleBar", false);
        setUsingNativeTitleBar (native);
        if (! native) setTitleBarHeight (0);
        setIcon (juce::ImageCache::getFromMemory (BinaryData::icon256_png, BinaryData::icon256_pngSize));
        setContentOwned (content, true);
        setResizable (true, false);
        setResizeLimits (1180, 720, 10000, 10000);
        const auto saved = props.getValue ("window");
        if (saved.isEmpty() || ! restoreWindowStateFromString (saved))
        {
            const auto area = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay() != nullptr
                                  ? juce::Desktop::getInstance().getDisplays().getPrimaryDisplay()->userArea
                                  : juce::Rectangle<int> (0, 0, 1440, 900);
            centreWithSize (juce::jmin (1600, area.getWidth() - 40), juce::jmin (960, area.getHeight() - 40));
        }
        setVisible (true);
    }
    ~MainWindow() override { props.setValue ("window", getWindowStateAsString()); }
    void closeButtonPressed() override { juce::JUCEApplication::getInstance()->systemRequestedQuit(); }
private:
    juce::PropertiesFile& props;
};
} // namespace torna

class TornaApplication : public juce::JUCEApplication,
                         private juce::ChangeListener
{
public:
    const juce::String getApplicationName() override    { return "TornaDJ"; }
    const juce::String getApplicationVersion() override { return TORNADJ_VERSION; }
    bool moreThanOneInstanceAllowed() override          { return false; }

    void initialise (const juce::String& commandLine) override
    {
        using namespace torna;
        installSpanishTranslations();
        platform::prepareChildEnvironment();
        juce::LookAndFeel::setDefaultLookAndFeel (&lnf);

        juce::PropertiesFile::Options o;
        o.applicationName = "TornaDJ";
        o.filenameSuffix = ".settings";
       #if JUCE_LINUX || JUCE_BSD
        o.folderName = ".config/TornaDJ";   // estándar XDG: ~/.config/TornaDJ
       #else
        o.folderName = "TornaDJ";
       #endif
        o.osxLibrarySubFolder = "Application Support";
       #if JUCE_WINDOWS
        // en Windows, guardar los ajustes (con su vaciado al disco) llegaba a congelar la ventana 2 s: se guardan
        // en segundo plano cada pocos segundos (ver settingsSaver) y, al cerrar, como siempre
        o.millisecondsBeforeSaving = -1;
       #endif
        props.setStorageParameters (o);
       #if JUCE_WINDOWS
        settingsSaver.props = &props;
        settingsSaver.startTimer (4000);
       #endif

        library = std::make_unique<Library>();
        engine = std::make_unique<AudioEngine>();
        midi = std::make_unique<MidiMapper> (*engine);

        const auto args = juce::StringArray::fromTokens (commandLine, true);
        // modo consola: tornadj --instalar-demucs | --actualizar-demucs | --desinstalar-demucs | --componentes
        for (auto [flag, task] : { std::pair<const char*, components::Installer::Task> { "--instalar-demucs", components::Installer::Task::InstallDemucs },
                                   { "--actualizar-demucs", components::Installer::Task::UpdateDemucs },
                                   { "--desinstalar-demucs", components::Installer::Task::RemoveDemucs } })
            if (args.contains (flag))
            {
                consoleOnly = true;
                components::sharedInstaller().start (task,
                    [] (const juce::String& l) { std::cout << l << std::endl; },
                    [this] (bool ok, const juce::String& s) { std::cout << "\n" << s << std::endl; setApplicationReturnValue (ok ? 0 : 1); quit(); });
                return;
            }
        if (args.contains ("--restablecer") || args.contains ("--recuperar-configuracion"))
        {
            consoleOnly = true;
            const bool undo = args.contains ("--recuperar-configuracion");
            const bool ok = undo ? undoRestoreSettings (props) : restoreDefaultSettings (props);
            std::cout << (ok ? (undo ? juce::String::fromUTF8 ("Configuración anterior recuperada.") : juce::String::fromUTF8 ("Configuración restaurada. Tu biblioteca, listas, historial y grabaciones no se han tocado."))
                             : juce::String::fromUTF8 ("No se pudo completar la operación.")) << std::endl;
            juce::MessageManager::callAsync ([this] { quit(); });
            return;
        }
        if (args.contains ("--qr") && args.size() > args.indexOf ("--qr") + 2)
        {
            // prueba del generador de códigos QR: --qr "texto" salida.png
            consoleOnly = true;
            const int i = args.indexOf ("--qr");
            auto img = torna::qr::toImage (torna::qr::encode (args[i + 1].unquoted()), 8);
            juce::File out (args[i + 2].unquoted());
            out.deleteFile();
            juce::FileOutputStream os (out);
            if (img.isValid()) juce::PNGImageFormat().writeImageToStream (img, os);
            juce::MessageManager::callAsync ([this] { quit(); });
            return;
        }
        if (args.contains ("--probar-plugins"))
        {
            // prueba del anfitrión de plugins: busca los instalados (LV2_PATH / LADSPA_PATH / VST3) y pasa
            // un tono por cada efecto en el plato A, midiendo cuánto cambia el nivel
            consoleOnly = true;
            engine->prepareOffline (48000.0, 512);
            pluginTest = std::make_unique<torna::PluginHost> (*engine, props);
            pluginTest->scan ({}, [this] (int found)
            {
                std::cout << "plugins encontrados: " << found << std::endl;
                torna::TrackData::Ptr t = new torna::TrackData();
                t->sampleRate = 48000; t->numSamples = 48000 * 20; t->audio.setSize (2, (int) t->numSamples);
                for (int i = 0; i < (int) t->numSamples; ++i) { const float v = 0.25f * std::sin (2.0f * 3.14159265f * 440.0f * (float) i / 48000.0f); t->audio.setSample (0, i, v); t->audio.setSample (1, i, v); }
                engine->loadTrack (0, t);
                engine->global().crossfader.store (0.0f);
                engine->send (torna::CmdType::Play, 0);
                juce::AudioBuffer<float> out (2, 512);
                auto level = [&] { float pk = 0; for (int b = 0; b < 60; ++b) { engine->renderOffline (out.getArrayOfWritePointers(), 2, 512); if (b > 20) pk = std::max (pk, out.getMagnitude (0, 0, 512)); } return pk; };
                const float dry = level();
                for (auto& d : pluginTest->known.getTypes())
                {
                    juce::String err;
                    if (! pluginTest->insert (0, d, err)) { std::cout << "  " << d.pluginFormatName << " «" << d.name << "»: no se pudo cargar (" << err << ")" << std::endl; continue; }
                    const float wet = level();
                    std::cout << "  " << d.pluginFormatName << " «" << d.name << "»: nivel " << juce::String (wet / juce::jmax (1.0e-6f, dry), 3) << " del original" << std::endl;
                    pluginTest->remove (0);
                }
                pluginTest.reset();
                quit();
            });
            return;
        }
        if (args.contains ("--componentes"))
        {
            consoleOnly = true;
            std::cout << "FFmpeg: " << (components::ffmpegVersion().isEmpty() ? juce::String ("no instalado") : components::ffmpegVersion()) << "\n"
                      << "Demucs: " << (components::demucsVersion().isEmpty() ? juce::String ("no instalado") : components::demucsVersion()) << "\n"
                      << "Gestor de paquetes: " << components::packageManager() << std::endl;
            juce::MessageManager::callAsync ([this] { quit(); });
            return;
        }
        const bool silent = args.contains ("--null-audio");
        if (! silent)
        {
            auto saved = props.getUserSettings()->getXmlValue ("audioDevice");
            const auto err = devices.initialise (0, 2, saved.get(), true);
            if (err.isNotEmpty()) DBG ("Audio: " << err);
            if (saved == nullptr)
            {
                // primera vez: búfer de 1024 muestras (≈21 ms). Es el valor seguro en portátiles y con PipeWire:
                // con búferes pequeños, cualquier pico de trabajo del sistema entrecorta el sonido.
                auto setup = devices.getAudioDeviceSetup();
                if (auto* dev = devices.getCurrentAudioDevice(); dev != nullptr && dev->getAvailableBufferSizes().contains (1024))
                {
                    setup.bufferSize = 1024;
                    devices.setAudioDeviceSetup (setup, true);
                }
            }
            if (saved == nullptr)
            {
                // primera vez: búfer de 1024 muestras (≈21 ms). Suena estable incluso con el ordenador ocupado;
                // quien quiera menos latencia puede bajarlo en Ajustes → Audio
                auto setup = devices.getAudioDeviceSetup();
                setup.bufferSize = 1024;
                devices.setAudioDeviceSetup (setup, true);
            }
            devices.addAudioCallback (engine.get());
            devices.addMidiInputDeviceCallback ({}, midi.get());
            devices.addChangeListener (this);
        }
        if (silent || devices.getCurrentAudioDevice() == nullptr)
        {
            silentThread = std::make_unique<SilentAudioThread> (*engine, devices);
            silentThread->startThread (juce::Thread::Priority::high);
        }

        {
            // solo tema oscuro
            colours::applyPalette (false);
            lnf.refreshColours();
        }
        auto* content = new MainComponent (*engine, *library, devices, props, *midi);
        mainComponent = content;
        AppContext tmp { *engine, *library, devices, props, *midi, {}, {}, {}, {} };
        applySavedSettings (tmp);
        window = std::make_unique<MainWindow> (content, *props.getUserSettings());
        content->grabKeyboardFocus();

        // modo demostración: --demo archivoA archivoB --screenshot captura.png
        const int demo = args.indexOf ("--demo");
        const int shot = args.indexOf ("--screenshot");
        if (demo >= 0 && shot >= 0 && shot + 1 < args.size())
        {
            juce::StringArray files;
            for (int i = demo + 1; i < args.size() && ! args[i].startsWith ("--"); ++i) files.add (args[i].unquoted());
            content->runDemo (files, juce::File (args[shot + 1].unquoted()));
        }
        else
        {
            // arranca a pantalla completa, como si se hubiera pulsado F11 (F11 o Esc para salir)
            juce::Component::SafePointer<juce::DocumentWindow> w (window.get());
            juce::Timer::callAfterDelay (250, [w] { if (w != nullptr && ! isTrueFullScreen (*w)) setTrueFullScreen (*w, true); });
            // archivos abiertos con "Abrir con TornaDJ"
            int deck = 0;
            for (const auto& a : args)
                if (! a.startsWith ("--") && juce::File (a.unquoted()).existsAsFile() && deck < 2)
                    content->loadFile (deck++, juce::File (a.unquoted()));
        }
    }

    /** Mata los procesos que TornaDJ lanzó (FFmpeg, Demucs, Whisper, Piper…) para que no queden huérfanos. */
    static void killChildren()
    {
       #if JUCE_LINUX
        const auto me = juce::String (torna::platform::processId());
        for (const auto& it : juce::RangedDirectoryIterator (juce::File ("/proc"), false, "*", juce::File::findDirectories))
        {
            const auto name = it.getFile().getFileName();
            if (! name.containsOnly ("0123456789")) continue;
            const auto st = juce::File ("/proc/" + name + "/stat").loadFileAsString();
            const auto f = juce::StringArray::fromTokens (st.fromLastOccurrenceOf (")", false, false), " ", "");
            if (f.size() > 2 && f[2] == me) ::kill (name.getIntValue(), SIGTERM);
        }
       #endif
    }

    void shutdown() override
    {
        // Lo importante se guarda primero; si después algo tarda en cerrarse (un análisis largo, Demucs…),
        // un vigilante termina el programa a los 4 s: cerrar TornaDJ nunca debe hacerse eterno.
        if (mainComponent != nullptr && ! consoleOnly)
        {
            mainComponent->prepareForQuit();
            props.saveIfNeeded();
            std::thread ([this]
            {
                std::this_thread::sleep_for (std::chrono::seconds (4));
                if (juce::SystemStats::getEnvironmentVariable ("TORNADJ_SHUTDOWN_LOG", {}).isNotEmpty())
                    std::cout << "cierre: el vigilante terminó el programa" << std::endl;
                killChildren();
                std::_Exit (0);
            }).detach();
        }
        pluginTest.reset();
        torna::components::shutdown();
        if (consoleOnly) return;   // modo consola: no se toca la configuración
        if (engine == nullptr)
        {
            // TornaDJ ya estaba abierto: esta segunda copia solo le pasó los archivos y se cierra
            // (antes se cerraba con «Violación de segmento» porque aquí no se había creado nada)
            std::cout << juce::String::fromUTF8 ("TornaDJ ya está abierto: se ha traído su ventana al frente.\n"
                                                 "Para arrancarlo con opciones (por ejemplo TORNADJ_AUTOMIX_LOG=1), ciérralo primero.").toStdString() << std::endl;
            return;
        }
        const bool tlog = juce::SystemStats::getEnvironmentVariable ("TORNADJ_SHUTDOWN_LOG", {}).isNotEmpty();
        double tl = juce::Time::getMillisecondCounterHiRes();
        auto mark = [&] (const char* what) { const double now = juce::Time::getMillisecondCounterHiRes(); if (tlog && now - tl > 20) std::cout << "cierre: " << what << " " << (int) (now - tl) << " ms" << std::endl; tl = now; };
        saveDeviceState();
        mark ("saveDeviceState();");
        props.getUserSettings()->setValue ("keylock0", engine->params (0).keylock.load());
        mark ("props.getUserSettings()->setValue (keyl");
        props.getUserSettings()->setValue ("keylock1", engine->params (1).keylock.load());
        mark ("props.getUserSettings()->setValue (keyl");
        devices.removeChangeListener (this);
        mark ("devices.removeChangeListener (this);");
        devices.removeMidiInputDeviceCallback ({}, midi.get());
        mark ("devices.removeMidiInputDeviceCallback ({");
        devices.removeAudioCallback (engine.get());
        mark ("devices.removeAudioCallback (engine.get(");
        devices.closeAudioDevice();
        mark ("devices.closeAudioDevice();");
        if (silentThread != nullptr) silentThread->stopThread (2000);
        mark ("if (silentThread != nullptr) silentThrea");
        torna::components::shutdown();
        mark ("torna::components::shutdown();");
        window.reset();
        mark ("window.reset();");
        midi.reset();
        mark ("midi.reset();");
        engine.reset();
        mark ("engine.reset();");
        library.reset();
        mark ("library.reset();");
        props.saveIfNeeded();
        mark ("props.saveIfNeeded();");
        juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    }

    void systemRequestedQuit() override
    {
        // modo bar: bloqueado con clave, no se cierra sin la clave
        if (mainComponent != nullptr && mainComponent->isLocked()) { mainComponent->notify (juce::String::fromUTF8 ("TornaDJ está bloqueado: escribe la clave para cerrarlo")); return; }
        // si suena música, se pregunta antes de cerrar (evita cerrar TornaDJ sin querer en mitad de una fiesta)
        if (mainComponent != nullptr && ! consoleOnly && engine != nullptr
            && (engine->state (0).playing.load() || engine->state (1).playing.load()))
        {
            if (quitDialogOpen) return;
            quitDialogOpen = true;
            juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::WarningIcon, juce::String::fromUTF8 ("La música está sonando"),
                juce::String::fromUTF8 ("Para cerrar TornaDJ primero hay que detener la reproducción.\n¿Detener la música y cerrar?"),
                juce::String::fromUTF8 ("Detener y cerrar"), juce::String::fromUTF8 ("Seguir sonando"), mainComponent,
                juce::ModalCallbackFunction::create ([this] (int r)
                {
                    quitDialogOpen = false;
                    if (r != 1) return;
                    mainComponent->stopEverything();
                    quit();
                }));
            return;
        }
        quit();
    }
    bool quitDialogOpen = false;

    void anotherInstanceStarted (const juce::String& commandLine) override
    {
        if (window != nullptr) window->toFront (true);
        int deck = 0;
        for (const auto& a : juce::StringArray::fromTokens (commandLine, true))
            if (juce::File (a.unquoted()).existsAsFile() && mainComponent != nullptr && deck < 2)
                mainComponent->loadFile (deck++, juce::File (a.unquoted()));
    }

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override
    {
        auto* dev = devices.getCurrentAudioDevice();
        // si la tarjeta se desconecta no se guarda nada: así, al volver, sigue siendo la preferida
        if (dev != nullptr) saveDeviceState();
        // si aparece una tarjeta de sonido, se deja de usar el reloj silencioso
        if (silentThread != nullptr && dev != nullptr) { silentThread->stopThread (2000); silentThread.reset(); }
        if (dev == nullptr && engine != nullptr && ! fallbackPending)
        {
            // la tarjeta USB se desconectó en mitad de la sesión: se pasa a la del equipo sin parar la música
            fallbackPending = true;
            juce::Timer::callAfterDelay (400, [this]
            {
                fallbackPending = false;
                if (devices.getCurrentAudioDevice() != nullptr) return;
                auto setup = devices.getAudioDeviceSetup();
                setup.outputDeviceName = {};   // la predeterminada del sistema
                setup.inputDeviceName = {};
                setup.bufferSize = juce::jmax (setup.bufferSize, 512);
                const auto err = devices.setAudioDeviceSetup (setup, true);
                const bool ok = err.isEmpty() && devices.getCurrentAudioDevice() != nullptr;
                if (! ok && silentThread == nullptr) { silentThread = std::make_unique<torna::SilentAudioThread> (*engine, devices); silentThread->startThread (juce::Thread::Priority::high); }
                if (mainComponent != nullptr)
                    mainComponent->notify (ok ? juce::String::fromUTF8 ("Se desconectó la tarjeta de sonido: la música sigue por ") + devices.getCurrentAudioDevice()->getName()
                                              : juce::String::fromUTF8 ("Se desconectó la tarjeta de sonido y no hay otra: conecta una y elígela en Ajustes → Audio"));
            });
        }
    }
    bool fallbackPending = false;
    void saveDeviceState()
    {
        if (auto xml = devices.createStateXml()) props.getUserSettings()->setValue ("audioDevice", xml.get());
        props.saveIfNeeded();
    }

    /** Guarda los ajustes en segundo plano cuando cambiaron (Windows). */
    struct SettingsSaver : juce::Timer
    {
        juce::ApplicationProperties* props = nullptr;
        std::atomic<bool> busy { false };
        void timerCallback() override
        {
            auto* f = props != nullptr ? props->getUserSettings() : nullptr;
            if (f == nullptr || ! f->needsToBeSaved() || busy.exchange (true)) return;
            torna::launchBackground ([this, f] { f->saveIfNeeded(); busy.store (false); });
        }
        ~SettingsSaver() override { stopTimer(); for (int i = 0; i < 300 && busy.load(); ++i) juce::Thread::sleep (10); }
    };
    torna::TornaLookAndFeel lnf;
    juce::ApplicationProperties props;
    SettingsSaver settingsSaver;   // después de props: se destruye antes y espera a que termine el guardado
    juce::AudioDeviceManager devices;
    std::unique_ptr<torna::Library> library;
    std::unique_ptr<torna::AudioEngine> engine;
    std::unique_ptr<torna::MidiMapper> midi;
    std::unique_ptr<torna::SilentAudioThread> silentThread;
    std::unique_ptr<torna::MainWindow> window;
    torna::MainComponent* mainComponent = nullptr;
    bool consoleOnly = false;
    std::unique_ptr<torna::PluginHost> pluginTest;
};

START_JUCE_APPLICATION (TornaApplication)
