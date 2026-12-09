#include "MixerView.h"

namespace torna
{
MixerView::Channel::Channel (int d)
    : deck (d),
      gain ("GAIN", colours::forDeck (d)), high ("AGUDOS", colours::forDeck (d)), mid ("MEDIOS", colours::forDeck (d)),
      low ("GRAVES", colours::forDeck (d)), filter ("FILTRO", colours::forDeck (d))
{
}

MixerView::MixerView (AppContext& c) : ctx (c)
{
    for (int d = 0; d < kNumDecks; ++d)
    {
        ch[(size_t) d] = std::make_unique<Channel> (d);
        auto& x = *ch[(size_t) d];
        auto& p = ctx.engine.params (d);
        x.gain.slider.bind (&p.gain, -1, 1, 0);
        x.high.slider.bind (&p.eqHigh, -1, 1, 0);
        x.mid.slider.bind (&p.eqMid, -1, 1, 0);
        x.low.slider.bind (&p.eqLow, -1, 1, 0);
        x.filter.slider.bind (&p.filter, -1, 1, 0);
        x.gain.slider.setTooltip (T ("Ganancia de entrada (±12 dB) sobre el auto-gain"));
        x.high.slider.setTooltip (T ("Agudos: a la izquierda del todo se eliminan (kill)"));
        x.mid.slider.setTooltip (T ("Medios (voces, melodía): a la izquierda del todo se eliminan"));
        x.low.slider.setTooltip (T ("Graves (bombo, bajo): a la izquierda del todo se eliminan"));
        x.filter.slider.setTooltip (T ("Filtro: a la izquierda quita agudos, a la derecha quita graves"));
        for (auto* k : { &x.gain, &x.high, &x.mid, &x.low, &x.filter }) addAndMakeVisible (*k);

        x.pfl.setButtonText ("CUE");
        x.pfl.getProperties().set ("bold", true);
        x.pfl.setTooltip (T ("Escuchar este plato por los auriculares"));
        x.pfl.setWantsKeyboardFocus (false);
        setAccent (x.pfl, colours::forDeck (d));
        x.pfl.onClick = [&p] { p.pfl.store (! p.pfl.load()); };
        addAndMakeVisible (x.pfl);

        x.fader.setSliderStyle (juce::Slider::LinearVertical);
        x.fader.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        x.fader.bind (&p.volume, 0, 1, 0.8);
        setAccent (x.fader, colours::forDeck (d));
        x.fader.setTooltip ("Volumen del plato");
        addAndMakeVisible (x.fader);
        addAndMakeVisible (x.meterL); addAndMakeVisible (x.meterR);
    }
    cueMix.slider.bind (&ctx.engine.global().cueMix, 0, 1, 0.0);
    cueMix.slider.setDoubleClickReturnValue (true, 0.5);
    cueMix.slider.setTooltip (T ("Auriculares: a la izquierda solo lo marcado con CUE, a la derecha la mezcla final"));
    headVol.slider.bind (&ctx.engine.global().headVolume, 0, 1, 0.8);
    headVol.slider.setTooltip (T ("Volumen de los auriculares"));
    addAndMakeVisible (cueMix); addAndMakeVisible (headVol);

    crossfader.setSliderStyle (juce::Slider::LinearHorizontal);
    crossfader.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    crossfader.bind (&ctx.engine.global().crossfader, 0, 1, 0.5);
    crossfader.setTooltip (T ("Crossfader · doble clic: centrar"));
    addAndMakeVisible (crossfader);
}

void MixerView::resized()
{
    auto r = getLocalBounds().reduced (8);
    r.removeFromTop (16);
    auto xf = r.removeFromBottom (34);
    xfLabelA = xf.removeFromLeft (22);
    xfLabelB = xf.removeFromRight (22);
    crossfader.setBounds (xf.reduced (4, 2));
    r.removeFromBottom (6);

    if (ctx.fourDecks && ctx.fourVisible)
    {
        // cuatro canales: C A | auriculares | B D (como en una mesa de 4 canales)
        const int centerW = 64;
        const int cw = (r.getWidth() - centerW) / 4;
        const int order[4] = { 2, 0, 1, 3 };
        for (int k = 0; k < 4; ++k)
        {
            auto& x = *ch[(size_t) order[k]];
            for (auto* c : std::initializer_list<juce::Component*> { &x.gain, &x.high, &x.mid, &x.low, &x.filter, &x.pfl, &x.fader, &x.meterL, &x.meterR })
                c->setVisible (true);
            auto col = juce::Rectangle<int> (r.getX() + k * cw + (k >= 2 ? centerW : 0), r.getY(), cw, r.getHeight()).reduced (2, 0);
            x.labelArea = col.removeFromTop (14);
            int kh = juce::jmin (46, (col.getHeight() - 30 - 110) / 5);
            const bool tiny = kh < 34;
            if (tiny) kh = juce::jmax (22, (col.getHeight() - 30 - 80) / 5);
            for (auto* kn : { &x.gain, &x.high, &x.mid, &x.low, &x.filter })
            {
                if (kn->hideLabel != tiny) { kn->hideLabel = tiny; kn->repaint(); }
                if (tiny && kn->slider.getTooltip().isEmpty()) kn->slider.setTooltip (kn->label);
                kn->setBounds (col.removeFromTop (kh));
                kn->resized();
            }
            col.removeFromTop (2);
            x.pfl.setBounds (col.removeFromTop (24).reduced (2, 0));
            col.removeFromTop (4);
            auto meters = col.removeFromRight (14).withTrimmedTop (10).withTrimmedBottom (10);
            x.meterL.setBounds (meters.removeFromLeft (6)); meters.removeFromLeft (2); x.meterR.setBounds (meters.removeFromLeft (6));
            x.fader.setBounds (col);
        }
        auto c = juce::Rectangle<int> (r.getX() + 2 * cw, r.getY(), centerW, r.getHeight()).reduced (2, 0);
        headLabel = c.removeFromTop (c.getHeight() / 2 - 70).removeFromBottom (14);
        cueMix.setBounds (c.removeFromTop (56));
        c.removeFromTop (8);
        headVol.setBounds (c.removeFromTop (56));
        return;
    }
    for (auto& x : ch)
    {
        x->labelArea = {};
        for (auto* kn : { &x->gain, &x->high, &x->mid, &x->low, &x->filter }) kn->hideLabel = false;
    }
    const int knobW = 54, faderW = 30, meterW = 6;
    // cada lado muestra el canal del plato que se ve en ese lado (A o C a la izquierda, B o D a la derecha)
    const auto full = r;
    for (int d = 0; d < kNumDecks; ++d)
    {
        auto& x = *ch[(size_t) d];
        const bool shown = ctx.isVisibleDeck (d) && (ctx.fourDecks || d < 2);
        for (auto* c : std::initializer_list<juce::Component*> { &x.gain, &x.high, &x.mid, &x.low, &x.filter, &x.pfl, &x.fader, &x.meterL, &x.meterR })
            c->setVisible (shown);
        if (! shown) continue;
        const bool left = d % 2 == 0;
        r = full;
        auto col = left ? r.removeFromLeft (knobW) : r.removeFromRight (knobW);
        auto pflArea = col.removeFromBottom (26);
        x.pfl.setBounds (pflArea.reduced (3, 0));
        col.removeFromBottom (4);
        const int kh = col.getHeight() / 5;
        for (auto* k : { &x.gain, &x.high, &x.mid, &x.low, &x.filter }) k->setBounds (col.removeFromTop (kh));

        if (left) r.removeFromLeft (4); else r.removeFromRight (4);
        auto fcol = left ? r.removeFromLeft (faderW + 2 * meterW + 4) : r.removeFromRight (faderW + 2 * meterW + 4);
        auto meters = left ? fcol.removeFromRight (2 * meterW + 2) : fcol.removeFromLeft (2 * meterW + 2);
        meters = meters.withTrimmedTop (14).withTrimmedBottom (14);
        x.meterL.setBounds (meters.removeFromLeft (meterW));
        meters.removeFromLeft (2);
        x.meterR.setBounds (meters.removeFromLeft (meterW));
        x.fader.setBounds (fcol);
    }
    // columna central: auriculares
    r = full.withTrimmedLeft (knobW + 4 + faderW + 2 * meterW + 4).withTrimmedRight (knobW + 4 + faderW + 2 * meterW + 4);
    auto c = r.reduced (2, 0);
    headLabel = c.removeFromTop (c.getHeight() / 2 - 70).removeFromBottom (14);
    cueMix.setBounds (c.removeFromTop (56));
    c.removeFromTop (8);
    headVol.setBounds (c.removeFromTop (56));
}

void MixerView::paint (juce::Graphics& g)
{
    auto b = getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (colours::panel);
    g.fillRoundedRectangle (b, 8.0f);
    g.setColour (colours::line);
    g.drawRoundedRectangle (b, 8.0f, 1.0f);
    g.setColour (colours::dim);
    g.setFont (uiFont (10.0f, true));
    g.drawText ("MEZCLADOR", getLocalBounds().reduced (8).removeFromTop (14), juce::Justification::centred);
    g.drawText ("AURICULARES", headLabel, juce::Justification::centred);
    // icono de auriculares
    {
        const auto hc = headLabel.toFloat().getCentre().translated (0, -18);
        juce::Path p;
        p.addCentredArc (hc.x, hc.y + 4, 9, 9, 0, -juce::MathConstants<float>::halfPi, juce::MathConstants<float>::halfPi, true);
        g.strokePath (p, juce::PathStrokeType (2.0f));
        g.fillRoundedRectangle (hc.x - 11, hc.y + 3, 5, 8, 2);
        g.fillRoundedRectangle (hc.x + 6, hc.y + 3, 5, 8, 2);
    }
    // con 4 canales: la letra de cada uno encima
    for (auto& x : ch)
        if (! x->labelArea.isEmpty())
        {
            g.setColour (colours::forDeck (x->deck));
            g.setFont (uiFont (12.0f, true));
            g.drawText (juce::String (deckLetter (x->deck)), x->labelArea, juce::Justification::centred);
        }
    g.setFont (uiFont (13.0f, true));
    g.setColour (colours::forDeck (ctx.layer[0]));
    g.drawText (deckLetter (ctx.layer[0]), xfLabelA, juce::Justification::centred);
    g.setColour (colours::forDeck (ctx.layer[1]));
    g.drawText (deckLetter (ctx.layer[1]), xfLabelB, juce::Justification::centred);
}

void MixerView::refresh()
{
    for (int d = 0; d < kNumDecks; ++d)
    {
        auto& x = *ch[(size_t) d];
        auto& st = ctx.engine.state (d);
        if (! x.fader.isVisible()) { st.peakL.exchange (0.0f); st.peakR.exchange (0.0f); continue; }
        for (auto* k : { &x.gain, &x.high, &x.mid, &x.low, &x.filter }) k->slider.refresh();
        x.fader.refresh();
        x.pfl.setToggleState (ctx.engine.params (d).pfl.load(), juce::dontSendNotification);
        x.meterL.setLevel (st.peakL.exchange (0.0f));
        x.meterR.setLevel (st.peakR.exchange (0.0f));
    }
    cueMix.slider.refresh(); headVol.slider.refresh(); crossfader.refresh();
}
} // namespace torna
