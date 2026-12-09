// TornaDJ — IA libre
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "AiWindow.h"
#include "ai/AiTools.h"
#include "engine/Components.h"
#include "engine/StemSeparator.h"
#include "voice/VoiceEngine.h"
#include "net/Http.h"
#include "ai/SetPlanner.h"

namespace torna
{
class AiWindow::Content : public juce::Component, private juce::Timer
{
public:
    Content (AppContext& c, Hooks& h) : ctx (c), hooks (h)
    {
        auto* s = ctx.props.getUserSettings();
        // letras
        lyricsBtn.onClick = [this] { run (aitools::lyricsInstalled() ? components::Installer::Task::RemoveLyricsAi : components::Installer::Task::InstallLyricsAi); };
        lyricsModel.addItemList ({ T ("Rápido (base, ~150 MB)"), T ("Equilibrado (small, ~500 MB) — recomendado"), T ("Máxima calidad (medium, ~1,5 GB)") }, 1);
        const juce::StringArray models { "base", "small", "medium" };
        lyricsModel.setSelectedItemIndex (juce::jmax (0, models.indexOf (s->getValue ("whisperModel", "small"))), juce::dontSendNotification);
        lyricsModel.onChange = [this, models] { ctx.props.getUserSettings()->setValue ("whisperModel", models[lyricsModel.getSelectedItemIndex()]); };
        // voces
        // un solo clic: instala el motor de voces, descarga la voz elegida y la hace sonar (antes eran tres pasos)
        piperBtn.onClick = [this]
        {
            if (aitools::piperInstalled()) { run (components::Installer::Task::RemovePiper); return; }
            pendingTry = true;
            run (components::Installer::Task::InstallPiper);
        };
        for (auto& v : aitools::voices()) voice.addItem (v.name, voice.getNumItems() + 1);
        const auto cur = s->getValue ("piperVoice", "es_MX-claude-high");
        for (int i = 0; i < (int) aitools::voices().size(); ++i) if (aitools::voices()[(size_t) i].id == cur) voice.setSelectedItemIndex (i, juce::dontSendNotification);
        if (voice.getSelectedItemIndex() < 0) voice.setSelectedItemIndex (0, juce::dontSendNotification);
        voice.onChange = [this] { ctx.props.getUserSettings()->setValue ("piperVoice", voiceId()); update(); };
        useNatural.setButtonText (T ("Usar la voz natural en los saludos y cuñas (en vez de la robótica)"));
        useNatural.setToggleState (s->getBoolValue ("piperOn", true), juce::dontSendNotification);
        useNatural.onClick = [this] { ctx.props.getUserSettings()->setValue ("piperOn", useNatural.getToggleState()); };
        tryVoice.setButtonText (T ("Probar"));
        tryVoice.onClick = [this] { tryIt(); };
        // asistente
        ollamaBtn.onClick = [this]
        {
            if (! ollamaOk) { run (components::Installer::Task::InstallOllama); return; }
            components::sharedInstaller().ollamaModel = ctx.props.getUserSettings()->getValue ("ollamaModel", "qwen2.5:3b");
            run (components::Installer::Task::PullOllamaModel);
        };
        for (auto* x : std::initializer_list<juce::Component*> { &lyricsBtn, &lyricsModel, &piperBtn, &voice, &useNatural, &tryVoice, &ollamaBtn, &log })
            addAndMakeVisible (x);
        log.setMultiLine (true); log.setReadOnly (true);
        log.setColour (juce::TextEditor::backgroundColourId, colours::well);
        setSize (820, 620);
        checkOllama();
        update();
        startTimer (1000);
    }

    juce::String voiceId() const { const int i = voice.getSelectedItemIndex(); return i >= 0 ? aitools::voices()[(size_t) i].id : juce::String ("es_MX-claude-high"); }

