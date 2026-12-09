#pragma once

#include "Ui.h"

namespace torna
{
/**
    Modo de 4 platos: encima de cada lado, dos pestañas con el estado de los dos platos de ese lado
    (izquierda A y C, derecha B y D). Un clic muestra ese plato; clic derecho: a qué lado del
    crossfader va.
*/
class LayerTabs : public juce::Component
{
public:
    LayerTabs (AppContext& c, int s) : ctx (c), side (s) {}

    void paint (juce::Graphics& g) override
    {
        for (int i = 0; i < 2; ++i)
        {
            const int d = side + 2 * i;
            auto r = tabArea (i);
            const bool shown = ctx.layer[(size_t) side] == d;
            const auto col = colours::forDeck (d);
            g.setColour (shown ? col.withAlpha (0.28f) : colours::panel);
            g.fillRoundedRectangle (r.toFloat(), 5.0f);
            g.setColour (shown ? col : colours::line);
            g.drawRoundedRectangle (r.toFloat().reduced (0.5f), 5.0f, shown ? 1.6f : 1.0f);
            auto in = r.reduced (6, 0);
            g.setColour (col);
            g.setFont (uiFont (14.0f, true));
            g.drawText (deckLetter (d), in.removeFromLeft (16), juce::Justification::centredLeft);
            auto& st = ctx.engine.state (d);
            auto t = ctx.engine.getTrack (d);
            const bool playing = st.playing.load();
            g.setColour (playing ? colours::loop : colours::dim);
            g.setFont (uiFont (11.0f, true));
            g.drawText (playing ? T ("▶") : (t != nullptr ? T ("❚❚") : T ("·")), in.removeFromLeft (18), juce::Justification::centred);
            if (t != nullptr)
            {
                const auto time = t->isLive() ? T ("EN DIRECTO") : formatTime (juce::jmax (0.0, st.duration.load() - st.position.load()), false);
                g.setColour (playing ? colours::text : colours::dim);
                g.drawText (time, in.removeFromRight (t->isLive() ? 74 : 44), juce::Justification::centredRight);
                g.setFont (uiFont (12.0f));
                g.drawText (t->title + (t->artist.isNotEmpty() ? T (" · ") + t->artist : juce::String()), in.withTrimmedRight (6), juce::Justification::centredLeft, true);
            }
            else
            {
                g.setColour (colours::dim);
                g.setFont (uiFont (12.0f));
                g.drawText (T ("vacío"), in, juce::Justification::centredLeft);
            }
            const int a = ctx.engine.params (d).xfAssign.load();
            if (a != (d % 2 == 0 ? 0 : 2))
            {
                g.setColour (colours::cue);
                g.setFont (uiFont (9.0f, true));
                g.drawText (a == 1 ? T ("SIN XF") : (a == 0 ? T ("XF IZQ") : T ("XF DER")), r.withTrimmedTop (1).withTrimmedRight (4), juce::Justification::topRight);
            }
        }
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        const int i = tabArea (0).contains (e.getPosition()) ? 0 : 1;
        const int d = side + 2 * i;
        if (e.mods.isPopupMenu())
        {
            auto& a = ctx.engine.params (d).xfAssign;
            juce::PopupMenu m;
            m.addSectionHeader (T ("Plato ") + deckLetter (d) + T (": crossfader"));
            m.addItem (T ("Lado izquierdo (A)"), true, a.load() == 0, [&a] { a.store (0); });
            m.addItem (T ("Sin crossfader (solo su fader)"), true, a.load() == 1, [&a] { a.store (1); });
            m.addItem (T ("Lado derecho (B)"), true, a.load() == 2, [&a] { a.store (2); });
            m.showMenuAsync ({});
            return;
        }
        if (ctx.showDeck) ctx.showDeck (d);
    }

    void refresh() { repaint(); }

private:
    juce::Rectangle<int> tabArea (int i) const
    {
        auto r = getLocalBounds();
        auto a = r.removeFromLeft (r.getWidth() / 2).reduced (2, 0);
        return i == 0 ? a : r.reduced (2, 0);
    }
    AppContext& ctx;
    const int side;
};
} // namespace torna
