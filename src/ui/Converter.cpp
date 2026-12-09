// TornaDJ — convertidor de audio: pasa canciones a MP3, FLAC, WAV, OGG o M4A en otra carpeta, con sus etiquetas
// y, si se quiere, con el volumen igualado. Los originales no se tocan. Usa FFmpeg.
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "MainComponent.h"
#include "../engine/FFmpeg.h"

namespace torna
{
namespace
{
struct Format { const char* name; const char* ext; const char* args; bool cover; };
const Format kFormats[] = {
    { "MP3 320 kbps (la mejor calidad en MP3)",          "mp3",  "-c:a libmp3lame -b:a 320k -id3v2_version 3", true },
    { "MP3 192 kbps (más pequeño; coche, celular)",       "mp3",  "-c:a libmp3lame -b:a 192k -id3v2_version 3", true },
    { "FLAC (sin pérdida, comprimido)",                   "flac", "-c:a flac -compression_level 5",            true },
    { "WAV 16 bits, 44,1 kHz (calidad de CD)",            "wav",  "-c:a pcm_s16le -ar 44100",                  false },
    { "WAV 24 bits (estudio)",                            "wav",  "-c:a pcm_s24le",                            false },
    { "M4A / AAC 256 kbps (Apple, celulares)",            "m4a",  "-c:a aac -b:a 256k",                        true },
    { "OGG Vorbis (libre, buena calidad)",                "ogg",  "-c:a libvorbis -q:a 6",                     false },
};
constexpr int kNumFormats = (int) (sizeof (kFormats) / sizeof (kFormats[0]));

bool isVideo (const juce::File& f) { return f.hasFileExtension ("mp4;mkv;webm;avi;mov;m4v;mpg;mpeg;wmv;flv;vob"); }

class ConverterContent : public juce::Component, private juce::Timer
{
public:
    ConverterContent (AppContext& c, const juce::StringArray& initial) : ctx (c)
    {
        auto* s = ctx.props.getUserSettings();
        for (int i = 0; i < kNumFormats; ++i) format.addItem (T (kFormats[i].name), i + 1);
        format.setSelectedId (juce::jlimit (1, kNumFormats, s->getIntValue ("convFormat", 1)), juce::dontSendNotification);
        format.onChange = [this] { ctx.props.getUserSettings()->setValue ("convFormat", format.getSelectedId()); repaint(); };
        addAndMakeVisible (format);
        loud.setButtonText (T ("Igualar el volumen de todas (-14 LUFS, como Spotify y YouTube)"));
        loud.setToggleState (s->getBoolValue ("convLoud", false), juce::dontSendNotification);
        loud.onClick = [this] { ctx.props.getUserSettings()->setValue ("convLoud", loud.getToggleState()); };
        addAndMakeVisible (loud);
        addLib.setButtonText (T ("+ De mi biblioteca…"));
        addLib.onClick = [this] { juce::Component::SafePointer<ConverterContent> safe (this); pickLibrarySong (ctx, addLib, [safe] (const juce::String& p) { if (safe != nullptr) safe->addFiles ({ p }); }, false); };
        addFile.setButtonText (T ("+ Archivos…"));
        addFile.onClick = [this] { chooseFiles(); };
        clearBtn.setButtonText (T ("Vaciar la lista"));
        clearBtn.onClick = [this] { if (! running) { files.clear(); repaint(); } };
        folderBtn.setButtonText (T ("Carpeta de destino…"));
        folderBtn.onClick = [this] { chooseFolder(); };
        goBtn.setButtonText (T ("Convertir"));
        setAccent (goBtn, colours::loop);
        goBtn.onClick = [this] { running ? cancel() : start(); };
        for (auto* b : { &addLib, &addFile, &clearBtn, &folderBtn, &goBtn }) addAndMakeVisible (b);
        dest = juce::File (s->getValue ("convFolder", juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("TornaDJ convertidas").getFullPathName()));
        addFiles (initial);
        setSize (720, 470);
        startTimerHz (4);
        if (juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_CONVERT", {}).isNotEmpty())   // prueba automática
        {
            juce::Component::SafePointer<ConverterContent> safe (this);
            juce::Timer::callAfterDelay (500, [safe] { if (safe != nullptr) safe->start(); });
        }
    }
    ~ConverterContent() override { cancelFlag->store (true); }

    void addFiles (const juce::StringArray& more)
    {
        if (running) return;
        for (const auto& f : more) if (juce::File (f).existsAsFile()) files.addIfNotAlreadyThere (f);
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        g.setColour (colours::text.withAlpha (0.85f));
        g.setFont (uiFont (13.0f));
        g.drawFittedText (T ("Crea copias en otro formato, en la carpeta que elijas. Los originales no se tocan y las etiquetas (título, artista, género…) "
                             "se copian. También saca el audio de los vídeos musicales."), 20, 12, getWidth() - 40, 36, juce::Justification::topLeft, 2, 1.0f);
        g.setFont (uiFont (12.5f, true));
        g.setColour (colours::loop);
        g.drawText (T ("1 · Canciones a convertir: ") + juce::String (files.size()), 20, 56, 400, 18, juce::Justification::centredLeft);
        g.drawText (T ("2 · Formato"), 20, 236, 300, 18, juce::Justification::centredLeft);
        g.drawText (T ("3 · Dónde se guardan"), 20, 324, 300, 18, juce::Justification::centredLeft);
        // la lista (las primeras)
        auto box = juce::Rectangle<int> (20, 110, getWidth() - 40, 116);
        g.setColour (colours::well); g.fillRoundedRectangle (box.toFloat(), 4.0f);
        g.setFont (uiFont (12.0f));
        g.setColour (files.isEmpty() ? colours::dim : colours::text);
        if (files.isEmpty()) g.drawText (T ("Vacía: añade canciones de tu biblioteca o archivos. También: clic derecho en la biblioteca › Convertir a otro formato."), box.reduced (8), juce::Justification::centred, true);
        else
        {
            juce::StringArray names;
            for (int i = 0; i < files.size() && i < 7; ++i) names.add (juce::File (files[i]).getFileName());
            if (files.size() > 7) names.add (T ("… y ") + juce::String (files.size() - 7) + T (" más"));
            g.drawFittedText (names.joinIntoString ("\n"), box.reduced (8, 4), juce::Justification::topLeft, 8, 1.0f);
        }
        g.setColour (colours::text);
        g.setFont (uiFont (12.5f));
        g.drawText (dest.getFullPathName(), folderBtn.getRight() + 10, folderBtn.getY(), getWidth() - folderBtn.getRight() - 30, folderBtn.getHeight(), juce::Justification::centredLeft, true);
        g.setColour (failed > 0 ? colours::cue : colours::dim);
        g.drawFittedText (statusText, 20, getHeight() - 76, getWidth() - 40, 32, juce::Justification::topLeft, 2, 1.0f);
        if (! ffmpeg::available())
        {
            g.setColour (colours::cue);
            g.drawFittedText (T ("Falta FFmpeg, que hace la conversión: instálalo en AJUSTES ▾ › Componentes y actualizaciones (es gratis)."), 20, getHeight() - 100, getWidth() - 40, 20, juce::Justification::topLeft, 1);
        }
    }

    void resized() override
    {
        addLib.setBounds (20, 78, 170, 26);
        addFile.setBounds (196, 78, 120, 26);
        clearBtn.setBounds (322, 78, 130, 26);
        format.setBounds (20, 258, getWidth() - 40, 26);
        loud.setBounds (20, 290, getWidth() - 40, 26);
        folderBtn.setBounds (20, 346, 170, 28);
        goBtn.setBounds (getWidth() - 180, getHeight() - 40, 160, 32);
    }

private:
    void timerCallback() override
    {
        if (! running) return;
        const auto t = juce::String (done->load()) + " / " + juce::String (files.size());
        statusText = T ("Convirtiendo… ") + t + T ("  (puedes seguir mezclando; va más despacio mientras suena música)");
        repaint();
    }

    void chooseFiles()
    {
        chooser = std::make_unique<juce::FileChooser> (T ("Canciones a convertir"), juce::File::getSpecialLocation (juce::File::userMusicDirectory));
        juce::Component::SafePointer<ConverterContent> safe (this);
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::canSelectMultipleItems,
            [safe] (const juce::FileChooser& fc)
            {
                if (safe == nullptr) return;
                juce::StringArray a;
                for (const auto& f : fc.getResults()) a.add (f.getFullPathName());
                safe->addFiles (a);
            });
    }
    void chooseFolder()
    {
        chooser = std::make_unique<juce::FileChooser> (T ("¿Dónde guardo las copias?"), dest.isDirectory() ? dest : dest.getParentDirectory());
        juce::Component::SafePointer<ConverterContent> safe (this);
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories, [safe] (const juce::FileChooser& fc)
        {
            if (safe == nullptr || ! fc.getResult().isDirectory()) return;
            safe->dest = fc.getResult();
            safe->ctx.props.getUserSettings()->setValue ("convFolder", safe->dest.getFullPathName());
            safe->repaint();
        });
    }