    void run (components::Installer::Task t)
    {
        auto& inst = components::sharedInstaller();
        if (inst.isBusy()) { ctx.notify (T ("Ya hay una instalación en marcha")); return; }
        inst.voiceToDownload = voiceId();
        juce::Component::SafePointer<Content> safe (this);
        inst.start (t, [safe] (const juce::String& line) { if (safe != nullptr) safe->log.moveCaretToEnd(), safe->log.insertTextAtCaret (line + "\n"); },
                    [safe] (bool ok, const juce::String& summary)
                    {
                        if (safe == nullptr) return;
                        safe->log.moveCaretToEnd(); safe->log.insertTextAtCaret (T ("■ ") + summary + "\n\n");
                        safe->checkOllama(); safe->update();
                        // seguir solo con el paso siguiente (descargar la voz → probarla), sin pedir otro clic
                        if (safe->pendingTry && ok && aitools::piperInstalled())
                        {
                            if (! aitools::voiceInstalled (safe->voiceId())) { safe->ctx.notify (summary + T (" · Ahora se descarga la voz elegida…")); safe->run (components::Installer::Task::DownloadVoice); return; }
                            safe->pendingTry = false;
                            safe->ctx.notify (T ("Voz lista: suena una prueba"));
                            safe->tryIt();
                            return;
                        }
                        safe->pendingTry = false;
                        safe->ctx.notify (summary);
                    });
        update();
    }

    void tryIt()
    {
        const auto id = voiceId();
        if (! aitools::piperInstalled()) { pendingTry = true; run (components::Installer::Task::InstallPiper); return; }
        if (! aitools::voiceInstalled (id)) { pendingTry = true; run (components::Installer::Task::DownloadVoice); return; }
        juce::Component::SafePointer<Content> safe (this);
        launchBackground ([safe, id]
        {
            const auto out = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tornadj-prueba-voz.wav");
            juce::String err;
            const bool ok = aitools::speak (id, juce::String::fromUTF8 ("¡Buenas noches! Bienvenidos a la fiesta. Esta noche la música la pone TornaDJ."), out, err);
            juce::MessageManager::callAsync ([safe, ok, out, err]
            {
                if (safe == nullptr) return;
                if (ok && safe->hooks.preview) safe->hooks.preview (out); else safe->ctx.notify (T ("Voz: ") + err);
            });
        }, 5);
    }

    void checkOllama()
    {
        juce::Component::SafePointer<Content> safe (this);
        const auto url = ctx.props.getUserSettings()->getValue ("ollamaUrl", "http://127.0.0.1:11434");
        launchBackground ([safe, url]
        {
            const auto r = net::get (url + "/api/tags", {}, 4);
            juce::StringArray models;
            models = setplan::ollamaModelNames (r.json());   // ojo: la respuesta se guarda antes de recorrerla (antes se leía de una copia ya borrada y TornaDJ se cerraba)
            juce::MessageManager::callAsync ([safe, ok = r.ok(), models]
            {
                if (safe == nullptr) return;
                safe->ollamaOk = ok; safe->ollamaModels = models; safe->update();
            });
        }, 15);
    }

    void timerCallback() override { if (++ticks % 10 == 0) checkOllama(); update(); }

