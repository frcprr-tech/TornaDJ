// TornaDJ — vinilo de control (DVS)
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "VinylWindow.h"

namespace torna
{
namespace
{
const float kTypeHz[] = { 1000.0f, 2000.0f, 1300.0f };
juce::String defaultFormat (int type) { return type == 1 ? "traktor_a" : (type == 2 ? "mixvibes_v2" : "serato_2a"); }
float currentHz (juce::PropertiesFile& s)
{
    const int type = s.getIntValue ("tcType", 0);
    const float base = type >= 0 && type < 3 ? kTypeHz[type] : (float) s.getDoubleValue ("tcCustomHz", 1000.0);
    return base * (s.getBoolValue ("tc45", false) ? 1.35f : 1.0f);
}
}

void VinylWindow::applySaved (AppContext& c)
{
    auto& s = *c.props.getUserSettings();
    c.engine.global().timecodeHz.store (currentHz (s));
    for (int d = 0; d < kNumDecks; ++d)
    {
        auto& p = c.engine.params (d);
        p.vinylInput.store (s.getIntValue ("tcInput" + juce::String (d), d));
        p.vinylInvert.store (s.getBoolValue ("tcInvert" + juce::String (d), false));
        p.vinylAbsolute.store (s.getIntValue ("tcMode", 0) == 1);
    }
    const auto id = s.getValue ("tcFormat", defaultFormat (s.getIntValue ("tcType", 0)));
    c.engine.useTimecodeFormat (s.getIntValue ("tcMode", 0) == 1 ? timecodeFormatIndex (id) : -1);
}

class VinylWindow::Content : public juce::Component, private juce::Timer
{
public:
    explicit Content (AppContext& c) : ctx (c)
    {
        auto& s = *ctx.props.getUserSettings();
        type.addItemList ({ T ("Serato Control Vinyl (CV02) · 1000 Hz"), T ("Traktor Scratch (MK1 / MK2) · 2000 Hz"),
                            T ("MixVibes DVS · 1300 Hz"), T ("Otro (medido con «Calibrar»)") }, 1);
        type.setSelectedId (s.getIntValue ("tcType", 0) + 1, juce::dontSendNotification);
        type.onChange = [this]
        {
            auto* st = ctx.props.getUserSettings();
            st->setValue ("tcType", type.getSelectedId() - 1);
            st->setValue ("tcFormat", defaultFormat (type.getSelectedId() - 1));
            format.setSelectedItemIndex (juce::jmax (0, timecodeFormatIndex (defaultFormat (type.getSelectedId() - 1))), juce::dontSendNotification);
            applySaved (ctx);
        };
        addAndMakeVisible (type);
        mode.addItemList ({ T ("Modo relativo: el disco da velocidad y sentido"), T ("Modo absoluto: además, dejar caer la aguja salta a ese punto") }, 1);
        mode.setSelectedItemIndex (s.getIntValue ("tcMode", 0), juce::dontSendNotification);
        mode.onChange = [this] { ctx.props.getUserSettings()->setValue ("tcMode", mode.getSelectedItemIndex()); format.setEnabled (mode.getSelectedItemIndex() == 1); applySaved (ctx); };
        for (auto& f : timecodeFormats()) format.addItem (T (f.name), format.getNumItems() + 1);
        format.setSelectedItemIndex (juce::jmax (0, timecodeFormatIndex (s.getValue ("tcFormat", defaultFormat (s.getIntValue ("tcType", 0))))), juce::dontSendNotification);
        format.onChange = [this] { ctx.props.getUserSettings()->setValue ("tcFormat", juce::String (timecodeFormats()[(size_t) format.getSelectedItemIndex()].id)); applySaved (ctx); };
        format.setEnabled (mode.getSelectedItemIndex() == 1);
        format.setTooltip (T ("Qué disco (y qué cara) usas: cada uno tiene su propia secuencia de posiciones"));
        addAndMakeVisible (mode); addAndMakeVisible (format);
        rpm45.setButtonText (T ("El disco gira a 45 rpm (en vez de 33⅓)"));
        rpm45.setToggleState (s.getBoolValue ("tc45", false), juce::dontSendNotification);
        rpm45.onClick = [this] { ctx.props.getUserSettings()->setValue ("tc45", rpm45.getToggleState()); applySaved (ctx); };
        addAndMakeVisible (rpm45);
        calibrate.setButtonText (T ("Calibrar con el plato A"));
        calibrate.setTooltip (T ("Pon el disco del plato A a velocidad normal (pitch a 0) y pulsa: TornaDJ mide la frecuencia del tono"));
        calibrate.onClick = [this]
        {
            const float sp = ctx.engine.params (0).vinylSpeed.load();
            if (std::abs (sp) < 0.3f) { ctx.notify (T ("Activa el vinilo en el plato A y pon el disco a girar a velocidad normal")); return; }
            auto* st = ctx.props.getUserSettings();
            const float hz = std::abs (sp) * ctx.engine.global().timecodeHz.load() / (st->getBoolValue ("tc45", false) ? 1.35f : 1.0f);
            st->setValue ("tcCustomHz", hz);
            st->setValue ("tcType", 3);
            type.setSelectedId (4, juce::dontSendNotification);
            applySaved (ctx);
            ctx.notify (T ("Tono medido: ") + juce::String (hz, 0) + " Hz");
        };
        addAndMakeVisible (calibrate);
        for (int d = 0; d < kNumDecks; ++d)
        {
            auto& r = rows[(size_t) d];
            r.on.setButtonText (T ("Vinilo"));
            r.on.setClickingTogglesState (true);
            setAccent (r.on, colours::forDeck (d));
            r.on.onClick = [this, d]
            {
                const bool on = rows[(size_t) d].on.getToggleState();
                const int pair = ctx.engine.params (d).vinylInput.load();
                if (on && ctx.enableInputs && ! ctx.enableInputs ((pair + 1) * 2))
                    ctx.notify (T ("La tarjeta no tiene las entradas ") + juce::String (pair * 2 + 1) + "-" + juce::String (pair * 2 + 2)
                                + T (": elige otra o configura la tarjeta en Ajustes → Audio"));
                ctx.engine.timecode[(size_t) d].reset();
                ctx.engine.params (d).vinylOn.store (on);
            };
            for (int k = 0; k < 4; ++k) r.input.addItem (T ("Entradas ") + juce::String (k * 2 + 1) + "-" + juce::String (k * 2 + 2), k + 1);
            r.input.setSelectedId (ctx.engine.params (d).vinylInput.load() + 1, juce::dontSendNotification);
            r.input.onChange = [this, d]
            {
                const int k = rows[(size_t) d].input.getSelectedId() - 1;
                ctx.engine.params (d).vinylInput.store (k);
                ctx.props.getUserSettings()->setValue ("tcInput" + juce::String (d), k);
            };
            r.invert.setButtonText (T ("Invertir sentido"));
            r.invert.setToggleState (ctx.engine.params (d).vinylInvert.load(), juce::dontSendNotification);
            r.invert.onClick = [this, d]
            {
                ctx.engine.params (d).vinylInvert.store (rows[(size_t) d].invert.getToggleState());
                ctx.props.getUserSettings()->setValue ("tcInvert" + juce::String (d), rows[(size_t) d].invert.getToggleState());
            };
            for (auto* x : std::initializer_list<juce::Component*> { &r.on, &r.input, &r.invert }) addAndMakeVisible (x);
        }
        setSize (820, 640);
        startTimerHz (25);
    }