    void cancel() { cancelFlag->store (true); statusText = T ("Cancelando…"); repaint(); }

    void start()
    {
        if (files.isEmpty()) { statusText = T ("Primero añade canciones (paso 1)."); repaint(); return; }
        if (! ffmpeg::available()) { statusText = T ("Falta FFmpeg: instálalo en AJUSTES ▾ › Componentes y actualizaciones."); failed = 1; repaint(); return; }
        if (! dest.createDirectory()) { statusText = T ("No se pudo crear la carpeta de destino: ") + dest.getFullPathName(); failed = 1; repaint(); return; }
        const auto fmt = kFormats[format.getSelectedId() - 1];
        const bool loudOn = loud.getToggleState();
        const auto list = files;
        const auto to = dest;
        running = true; failed = 0;
        done->store (0);
        cancelFlag = std::make_shared<std::atomic<bool>> (false);
        goBtn.setButtonText (T ("Cancelar"));
        auto cancelF = cancelFlag;
        auto doneN = done;
        const int task = ctx.tasks.begin (T ("Convertir ") + juce::String (list.size()) + T (" canciones a ") + juce::String (fmt.ext).toUpperCase(),
                                          [cancelF] { cancelF->store (true); });
        juce::Component::SafePointer<ConverterContent> safe (this);
        AppContext* c = &ctx;
        launchBackground ([safe, c, task, list, to, fmt, loudOn, cancelF, doneN]
        {
            int bad = 0; juce::String lastErr;
            juce::StringArray made;
            for (int i = 0; i < list.size() && ! cancelF->load(); ++i)
            {
                const juce::File src (list[i]);
                c->tasks.progress (task, (float) i / (float) list.size(), juce::String (i + 1) + "/" + juce::String (list.size()) + "  " + src.getFileName());
                auto out = to.getChildFile (src.getFileNameWithoutExtension() + "." + fmt.ext);
                for (int k = 2; out.exists() || out == src; ++k)
                    out = to.getChildFile (src.getFileNameWithoutExtension() + " (" + juce::String (k) + ")." + fmt.ext);
                juce::StringArray args { ffmpeg::tool ("ffmpeg").getFullPathName(), "-nostdin", "-v", "error", "-y", "-i", src.getFullPathName(),
                                         "-map_metadata", "0", "-map", "0:a:0" };
                // la carátula se copia si el formato la admite (nunca el vídeo de un vídeo musical)
                if (fmt.cover && ! isVideo (src)) args.addArray ({ "-map", "0:v?", "-c:v", "copy", "-disposition:v", "attached_pic" });
                else args.add ("-vn");
                args.addTokens (fmt.args, " ", {});
                if (loudOn)
                {
                    args.addArray ({ "-af", "loudnorm=I=-14:TP=-1:LRA=11" });
                    if (! juce::String (fmt.args).contains ("-ar ")) args.addArray ({ "-ar", "44100" });   // loudnorm sube la frecuencia a 192 kHz si no
                }
                args.add (out.getFullPathName());
                // sin leer su salida: si otro programa heredó la tubería, leer esperaba para siempre
                juce::ChildProcess p;
                bool ok = p.start (args, 0);
                if (ok)
                {
                    while (p.isRunning())
                    {
                        if (cancelF->load()) { p.kill(); ok = false; break; }
                        juce::Thread::sleep (50);
                    }
                    ok = ok && p.getExitCode() == 0 && out.getSize() > 0;
                }
                if (! ok)
                {
                    out.deleteFile();
                    if (! cancelF->load()) { ++bad; lastErr = src.getFileName() + ": " + T ("FFmpeg no pudo convertirlo (¿archivo dañado o protegido?)"); }
                }
                else made.add (out.getFullPathName());
                doneN->store (i + 1);
            }
            const bool cancelled = cancelF->load();
            juce::MessageManager::callAsync ([safe, c, task, made, bad, lastErr, cancelled, to]
            {
                const auto msg = (cancelled ? T ("Cancelado. ") : juce::String()) + juce::String (made.size()) + T (" convertidas en ") + to.getFullPathName()
                                 + (bad > 0 ? T (" · ") + juce::String (bad) + T (" no se pudieron (") + lastErr + ")" : juce::String());
                c->tasks.end (task, msg, bad > 0);
                if (c->notify) c->notify (msg);
                if (! made.isEmpty()) juce::File (made[0]).revealToUser();
                if (safe == nullptr) return;
                safe->running = false; safe->failed = bad;
                safe->statusText = msg;
                safe->goBtn.setButtonText (T ("Convertir"));
                safe->repaint();
            });
        }, 4);
    }

