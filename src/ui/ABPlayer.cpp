// TornaDJ — comparar antes y después (ver ABPlayer.h)
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ABPlayer.h"
#include "engine/Analyzer.h"

namespace torna
{
ABPlayer::ABPlayer (AppContext& c) : ctx (c)
{
    play.setButtonText (T ("▶ Escuchar"));
    play.onClick = [this]
    {
        if (au == nullptr) return;
        const bool on = ! au->playing.load();
        if (on && au->pos.load() >= au->durA() - 0.05) au->seekTo.store (juce::jmax (0.0, loop0));
        au->playing.store (on);
        play.setButtonText (on ? T ("❚❚ Pausa") : T ("▶ Escuchar"));
    };
    for (auto* b : { &btnA, &btnB, &btnC }) { b->setClickingTogglesState (true); b->setRadioGroupId (931); }
    btnA.setButtonText (T ("A · Original")); btnB.setButtonText (T ("B · Con el cambio")); btnC.setButtonText (T ("C · Lo que se quitó"));
    btnA.onClick = [this] { if (btnA.getToggleState()) select (0); };
    btnB.onClick = [this] { if (btnB.getToggleState()) select (1); };
    btnC.onClick = [this] { if (btnC.getToggleState()) select (2); };
    btnA.setTooltip (T ("El original (tecla A; la barra espaciadora cambia entre A y B)"));
    btnB.setTooltip (T ("Con el cambio (tecla B)"));
    btnC.setTooltip (T ("Solo lo que se quitó (tecla C). Si aquí se oye música, se está quitando de más"));
    setAccent (btnB, colours::loop);
    matchLevel.setToggleState (true, juce::dontSendNotification);
    matchLevel.setTooltip (T ("Los dos suenan igual de fuertes: el oído siempre prefiere lo más fuerte, así la comparación es honesta"));
    matchLevel.onClick = [this] { updateGains(); };
    route.addItem (T ("Por los auriculares"), 1);
    route.addItem (T ("Por la salida principal"), 2);
    route.setSelectedId (ctx.engine.global().headphoneMode.load() != 0 ? 1 : 2, juce::dontSendNotification);
    route.onChange = [this] { if (au != nullptr) au->route.store (route.getSelectedId() == 2 ? 1 : 0); };
    volume.setSliderStyle (juce::Slider::LinearHorizontal);
    volume.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    volume.setRange (0.0, 1.0);
    volume.setValue (0.8, juce::dontSendNotification);
    volume.setTooltip (T ("Volumen de la comparación"));
    volume.onValueChange = [this] { if (au != nullptr) au->volume.store ((float) volume.getValue()); };
    abx.setButtonText (T ("Prueba ciega (ABX)…"));
    abx.setTooltip (T ("TornaDJ esconde cuál es cuál: escuchas A, B y X y dices si X es A o B. Así sabes si la mejora se oye de verdad"));
    abx.onClick = [this] { startAbx(); };
    abxA.setButtonText (T ("Escuchar A")); abxB.setButtonText (T ("Escuchar B")); abxPlayX.setButtonText (T ("Escuchar X"));
    abxIsA.setButtonText (T ("X es A")); abxIsB.setButtonText (T ("X es B")); abxEnd.setButtonText (T ("Terminar"));
    abxA.onClick = [this] { abxListening = 0; select (0); };
    abxB.onClick = [this] { abxListening = 1; select (1); };
    abxPlayX.onClick = [this] { abxListening = 2; select (abxX); };
    abxIsA.onClick = [this] { abxAnswer (0); };
    abxIsB.onClick = [this] { abxAnswer (1); };
    abxEnd.onClick = [this] { abxOn = false; resized(); repaint(); };
    for (auto* b : { &play, &btnA, &btnB, &btnC, &abx }) addAndMakeVisible (b);
    addAndMakeVisible (matchLevel); addAndMakeVisible (route); addAndMakeVisible (volume);
    for (auto* b : { &abxA, &abxB, &abxPlayX, &abxIsA, &abxIsB, &abxEnd }) addChildComponent (b);
    setWantsKeyboardFocus (true);
    startTimerHz (20);
}

ABPlayer::~ABPlayer() { clear(); }

void ABPlayer::clear()
{
    ctx.engine.setAudition (nullptr);   // espera a que el hilo de audio la suelte
    au.reset();
    play.setButtonText (T ("▶ Escuchar"));
}

void ABPlayer::stop() { if (au != nullptr) au->playing.store (false); play.setButtonText (T ("▶ Escuchar")); }

void ABPlayer::setAudio (juce::AudioBuffer<float> a, double ra, juce::AudioBuffer<float> b, double rb,
                         juce::AudioBuffer<float> c, double rc, const juce::String& la, const juce::String& lb, const juce::String& lc,
                         const std::array<float, 3>* knownLufs)
{
    const double keepPos = au != nullptr ? au->pos.load() : 0.0;
    const int keepWhich = au != nullptr ? au->which.load() : 1;
    clear();
    auto n = std::make_unique<AudioEngine::Audition>();
    n->a = std::move (a); n->rateA = ra;
    n->b = std::move (b); n->rateB = rb;
    if (c.getNumSamples() > 0) { n->c = std::move (c); n->rateC = rc; }
    n->route.store (route.getSelectedId() == 2 ? 1 : 0);
    n->volume.store ((float) volume.getValue());
    n->pos.store (juce::jmin (keepPos, n->durA()));
    n->which.store (keepWhich);
    for (int k = 0; k < 3; ++k) n->g[k] = k == keepWhich ? 1.0f : 0.0f;
    labels[0] = la.isNotEmpty() ? la : T ("A · Original");
    labels[1] = lb.isNotEmpty() ? lb : T ("B · Con el cambio");
    labels[2] = lc.isNotEmpty() ? lc : T ("C · Lo que se quitó");
    btnA.setButtonText (labels[0]); btnB.setButtonText (labels[1]); btnC.setButtonText (labels[2]);
    btnC.setVisible (n->c.getNumSamples() > 0);
    // sonoridad de cada uno (para igualar)
    const auto l = knownLufs != nullptr ? *knownLufs : measureLufs (n->a, ra, n->b, rb, n->c, rc);
    lufs[0] = l[0]; lufs[1] = l[1]; lufs[2] = l[2];
    au = std::move (n);
    (keepWhich == 0 ? btnA : keepWhich == 1 ? btnB : btnC).setToggleState (true, juce::dontSendNotification);
    updateGains();
    ctx.engine.setAudition (au.get());
    resized();
    repaint();
}

std::array<float, 3> ABPlayer::measureLufs (const juce::AudioBuffer<float>& a, double ra, const juce::AudioBuffer<float>& b, double rb,
                                           const juce::AudioBuffer<float>& c, double rc)
{
    auto measure = [] (const juce::AudioBuffer<float>& x, double r) { if (x.getNumSamples() == 0 || r <= 0) return -70.0f; const auto l = analyzer::measureLoudness (x, r); return l.valid ? l.lufs : -70.0f; };
    return { measure (a, ra), measure (b, rb), measure (c, rc) };
}

void ABPlayer::updateGains()
{
    if (au == nullptr) return;
    if (matchLevel.getToggleState() && lufs[0] > -69 && lufs[1] > -69)
    {
        // B y A al mismo nivel; «lo quitado» se sube para que se oiga (es mucho más débil), con un tope
        au->gainA.store (1.0f);
        au->gainB.store (juce::Decibels::decibelsToGain (juce::jlimit (-24.0f, 24.0f, lufs[0] - lufs[1])));
        au->gainC.store (lufs[2] > -69 ? juce::Decibels::decibelsToGain (juce::jlimit (0.0f, 24.0f, lufs[0] - 12.0f - lufs[2])) : 1.0f);
    }
    else { au->gainA.store (1.0f); au->gainB.store (1.0f); au->gainC.store (1.0f); }
}

void ABPlayer::select (int w)
{
    if (au == nullptr) return;
    au->which.store (juce::jlimit (0, au->c.getNumSamples() > 0 ? 2 : 1, w));
    if (! abxOn) (w == 0 ? btnA : w == 1 ? btnB : btnC).setToggleState (true, juce::dontSendNotification);
    repaint();
}

double ABPlayer::position() const { return au != nullptr ? au->pos.load() : 0.0; }

void ABPlayer::setLoop (double t0, double t1)
{
    loop0 = t0; loop1 = t1;
    if (au != nullptr) { au->loopStart.store (t0); au->loopEnd.store (t1); if (t0 >= 0) au->seekTo.store (t0); }
    repaint();
}

bool ABPlayer::keyPressed (const juce::KeyPress& k)
{
    if (au == nullptr) return false;
    if (k == juce::KeyPress::spaceKey && ! abxOn) { select (au->which.load() == 0 ? 1 : 0); return true; }
    const auto ch = juce::CharacterFunctions::toLowerCase (k.getTextCharacter());
    if (! abxOn && ch == 'a') { select (0); return true; }
    if (! abxOn && ch == 'b') { select (1); return true; }
    if (! abxOn && ch == 'c' && au->c.getNumSamples() > 0) { select (2); return true; }
    if (k == juce::KeyPress::returnKey) { play.triggerClick(); return true; }
    return false;
}

void ABPlayer::startAbx()
{
    if (au == nullptr) return;
    abxOn = true; abxTrials = abxRight = 0;
    abxX = juce::Random::getSystemRandom().nextBool() ? 1 : 0;
    abxText = T ("Escucha A, B y X las veces que quieras y di si X es A o B. Hazlo al menos 10 veces.");
    resized(); repaint();
}

void ABPlayer::abxAnswer (int said)
{
    ++abxTrials;
    if (said == abxX) ++abxRight;
    // probabilidad de acertar tantas o más adivinando (binomial con p = 0,5)
    double p = 0;
    for (int k = abxRight; k <= abxTrials; ++k)
    {
        double c = 1; for (int i = 0; i < k; ++i) c = c * (abxTrials - i) / (i + 1);
        p += c * std::pow (0.5, abxTrials);
    }
    abxText = juce::String (abxRight) + T (" aciertos de ") + juce::String (abxTrials) + T (". ")
              + (abxTrials < 8 ? T ("Sigue: con pocas pruebas no se puede saber.")
                 : p < 0.05 ? T ("Se oye la diferencia de verdad (adivinando, sería un ") + juce::String (p * 100.0, 1) + T (" % de suerte).")
                            : T ("Por ahora no se puede asegurar que se oiga (podría ser suerte: ") + juce::String (p * 100.0, 0) + T (" %)."));
    abxX = juce::Random::getSystemRandom().nextBool() ? 1 : 0;   // nueva X
    if (abxListening == 2) select (abxX);
    repaint();
}

juce::Rectangle<int> ABPlayer::barArea() const { return { 8, 46, getWidth() - 16, 18 }; }

void ABPlayer::paint (juce::Graphics& g)
{
    g.setColour (colours::panel2);
    g.fillRoundedRectangle (getLocalBounds().toFloat(), 6.0f);
    const auto bar = barArea();
    g.setColour (colours::well);
    g.fillRoundedRectangle (bar.toFloat(), 3.0f);
    if (au != nullptr)
    {
        const double d = juce::jmax (0.001, au->durA());
        if (loop1 > loop0 && loop0 >= 0)
        {
            g.setColour (colours::cue.withAlpha (0.35f));
            g.fillRect (bar.getX() + (int) (bar.getWidth() * loop0 / d), bar.getY(), (int) (bar.getWidth() * (loop1 - loop0) / d), bar.getHeight());
        }
        const int x = bar.getX() + (int) (bar.getWidth() * au->pos.load() / d);
        g.setColour (colours::text);
        g.fillRect (x - 1, bar.getY() - 2, 3, bar.getHeight() + 4);
        g.setFont (uiFont (12.0f));
        g.setColour (colours::dim);
        auto tm = [] (double s) { const int t = (int) s; return juce::String (t / 60) + ":" + juce::String (t % 60).paddedLeft ('0', 2); };
        g.drawText (tm (au->pos.load()) + " / " + tm (d) + T ("   ·   arrastra sobre la barra para repetir un trozo · barra espaciadora: A ↔ B"),
                    bar.getX(), bar.getBottom() + 2, bar.getWidth(), 16, juce::Justification::centredLeft);
        if (abxOn)
        {
            g.setColour (colours::hot);
            g.setFont (uiFont (13.0f, true));
            g.drawFittedText (abxText, 8, getHeight() - 26, getWidth() - 16, 22, juce::Justification::centredLeft, 2);
        }
    }
    else
    {
        g.setColour (colours::dim);
        g.setFont (uiFont (13.0f));
        g.drawText (placeholder.isNotEmpty() ? placeholder : T ("Elige una canción para comparar"), bar, juce::Justification::centred);
    }
}

void ABPlayer::resized()
{
    auto r = getLocalBounds().reduced (8);
    auto top = r.removeFromTop (30);
    play.setBounds (top.removeFromLeft (110)); top.removeFromLeft (8);
    const bool showC = au == nullptr || au->c.getNumSamples() > 0;
    const int n = showC ? 3 : 2;
    const int w = juce::jmin (200, (top.getWidth() - 4 * (n - 1)) / n);
    btnA.setBounds (top.removeFromLeft (w)); top.removeFromLeft (4);
    btnB.setBounds (top.removeFromLeft (w)); top.removeFromLeft (4);
    btnC.setBounds (top.removeFromLeft (w));
    r.removeFromTop (44);
    auto row = r.removeFromTop (26);
    matchLevel.setBounds (row.removeFromLeft (160)); row.removeFromLeft (6);
    route.setBounds (row.removeFromLeft (juce::jmin (190, row.getWidth() / 3))); row.removeFromLeft (8);
    abx.setBounds (row.removeFromRight (juce::jmin (160, row.getWidth() / 2))); row.removeFromRight (8);
    volume.setBounds (row);
    for (juce::Component* b : { (juce::Component*) &btnA, (juce::Component*) &btnB, (juce::Component*) &matchLevel, (juce::Component*) &route }) b->setVisible (! abxOn);
    btnC.setVisible (! abxOn && au != nullptr && au->c.getNumSamples() > 0);
    for (auto* b : { &abxA, &abxB, &abxPlayX, &abxIsA, &abxIsB, &abxEnd }) b->setVisible (abxOn);
    if (abxOn)
    {
        auto t2 = getLocalBounds().reduced (8).removeFromTop (30);
        t2.removeFromLeft (118);
        const int bw = juce::jmin (100, (t2.getWidth() - 20) / 6);
        for (auto* b : { &abxA, &abxB, &abxPlayX, &abxIsA, &abxIsB, &abxEnd }) { b->setBounds (t2.removeFromLeft (bw)); t2.removeFromLeft (4); }
    }
}

void ABPlayer::mouseDown (const juce::MouseEvent& e)
{
    grabKeyboardFocus();
    const auto bar = barArea().expanded (0, 6);
    if (au == nullptr || ! bar.contains (e.getPosition())) return;
    dragStart = juce::jlimit (0.0, 1.0, (double) (e.x - bar.getX()) / bar.getWidth()) * au->durA();
    setLoop (-1, -1);
    au->seekTo.store (dragStart);
}

void ABPlayer::mouseDrag (const juce::MouseEvent& e)
{
    if (au == nullptr || dragStart < 0) return;
    const auto bar = barArea();
    const double t = juce::jlimit (0.0, 1.0, (double) (e.x - bar.getX()) / bar.getWidth()) * au->durA();
    if (std::abs (t - dragStart) > 0.3) setLoop (juce::jmin (t, dragStart), juce::jmax (t, dragStart));
}

void ABPlayer::timerCallback()
{
    if (au == nullptr) return;
    if (! au->playing.load() && play.getButtonText().startsWith (T ("❚❚"))) play.setButtonText (T ("▶ Escuchar"));
    if (onPosition) onPosition (au->pos.load());
    repaint (barArea().expanded (4, 20));
}
} // namespace torna