    void timerCallback() override
    {
        for (int d = 0; d < kNumDecks; ++d)
        {
            const bool visible = d < 2 || ctx.fourDecks;
            auto& r = rows[(size_t) d];
            if (r.on.isVisible() != visible) { for (auto* x : std::initializer_list<juce::Component*> { &r.on, &r.input, &r.invert }) x->setVisible (visible); resized(); }
            r.on.setToggleState (ctx.engine.params (d).vinylOn.load(), juce::dontSendNotification);
        }
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        g.setColour (colours::dim);
        g.setFont (uiFont (12.0f));
        g.drawFittedText (T ("Conecta cada tocadiscos (con previo de phono si tu tarjeta no lo tiene) a un par de entradas de la tarjeta, pon un disco de "
                             "control y activa «Vinilo» en su plato. El disco manda: velocidad, scratch y hacia atrás. En modo relativo, para saltar a otra "
                             "parte usa la onda o los hot cues; en modo absoluto basta con dejar caer la aguja en otro punto del disco."),
                          infoArea, juce::Justification::topLeft, 4);
        for (int d = 0; d < kNumDecks; ++d)
        {
            auto& r = rows[(size_t) d];
            if (! r.on.isVisible()) continue;
            g.setColour (colours::forDeck (d));
            g.setFont (uiFont (16.0f, true));
            g.drawText (deckLetter (d), r.label, juce::Justification::centred);
            // osciloscopio: un círculo limpio = buena señal
            auto sc = r.scope.toFloat();
            g.setColour (colours::well); g.fillRoundedRectangle (sc, 6.0f);
            auto& tc = ctx.engine.timecode[(size_t) d];
            float maxA = 1.0e-4f;
            for (size_t i = 0; i < tc.scope.size(); ++i) maxA = std::max (maxA, std::abs (tc.scope[i].load()));
            g.setColour (colours::forDeck (d).withAlpha (0.85f));
            for (size_t i = 0; i + 1 < tc.scope.size(); i += 2)
            {
                const float x = sc.getCentreX() + tc.scope[i].load() / maxA * sc.getWidth() * 0.45f;
                const float y = sc.getCentreY() - tc.scope[i + 1].load() / maxA * sc.getHeight() * 0.45f;
                g.fillRect (x, y, 2.0f, 2.0f);
            }
            auto& p = ctx.engine.params (d);
            const float sp = p.vinylSpeed.load(), q = p.vinylQuality.load();
            g.setColour (colours::text);
            g.setFont (uiFont (14.0f, true));
            juce::String st = ! p.vinylOn.load() ? T ("apagado") : (std::abs (sp) < 0.02f ? T ("■ parado / sin señal")
                              : (sp > 0 ? T ("▶ ") : T ("◀ ")) + juce::String (std::abs (sp) * 100.0f - 100.0f, 1) + " %");
            g.drawText (st, r.info.withHeight (22), juce::Justification::centredLeft);
            g.setFont (uiFont (11.5f));
            g.setColour (colours::dim);
            juce::String sig = T ("Señal: ") + juce::String ((int) std::lround (q * 100)) + " %";
            if (p.vinylOn.load() && p.vinylAbsolute.load())
            {
                const double vp = p.vinylPos.load();
                sig << "   ·   " << (ctx.engine.timecodeFormatReady() < 0 ? T ("preparando el modo absoluto…")
                                  : vp >= 0 ? T ("aguja en ") + juce::String ((int) vp / 60) + ":" + juce::String (std::fmod (vp, 60.0), 1).paddedLeft ('0', 4)
                                            : T ("buscando la posición…"));
            }
            g.drawText (sig, r.info.withTrimmedTop (24).withHeight (18), juce::Justification::centredLeft);
            auto bar = r.info.withTrimmedTop (44).withHeight (6).toFloat();
            g.setColour (colours::well); g.fillRoundedRectangle (bar, 3);
            g.setColour (q > 0.7f ? colours::loop : (q > 0.4f ? colours::cue : colours::rec));
            g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * q), 3);
        }
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced (14);
        auto top = r.removeFromTop (28);
        calibrate.setBounds (top.removeFromRight (200)); top.removeFromRight (8);
        type.setBounds (top);
        r.removeFromTop (4);
        rpm45.setBounds (r.removeFromTop (24));
        r.removeFromTop (4);
        { auto m = r.removeFromTop (28); format.setBounds (m.removeFromRight (240)); m.removeFromRight (8); mode.setBounds (m); }
        r.removeFromTop (6);
        infoArea = r.removeFromTop (64);
        for (auto& row : rows)
        {
            if (! row.on.isVisible()) continue;
            auto l = r.removeFromTop (104);
            r.removeFromTop (6);
            row.label = l.removeFromLeft (30);
            row.scope = l.removeFromLeft (104).reduced (2);
            l.removeFromLeft (12);
            auto c = l.removeFromLeft (200);
            row.on.setBounds (c.removeFromTop (30)); c.removeFromTop (6);
            row.input.setBounds (c.removeFromTop (28)); c.removeFromTop (6);
            row.invert.setBounds (c.removeFromTop (24));
            l.removeFromLeft (16);
            row.info = l;
        }
    }
private:
    struct Row { juce::TextButton on; juce::ComboBox input; juce::ToggleButton invert; juce::Rectangle<int> label, scope, info; };
    AppContext& ctx;
    juce::ComboBox type, mode, format;
    juce::ToggleButton rpm45;
    juce::TextButton calibrate;
    std::array<Row, kNumDecks> rows;
    juce::Rectangle<int> infoArea;
};

VinylWindow::VinylWindow (AppContext& c)
    : juce::DocumentWindow (T ("TornaDJ · Vinilo de control (DVS)"), colours::panel, juce::DocumentWindow::allButtons)
{
    setUsingNativeTitleBar (true);
    setContentOwned (new Content (c), true);
    setResizable (true, false);
    centreWithSize (getWidth(), getHeight()); setupToolWindow (*this);
}
} // namespace torna