    AppContext& ctx;
    juce::StringArray files;
    juce::File dest;
    juce::ComboBox format;
    juce::ToggleButton loud;
    juce::TextButton addLib, addFile, clearBtn, folderBtn, goBtn;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::String statusText;
    bool running = false;
    int failed = 0;
    std::shared_ptr<std::atomic<bool>> cancelFlag = std::make_shared<std::atomic<bool>> (false);
    std::shared_ptr<std::atomic<int>> done = std::make_shared<std::atomic<int>> (0);
};

class ConverterWindow : public juce::DocumentWindow
{
public:
    ConverterWindow (AppContext& c, const juce::StringArray& files, std::function<void()> onClose)
        : juce::DocumentWindow (T ("Convertidor de audio"), colours::panel, juce::DocumentWindow::allButtons), closed (std::move (onClose))
    {
        setUsingNativeTitleBar (false);
        content = new ConverterContent (c, files);
        setContentOwned (content, true);
        setResizable (true, false);
        setResizeLimits (620, 440, 1600, 1000);
        setupToolWindow (*this);
    }
    void closeButtonPressed() override { if (closed) juce::MessageManager::callAsync (closed); }
    ConverterContent* content = nullptr;
    std::function<void()> closed;
};
} // namespace

void MainComponent::showConverter (const juce::StringArray& files)
{
    if (auto* w = dynamic_cast<ConverterWindow*> (converterWindow.get()))
    {
        w->content->addFiles (files);
        w->setVisible (true); w->toFront (true);
        return;
    }
    juce::Component::SafePointer<MainComponent> safe (this);
    converterWindow = std::make_unique<ConverterWindow> (ctx, files, [safe] { if (safe != nullptr) safe->converterWindow.reset(); });
    converterWindow->centreAroundComponent (this, converterWindow->getWidth(), converterWindow->getHeight());
    converterWindow->setVisible (true);
}
} // namespace torna