    void update()
    {
        const bool busy = components::sharedInstaller().isBusy();
        lyricsBtn.setButtonText (aitools::lyricsInstalled() ? T ("Desinstalar") : T ("Instalar letras con IA"));
        piperBtn.setButtonText (aitools::piperInstalled() ? T ("Desinstalar") : T ("Instalar voces naturales"));
        tryVoice.setButtonText (! aitools::piperInstalled() || ! aitools::voiceInstalled (voiceId()) ? T ("Descargar y probar") : T ("Probar"));
        piperBtn.setTooltip (T ("Instala las voces naturales, descarga la voz elegida y la prueba, todo de una vez"));
        const auto mdl = ctx.props.getUserSettings()->getValue ("ollamaModel", "qwen2.5:3b");
        ollamaBtn.setButtonText (! ollamaOk ? T ("Instalar Ollama") : (setplan::ollamaHasModel (ollamaModels, mdl) ? T ("Modelo listo ✓") : T ("Descargar el modelo ") + mdl));
        for (auto* b : { &lyricsBtn, &piperBtn, &ollamaBtn, &tryVoice }) b->setEnabled (! busy);
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        auto title = [&] (juce::Rectangle<int> r, const juce::String& t, const juce::String& state, bool ok, const juce::String& help)
        {
            g.setColour (colours::text); g.setFont (uiFont (14.0f, true));
            g.drawText (t, r.removeFromTop (20), juce::Justification::centredLeft);
            g.setColour (ok ? colours::loop : colours::dim); g.setFont (uiFont (12.0f, true));
            g.drawText (state, r.removeFromTop (18), juce::Justification::centredLeft);
            g.setColour (colours::dim); g.setFont (uiFont (11.5f));
            g.drawFittedText (help, r, juce::Justification::topLeft, 3);
        };
        title (areaLyrics, T ("Letras de cualquier canción (Whisper)"), aitools::lyricsInstalled() ? T ("Instalado") : T ("No instalado"), aitools::lyricsInstalled(),
               T ("Escucha la voz separada y escribe la letra sincronizada para el karaoke, aunque la canción no esté en ninguna base de datos. "
                  "Clic derecho en una canción → «Crear la letra con IA», o VÍDEO → Letra ▾. Usa la tarjeta gráfica NVIDIA si la hay."));
        title (areaPiper, T ("Voces naturales en español (Piper)"), aitools::piperInstalled() ? T ("Instalado") : T ("No instalado"), aitools::piperInstalled(),
               T ("Saludos, cumpleaños y cuñas del panel ANIMADOR con voz humana en vez de la voz robótica."));
        title (areaOllama, T ("Asistente DJ con IA local (Ollama)"), ollamaOk ? T ("Ollama funcionando · modelos: ") + (ollamaModels.isEmpty() ? T ("ninguno") : ollamaModels.joinIntoString (", ")) : T ("Ollama no está funcionando"), ollamaOk,
               T ("Opcional: entiende pedidos más libres en el Asistente DJ (AYUDA ▾). Sin Ollama, el asistente usa su propio intérprete en español. "
                  "Los modelos ocupan unos 2 GB y van mejor con 8 GB de memoria o más."));
        g.setColour (colours::dim); g.setFont (uiFont (11.5f));
        g.drawFittedText (T ("Todo es software libre y funciona sin Internet una vez descargado. También: stems con IA (Demucs) en Ajustes → Componentes, ")
                          + T ("y control por voz (Vosk) en AYUDA ▾ → Control por voz. Demucs: ") + (stems::findDemucs().existsAsFile() ? T ("instalado") : T ("no instalado"))
                          + T (" · Voz: ") + (voice::installed() ? T ("instalado") : T ("no instalado")), footer, juce::Justification::topLeft, 2);
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced (14);
        auto row = [&] (int h) { auto a = r.removeFromTop (h); r.removeFromTop (10); return a; };
        auto a = row (96); lyricsBtn.setBounds (a.removeFromRight (220).removeFromTop (30)); lyricsModel.setBounds (a.getRight() - 300 + 80, a.getY() + 66, 300, 26);
        areaLyrics = a.withTrimmedRight (10);
        lyricsModel.setBounds (areaLyrics.getRight() + 10, areaLyrics.getY() + 40, 210, 26);
        auto b = row (124); auto bb = b.removeFromRight (220); piperBtn.setBounds (bb.removeFromTop (30)); bb.removeFromTop (6);
        voice.setBounds (bb.removeFromTop (26)); bb.removeFromTop (6); tryVoice.setBounds (bb.removeFromTop (28));
        areaPiper = b.withTrimmedRight (10).withTrimmedBottom (28);
        useNatural.setBounds (b.getX(), b.getBottom() - 26, b.getWidth() - 10, 24);
        auto c = row (96); ollamaBtn.setBounds (c.removeFromRight (220).removeFromTop (30));
        areaOllama = c.withTrimmedRight (10);
        footer = r.removeFromTop (36);
        r.removeFromTop (6);
        log.setBounds (r);
    }
private:
    AppContext& ctx;
    Hooks& hooks;
    juce::TextButton lyricsBtn, piperBtn, tryVoice, ollamaBtn;
    juce::ComboBox lyricsModel, voice;
    juce::ToggleButton useNatural;
    juce::TextEditor log;
    juce::Rectangle<int> areaLyrics, areaPiper, areaOllama, footer;
    bool ollamaOk = false;
    juce::StringArray ollamaModels;
    int ticks = 0;
    bool pendingTry = false;   // instalar → descargar la voz → probarla, encadenado
};

AiWindow::AiWindow (AppContext& c, Hooks h)
    : juce::DocumentWindow (T ("TornaDJ · Inteligencia artificial libre"), colours::panel, juce::DocumentWindow::allButtons), hooks (std::move (h))
{
    setUsingNativeTitleBar (true);
    setContentOwned (new Content (c, hooks), true);
    setResizable (true, false);
    centreWithSize (getWidth(), getHeight()); setupToolWindow (*this);
}
} // namespace torna
