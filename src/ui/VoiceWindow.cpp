// TornaDJ — ventana del control por voz
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "VoiceWindow.h"
#include "engine/Components.h"

namespace torna
{
class VoiceWindow::Content : public juce::Component, private juce::Timer
{
public:
    Content (AppContext& c, VoiceState& s, Hooks& h) : ctx (c), st (s), hooks (h)
    {
        auto* p = ctx.props.getUserSettings();
        install.onClick = [this] { runInstall(); };
        addAndMakeVisible (install);
        power.setClickingTogglesState (false);
        setAccent (power, colours::loop);
        power.onClick = [this] { if (hooks.setEnabled) hooks.setEnabled (! (hooks.isRunning && hooks.isRunning())); update(); };
        addAndMakeVisible (power);
        wake.setText (p->getValue ("voiceWake", "torna"), juce::dontSendNotification);
        wake.onTextChange = [this] { ctx.props.getUserSettings()->setValue ("voiceWake", wake.getText().trim().isEmpty() ? juce::String ("torna") : wake.getText().trim()); };
        addAndMakeVisible (wake);
        requireWake.setButtonText (T ("Solo obedecer si la frase lleva la palabra de activación (recomendado en fiestas)"));
        requireWake.setToggleState (p->getBoolValue ("voiceRequireWake", true), juce::dontSendNotification);
        requireWake.onClick = [this] { ctx.props.getUserSettings()->setValue ("voiceRequireWake", requireWake.getToggleState()); };
        addAndMakeVisible (requireWake);
        autoStart.setButtonText (T ("Activar el control por voz al abrir TornaDJ"));
        autoStart.setToggleState (p->getBoolValue ("voiceAuto", false), juce::dontSendNotification);
        autoStart.onClick = [this] { ctx.props.getUserSettings()->setValue ("voiceAuto", autoStart.getToggleState()); };
        addAndMakeVisible (autoStart);
        log.setMultiLine (true); log.setReadOnly (true);
        log.setColour (juce::TextEditor::backgroundColourId, colours::well);
        juce::String ex = T ("Qué puedes decir (empieza siempre con la palabra de activación):\n\n");
        for (auto& e : voice::examples()) ex << T ("  • ") << e << "\n";
        ex << T ("\nEl reconocimiento es libre (Vosk) y funciona sin Internet: tu voz no sale de este equipo.\n"
                 "Usa el micrófono de la tarjeta de sonido (la entrada 1-2). La voz para las órdenes nunca sale por los altavoces.");
        log.setText (ex);
        addAndMakeVisible (log);
        setSize (720, 600);
        update();
        startTimerHz (10);
    }

    void runInstall()
    {
        auto& inst = components::sharedInstaller();
        if (inst.isBusy()) { ctx.notify (T ("Ya hay una instalación en marcha")); return; }
        const bool remove = voice::installed();
        if (remove && hooks.setEnabled) hooks.setEnabled (false);
        installing = true;
        juce::Component::SafePointer<Content> safe (this);
        inst.start (remove ? components::Installer::Task::RemoveVoice : components::Installer::Task::InstallVoice,
                    [safe] (const juce::String& line) { if (safe != nullptr) { safe->st.status = line; safe->st.error = false; } },
                    [safe] (bool ok, const juce::String& summary)
                    {
                        if (safe == nullptr) return;
                        safe->installing = false;
                        safe->st.status = summary; safe->st.error = ! ok;
                        safe->ctx.notify (summary);
                        safe->update();
                    });
        update();
    }

    void timerCallback() override { update(); }
    void update()
    {
        const bool inst = voice::installed();
        const bool running = hooks.isRunning && hooks.isRunning();
        install.setButtonText (installing ? T ("Instalando…") : (inst ? T ("Desinstalar el reconocedor") : T ("Instalar el reconocedor de voz (≈ 50 MB)")));
        install.setEnabled (! installing);
        power.setEnabled (inst && ! installing);
        power.setButtonText (running ? T ("■ Dejar de escuchar") : T ("● Escuchar órdenes"));
        power.setToggleState (running, juce::dontSendNotification);
        if (hooks.level) lvl = juce::jmax (hooks.level(), lvl * 0.8f);
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        g.setFont (uiFont (12.5f, true));
        g.setColour (colours::dim);
        g.drawText (T ("Palabra de activación:"), wakeLabel, juce::Justification::centredLeft);
        g.setColour (st.error ? colours::rec : colours::dim);
        g.setFont (uiFont (12.0f));
        g.drawFittedText (st.status.isNotEmpty() ? st.status : (voice::installed() ? T ("Listo. Pulsa «Escuchar órdenes».") : T ("Primero instala el reconocedor (necesita Internet una sola vez).")),
                          statusArea, juce::Justification::centredLeft, 2);
        // nivel del micrófono y lo último que se oyó
        auto m = meterArea.toFloat();
        g.setColour (colours::well); g.fillRoundedRectangle (m, 3.0f);
        g.setColour (colours::loop); g.fillRoundedRectangle (m.withWidth (m.getWidth() * juce::jlimit (0.0f, 1.0f, lvl * 3.0f)), 3.0f);
        g.setColour (colours::text);
        g.setFont (uiFont (14.0f, true));
        const auto heard = st.partial.isNotEmpty() ? st.partial + T ("…") : st.heard;
        g.drawText (heard.isNotEmpty() ? T ("Oí: «") + heard + T ("»") : T ("(aún no ha oído nada)"), heardArea, juce::Justification::centredLeft, true);
        g.setColour (colours::loop);
        g.setFont (uiFont (12.5f));
        g.drawText (st.lastAction, actionArea, juce::Justification::centredLeft, true);
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced (14);
        auto top = r.removeFromTop (32);
        install.setBounds (top.removeFromLeft (290)); top.removeFromLeft (10);
        power.setBounds (top.removeFromLeft (200));
        r.removeFromTop (6);
        statusArea = r.removeFromTop (36);
        auto w = r.removeFromTop (28);
        wakeLabel = w.removeFromLeft (160);
        wake.setBounds (w.removeFromLeft (180));
        r.removeFromTop (4);
        requireWake.setBounds (r.removeFromTop (26));
        autoStart.setBounds (r.removeFromTop (26));
        r.removeFromTop (8);
        meterArea = r.removeFromTop (8);
        r.removeFromTop (4);
        heardArea = r.removeFromTop (24);
        actionArea = r.removeFromTop (22);
        r.removeFromTop (6);
        log.setBounds (r);
    }
private:
    AppContext& ctx;
    VoiceState& st;
    Hooks& hooks;
    juce::TextButton install, power;
    juce::TextEditor wake, log;
    juce::ToggleButton requireWake, autoStart;
    juce::Rectangle<int> statusArea, wakeLabel, meterArea, heardArea, actionArea;
    bool installing = false;
    float lvl = 0;
};

VoiceWindow::VoiceWindow (AppContext& c, VoiceState& st, Hooks h)
    : juce::DocumentWindow (T ("TornaDJ · Control por voz"), colours::panel, juce::DocumentWindow::allButtons), hooks (std::move (h))
{
    setUsingNativeTitleBar (true);
    setContentOwned (new Content (c, st, hooks), true);
    setResizable (true, false);
    centreWithSize (getWidth(), getHeight()); setupToolWindow (*this);
}
} // namespace torna
