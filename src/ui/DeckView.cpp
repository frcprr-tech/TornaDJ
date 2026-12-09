#include "DeckView.h"
#include "WaveformView.h"
#include "engine/TagReader.h"

namespace torna
{
// ================================================================================================
void Overview::rebuild (const TrackData& t)
{
    const int w = juce::jmax (1, getWidth()), h = juce::jmax (1, getHeight());
    cache = juce::Image (juce::Image::ARGB, w, h, true);
    juce::Graphics g (cache);
    const auto col = colours::forDeck (deck);
    const int n = (int) t.wave.size();
    for (int x = 0; x < w; ++x)
    {
        const int a = (int) ((double) x / w * n), b = juce::jmax (a + 1, (int) ((double) (x + 1) / w * n));
        WaveBin m;
        for (int i = a; i < b && i < n; ++i)
        {
            const auto& v = t.wave[(size_t) i];
            m.low = std::max (m.low, v.low); m.mid = std::max (m.mid, v.mid); m.high = std::max (m.high, v.high);
        }
        drawWaveColumn (g, m, (float) x, 1.0f, h * 0.5f, h * 0.5f - 2.0f, col, 1.0f);
    }
    cachedSerial = t.serial;
}

void Overview::paint (juce::Graphics& g)
{
    g.fillAll (colours::well);
    auto t = ctx.engine.getTrack (deck);
    if (t == nullptr) return;
    if (cachedSerial != t->serial || cache.getWidth() != getWidth() || cachedGen != colours::generation) { rebuild (*t); cachedGen = colours::generation; }
    g.drawImageAt (cache, 0, 0);
    auto& st = ctx.engine.state (deck);
    const double dur = juce::jmax (0.001, t->durationSeconds());
    auto X = [&] (double s) { return (float) (s / dur * getWidth()); };
    // partes de la canción: franja de colores abajo, con el nombre si cabe
    if (! t->analysis.sections.empty())
    {
        g.setFont (uiFont (8.5f, true));
        for (auto& sec : t->analysis.sections)
        {
            const float x0 = X (sec.start), x1 = X (sec.end);
            const auto col = sectionColour (sec.kind);
            g.setColour (col.withAlpha (0.85f));
            g.fillRect (x0, (float) getHeight() - 4.0f, juce::jmax (1.0f, x1 - x0 - 1.0f), 4.0f);
            if (x1 - x0 > 34.0f)
            {
                const auto label = structure::name (sec.kind).toUpperCase();
                const float w = juce::jmin (x1 - x0 - 3.0f, (float) juce::GlyphArrangement::getStringWidthInt (uiFont (8.5f, true), label) + 6.0f);
                const juce::Rectangle<float> chip (x0 + 1, (float) getHeight() - 15.0f, w, 10.0f);
                g.setColour (juce::Colours::black.withAlpha (0.7f));
                g.fillRoundedRectangle (chip, 2.0f);
                g.setColour (col.brighter (0.3f));
                g.drawText (label, chip.reduced (3, 0), juce::Justification::centredLeft, true);
            }
        }
    }
    const float px = X (ctx.displayPos[(size_t) deck]);
    g.setColour (juce::Colours::black.withAlpha (0.5f));
    g.fillRect (0.0f, 0.0f, px, (float) getHeight());
    if (st.loopActive.load())
    {
        g.setColour (colours::loop.withAlpha (0.35f));
        g.fillRect (X (st.loopStart.load()), 0.0f, juce::jmax (2.0f, X (st.loopEnd.load()) - X (st.loopStart.load())), (float) getHeight());
    }
    g.setColour (colours::cue);
    g.fillRect (X (st.cue.load()) - 1.0f, 0.0f, 2.0f, (float) getHeight());
    g.setFont (uiFont (9.5f, true));
    for (int i = 0; i < kNumHotcues; ++i)
    {
        const double h = st.hotcues[(size_t) i].load();
        if (h < 0) continue;
        const float x = X (h);
        g.setColour (colours::hot);
        g.fillRect (x, 0.0f, 1.0f, (float) getHeight());
        g.fillRect (x, 0.0f, 11.0f, 11.0f);
        g.setColour (juce::Colours::black);
        g.drawText (juce::String (i + 1), juce::Rectangle<float> (x, 0, 11, 11), juce::Justification::centred);
    }
    g.setColour (juce::Colours::white);
    g.fillRect (px - 1.0f, 0.0f, 2.0f, (float) getHeight());
}

void Overview::seek (const juce::MouseEvent& e)
{
    auto t = ctx.engine.getTrack (deck);
    if (t == nullptr) return;
    ctx.engine.send (CmdType::Seek, deck, juce::jlimit (0.0, 1.0, e.x / (double) getWidth()) * t->durationSeconds());
}

// ================================================================================================
float Platter::angleAt (juce::Point<float> p) const
{
    const auto c = getLocalBounds().toFloat().getCentre();
    return std::atan2 (p.y - c.y, p.x - c.x);
}

void Platter::paint (juce::Graphics& g)
{
    using namespace juce;
    const auto col = colours::forDeck (deck);
    auto& st = ctx.engine.state (deck);
    const auto b = getLocalBounds().toFloat();
    const float R = jmin (b.getWidth(), b.getHeight()) * 0.5f - 3.0f;
    const auto c = b.getCentre();
    const double pos = ctx.displayPos[(size_t) deck], dur = st.duration.load();
    const bool playing = st.playing.load();

    // anillo exterior y progreso
    g.setColour (Colour (0xff2b2e34));
    g.fillEllipse (c.x - R, c.y - R, R * 2, R * 2);
    if (dur > 0)
    {
        Path arc;
        arc.addCentredArc (c.x, c.y, R - 3.0f, R - 3.0f, 0, 0, (float) (MathConstants<double>::twoPi * jlimit (0.0, 1.0, pos / dur)), true);
        g.setColour (col.withAlpha (0.9f));
        g.strokePath (arc, PathStrokeType (4.0f, PathStrokeType::curved, PathStrokeType::rounded));
    }
    // cuerpo con surcos
    const float body = R - 8.0f;
    g.setGradientFill (ColourGradient (Colour (0xff1e2024), c.x, c.y - body, Colour (0xff0e0f11), c.x, c.y + body, false));
    g.fillEllipse (c.x - body, c.y - body, body * 2, body * 2);
    for (float rr = body * 0.38f; rr < body * 0.97f; rr += 3.0f)
    {
        g.setColour (Colours::white.withAlpha (((int) rr % 2) ? 0.025f : 0.045f));
        g.drawEllipse (c.x - rr, c.y - rr, rr * 2, rr * 2, 1.0f);
    }
    // reflejo
    g.setGradientFill (ColourGradient (Colours::white.withAlpha (0.06f), c.x - body, c.y - body, Colours::transparentWhite, c.x, c.y, false));
    g.fillEllipse (c.x - body, c.y - body, body * 2, body * 2);
    // marca giratoria (33⅓ rpm: una vuelta cada 1,8 s)
    const float ang = (float) std::fmod (pos / 1.8, 1.0) * MathConstants<float>::twoPi;
    Path mark;
    mark.addRoundedRectangle (-2.5f, -body + 4.0f, 5.0f, body * 0.5f, 2.5f);
    g.setColour (col);
    g.fillPath (mark, AffineTransform::rotation (ang).translated (c.x, c.y));
    // etiqueta central
    const float lab = body * 0.36f;
    g.setColour (colours::panel2);
    g.fillEllipse (c.x - lab, c.y - lab, lab * 2, lab * 2);
    g.setColour (col.withAlpha (0.8f));
    g.drawEllipse (c.x - lab, c.y - lab, lab * 2, lab * 2, 1.5f);
    const double bpm = st.bpm.load() * st.tempo.load();
    g.setColour (colours::text);
    g.setFont (uiFont (lab * 0.5f, true));
    g.drawText (ctx.hideBpm ? String ("?") : (bpm > 0 ? String (bpm, 1) : String ("---")), Rectangle<float> (c.x - lab, c.y - lab * 0.55f, lab * 2, lab * 0.6f), Justification::centred);
    g.setColour (colours::dim);
    g.setFont (uiFont (lab * 0.26f));
    g.drawText ("BPM", Rectangle<float> (c.x - lab, c.y + lab * 0.08f, lab * 2, lab * 0.35f), Justification::centred);
    // brillo al sonar / al tocar
    if (playing || touching)
    {
        g.setColour ((touching ? Colours::white : col).withAlpha (0.8f));
        g.drawEllipse (c.x - R - 1.5f, c.y - R - 1.5f, R * 2 + 3, R * 2 + 3, 2.0f);
    }
}

void Platter::mouseDown (const juce::MouseEvent& e)
{
    if (ctx.engine.getTrack (deck) == nullptr) return;
    touching = true;
    lastAngle = angleAt (e.position);
    ctx.engine.send (CmdType::ScratchBegin, deck);
}

void Platter::mouseDrag (const juce::MouseEvent& e)
{
    if (! touching) return;
    const float a = angleAt (e.position);
    float d = a - lastAngle;
    if (d > juce::MathConstants<float>::pi) d -= juce::MathConstants<float>::twoPi;
    if (d < -juce::MathConstants<float>::pi) d += juce::MathConstants<float>::twoPi;
    lastAngle = a;
    ctx.engine.send (CmdType::ScratchMove, deck, d / juce::MathConstants<float>::twoPi * 1.8);
}

void Platter::mouseUp (const juce::MouseEvent&)
{
    if (! touching) return;
    touching = false;
    ctx.engine.send (CmdType::ScratchEnd, deck);
}

void Platter::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    // de fábrica la ruedita no mueve la canción (se movía al bajar por la pantalla)
    if (! wheelMovesControls().load()) { juce::Component::mouseWheelMove (e, w); return; }
    ctx.engine.send (CmdType::Jog, deck, (w.deltaY + w.deltaX) * 10.0);
}

// ================================================================================================
DeckView::DeckView (AppContext& c, int d)
    : ctx (c), deck (d), accent (colours::forDeck (d)), p (c.engine.params (d)), st (c.engine.state (d)),
      overview (c, d), platter (c, d)
{
    setAccent (*this, accent);
    addAndMakeVisible (overview);
    addAndMakeVisible (platter);

    fxType.addItemList ({ "Eco", "Reverb", "Flanger", T ("Puerta rítmica"), "Phaser", "Bitcrusher", "Repetidor", "Filtro LFO", "Freno", "Ping-pong", "Chorus", T ("Distorsión"), "Autopan", "Ruido (subida)", "Spinback" }, 1);
    fxType.setSelectedId (p.fxType.load() + 1, juce::dontSendNotification);
    fxType.onChange = [this] { (fxSlot == 0 ? p.fxType : p.fx2Type).store (fxType.getSelectedId() - 1); };
    fxType.setTooltip (T ("Efecto de la ranura. MEZCLA = cantidad; PARÁMETRO depende del efecto (ver el manual, capítulo 12)"));
    for (int s = 0; s < 2; ++s)
    {
        auto& t = fxTabs[(size_t) s];
        t.setButtonText ("FX" + juce::String (s + 1));
        t.setWantsKeyboardFocus (false);
        t.getProperties().set ("fontSize", 10); t.getProperties().set ("bold", true);
        setAccent (t, colours::line.brighter (0.3f));
        t.setTooltip (T ("Cada plato tiene dos efectos a la vez: elige cuál ver y ajustar"));
        t.onClick = [this, s] { fxSlot = s; bindFxSlot(); };
        addAndMakeVisible (t);
    }
    addAndMakeVisible (fxType);

    makeButton (fxOn, T ("APAGADO"), T ("Encender o apagar el efecto elegido (solo suena cuando dice «● ACTIVO»)"), true).onClick = [this] { auto& o = fxSlot == 0 ? p.fxOn : p.fx2On; o.store (! o.load()); };
    fxMix.slider.bind (&p.fxMix, 0.0, 1.0, 0.5);
    fxParam.slider.bind (&p.fxParam, 0.0, 1.0, 0.5);
    setAccent (fxMix.slider, accent); setAccent (fxParam.slider, accent);
    addAndMakeVisible (fxMix); addAndMakeVisible (fxParam);

    for (int i = 0; i < kNumHotcues; ++i)
    {
        auto& b = hot[(size_t) i];
        makeButton (b, juce::String (i + 1), T ("Hot cue ") + juce::String (i + 1) + T (": clic para guardar o saltar · clic derecho o Mayús+clic para borrar"), true);
        setAccent (b, colours::hot.darker (0.25f));
        b.onPress = [this, i] { send (CmdType::Pad, i); };
        b.onRelease = [this] { send (CmdType::PadUp); };
        b.onSecondary = [this, i] { if (p.padMode.load() == PadCues) send (CmdType::HotcueClear, i); };
    }

    for (auto* t : { &tabCues, &tabStems })
    {
        t->setWantsKeyboardFocus (false);
        t->getProperties().set ("fontSize", 10);
        t->getProperties().set ("bold", true);
        setAccent (*t, colours::line.brighter (0.3f));
        addAndMakeVisible (*t);
    }
    tabCues.setTooltip (T ("Pads de actuación. Si ya se ven, clic para elegir qué hacen: hot cues, redoble (roll), slicer, bucles o sampler"));
    p.padMode.store (juce::jlimit (0, kNumPadModes - 1, ctx.props.getUserSettings()->getIntValue ("padMode" + juce::String (deck), 0)));
    if (const auto demo = juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_PADMODE", {}); demo.isNotEmpty())   // capturas del manual
        p.padMode.store (juce::jlimit (0, kNumPadModes - 1, demo.getIntValue() + deck) % kNumPadModes);
    updatePadLabels();
    tabStems.setTooltip (T ("Pads de stems: silencia o aísla voz, melodía, bajo y batería"));
    tabCues.onClick  = [this]
    {
        // primer clic: muestra los pads; si ya se ven, elige qué hacen (hot cues, redoble, slicer, bucles, sampler)
        if (showStems) { showStems = false; resized(); repaint(); return; }
        juce::PopupMenu m;
        m.addSectionHeader (T ("Qué hacen los pads"));
        const char* names[] = { "Hot cues (guardar y saltar a puntos)", "Redoble (roll): repite un trozo mientras lo aprietas",
                                "Slicer: los 8 tiempos que suenan, uno por pad", "Bucles de tamaño fijo (1/8 a 16 tiempos)",
                                "Sampler: dispara los 8 sonidos del sampler" };
        for (int k = 0; k < kNumPadModes; ++k) m.addItem (k + 1, T (names[k]), true, p.padMode.load() == k);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&tabCues), [this, safe = juce::Component::SafePointer<DeckView> (this)] (int r)
        {
            if (safe == nullptr || r <= 0) return;
            send (CmdType::PadUp);
            p.padMode.store (r - 1);
            ctx.props.getUserSettings()->setValue ("padMode" + juce::String (deck), r - 1);
            updatePadLabels();
        });
    };
    tabStems.onClick = [this] { showStems = true;  resized(); repaint(); };
    static const char* stemNames[] = { "VOZ", "MELODÍA", "BAJO", "BATERÍA", "ACAPELLA", "INSTRUM." };
    static const char* stemTips[] = { "Voz: activar / silenciar", "Melodía (todo lo que no es voz, bajo ni batería)", "Bajo: activar / silenciar",
                                      "Batería: activar / silenciar", "Solo la voz (otra vez: todo)", "Todo menos la voz (otra vez: todo)" };
    for (int i = 0; i < 6; ++i)
    {
        auto& b = stemPads[(size_t) i];
        makeButton (b, T (stemNames[i]), T (stemTips[i]), true);
        b.getProperties().set ("fontSize", 10.5f);
        setAccent (b, i < 4 ? accent.darker (0.15f) : colours::loop.darker (0.35f));
        b.onClick = [this, i] { setStemPreset (i); };
    }

    makeButton (halfBpm, T ("½"), T ("El BPM detectado está al doble: dividir entre 2")).onClick = [this] { send (CmdType::BpmScale, 0.5); };
    makeButton (dblBpm, T ("×2"), T ("El BPM detectado está a la mitad: multiplicar por 2")).onClick = [this] { send (CmdType::BpmScale, 2.0); };
    halfBpm.getProperties().set ("fontSize", 11); dblBpm.getProperties().set ("fontSize", 11);

    pitch.setSliderStyle (juce::Slider::LinearVertical);
    pitch.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    pitch.bind (&p.pitch, -p.pitchRange.load(), p.pitchRange.load(), 0.0);
    pitch.getProperties().set ("bipolar", true);
    setAccent (pitch, accent);
    pitch.setTooltip (T ("Velocidad (pitch). Doble clic: volver a 0"));
    addAndMakeVisible (pitch);

    makeButton (bendDown, T ("−"), T ("Frenar un poco mientras se mantiene pulsado"), true);
    makeButton (bendUp, "+", T ("Acelerar un poco mientras se mantiene pulsado"), true);
    bendDown.onPress = [this] { p.bend.store (-0.04f); };
    bendUp.onPress   = [this] { p.bend.store (0.04f); };
    bendDown.onRelease = bendUp.onRelease = [this] { p.bend.store (0.0f); };

    makeButton (pitchRange, "8%", T ("Rango del pitch: ±8 %, ±16 % o ±50 %")).onClick = [this]
    {
        const float r = p.pitchRange.load();
        const float nr = r < 9 ? 16.0f : (r < 17 ? 50.0f : 8.0f);
        p.pitchRange.store (nr);
        p.pitch.store (juce::jlimit (-nr, nr, p.pitch.load()));
    };
    pitchRange.getProperties().set ("fontSize", 11);
    makeButton (keylock, "KEY", T ("Key lock: cambiar la velocidad sin cambiar el tono")).onClick = [this] { p.keylock.store (! p.keylock.load()); };
    keylock.getProperties().set ("fontSize", 11);

    makeButton (loopIn, "IN", T ("Inicio de loop manual")).onClick = [this] { send (CmdType::LoopIn); };
    makeButton (loopOut, "OUT", T ("Fin de loop manual (o salir del loop)")).onClick = [this] { send (CmdType::LoopOut); };
    makeButton (loopHalf, T ("‹"), T ("Loop más corto")).onClick = [this] { send (CmdType::LoopHalf); };
    makeButton (loopLen, "4", T ("Activar o quitar un loop del tamaño indicado (en tiempos)"), true).onClick = [this] { send (CmdType::LoopAuto); };
    makeButton (loopDbl, T ("›"), T ("Loop más largo")).onClick = [this] { send (CmdType::LoopDouble); };
    setAccent (loopIn, colours::loop.darker (0.3f)); setAccent (loopOut, colours::loop.darker (0.3f)); setAccent (loopLen, colours::loop.darker (0.3f));

    makeButton (cue, "CUE", T ("CUE: parado, marca el punto y mantenlo para escuchar · sonando, vuelve al punto"), true);
    setAccent (cue, colours::cue.darker (0.2f));
    cue.onPress = [this] { send (CmdType::CueDown); };
    cue.onRelease = [this] { send (CmdType::CueUp); };
    makeButton (play, T ("▶  ❚❚"), "Reproducir / pausar", true).onClick = [this] { send (CmdType::TogglePlay); };
    makeButton (sync, "SYNC", T ("Igualar tempo y golpes con el otro plato"), true).onClick = [this] { if (ctx.syncDeck) ctx.syncDeck (deck); else send (CmdType::Sync); };
    // el atajo de teclado, visible en el globo de ayuda (platos de la izquierda: Q W E R; derecha: P O I U)
    {
        const bool left = deck % 2 == 0;
        auto key = [] (juce::Button& b, const char* k) { b.setTooltip (b.getTooltip() + T ("   ·   tecla: ") + T (k)); };
        key (play, left ? "Q" : "P"); key (cue, left ? "W" : "O"); key (sync, left ? "E" : "I"); key (loopLen, left ? "R" : "U");
    }
}

juce::TextButton& DeckView::makeButton (juce::TextButton& b, const juce::String& text, const juce::String& tip, bool bold)
{
    b.setButtonText (text);
    b.setTooltip (tip);
    b.setWantsKeyboardFocus (false);
    b.getProperties().set ("bold", bold);
    setAccent (b, accent);
    addAndMakeVisible (b);
    return b;
}

void DeckView::resizedCompact()
{
    // plato compacto (4 platos a la vista): sin el disco giratorio; todo lo demás en tres filas
    const bool mirror = deck % 2 == 1;
    auto r = getLocalBounds().reduced (6);
    headerArea = r.removeFromTop (44);
    auto h = headerArea;
    letterArea = mirror ? h.removeFromRight (26) : h.removeFromLeft (26);
    if (mirror) h.removeFromRight (6); else h.removeFromLeft (6);
    infoArea = h;
    {
        auto meta = infoArea.reduced (8, 4).removeFromBottom (18);
        dblBpm.setBounds (meta.removeFromRight (28));
        meta.removeFromRight (92);
        halfBpm.setBounds (meta.removeFromRight (28));
    }
    r.removeFromTop (4);
    overview.setBounds (r.removeFromTop (26));
    r.removeFromTop (4);
    platter.setVisible (false);
    for (auto* c : std::initializer_list<juce::Component*> { &fxMix, &fxParam, &bendDown, &bendUp, &pitchRange, &loopHalf, &loopDbl })
        c->setVisible (false);
    // tempo: barra vertical estrecha al lado exterior
    auto pc = mirror ? r.removeFromLeft (40) : r.removeFromRight (40);
    pitchLabelArea = pc.removeFromTop (18);
    keylock.setBounds (pc.removeFromBottom (20).reduced (1, 0));
    pc.removeFromBottom (2);
    pitch.setBounds (pc);
    if (mirror) r.removeFromLeft (4); else r.removeFromRight (4);
    // fila de transporte y loop
    auto footer = r.removeFromBottom (30);
    r.removeFromBottom (4);
    {
        auto tr = footer.removeFromLeft (footer.getWidth() / 2);
        const int w = (tr.getWidth() - 8) / 3;
        cue.setBounds (tr.removeFromLeft (w)); tr.removeFromLeft (4);
        play.setBounds (tr.removeFromLeft (w)); tr.removeFromLeft (4);
        sync.setBounds (tr);
        footer.removeFromLeft (6);
        loopLabelArea = footer.removeFromLeft (30);
        const int lw = (footer.getWidth() - 8) / 3;
        loopIn.setBounds (footer.removeFromLeft (lw)); footer.removeFromLeft (4);
        loopOut.setBounds (footer.removeFromLeft (lw)); footer.removeFromLeft (4);
        loopLen.setBounds (footer);
    }
    // efecto y pads (una fila de 4)
    auto row = r.removeFromTop (juce::jmin (26, r.getHeight() / 2 - 2));
    fxLabelArea = {};
    hotLabelArea = {};
    {
        auto fx = row.removeFromLeft (row.getWidth() * 45 / 100);
        fxOn.setBounds (fx.removeFromRight (76)); fx.removeFromRight (4);
        fxType.setBounds (fx);
        row.removeFromLeft (6);
        auto tabs = row;
        tabStems.setBounds (tabs.removeFromRight (50)); tabs.removeFromRight (3);
        tabCues.setBounds (tabs.removeFromRight (44));
        fxTabs[0].setBounds (tabs.removeFromLeft (40)); tabs.removeFromLeft (3);
        fxTabs[1].setBounds (tabs.removeFromLeft (40));
    }
    r.removeFromTop (4);
    const int pw = (r.getWidth() - 3 * 5) / 4, ph = juce::jmin (30, r.getHeight());
    // los 8 pads en una fila (el slicer y el redoble necesitan los 8); si no caben, los 4 primeros
    const bool eight = r.getWidth() >= 8 * 34 + 7 * 3;
    const int pw8 = (r.getWidth() - 7 * 3) / 8;
    for (int i = 0; i < kNumHotcues; ++i)
    {
        hot[(size_t) i].setVisible (! showStems && (eight || i < 4));
        if (eight) hot[(size_t) i].setBounds (r.getX() + i * (pw8 + 3), r.getY(), pw8, ph);
        else       hot[(size_t) i].setBounds (r.getX() + (i % 4) * (pw + 5), r.getY(), pw, ph);
    }
    for (int i = 0; i < 6; ++i)
    {
        stemPads[(size_t) i].setVisible (showStems && i < 4);
        stemPads[(size_t) i].setBounds (r.getX() + (i % 4) * (pw + 5), r.getY(), pw, ph);
    }
}

void DeckView::resized()
{
    compact = getHeight() < 260;
    if (compact) { resizedCompact(); return; }
    platter.setVisible (true);
    for (auto* c : std::initializer_list<juce::Component*> { &fxMix, &fxParam, &bendDown, &bendUp, &pitchRange, &loopHalf, &loopDbl })
        c->setVisible (true);
    const bool mirror = deck % 2 == 1;
    auto r = getLocalBounds().reduced (8);
    headerArea = r.removeFromTop (48);
    auto h = headerArea;
    letterArea = mirror ? h.removeFromRight (28) : h.removeFromLeft (28);
    if (mirror) h.removeFromRight (8); else h.removeFromLeft (8);
    infoArea = h;
    {
        auto meta = infoArea.reduced (8, 4).removeFromBottom (20);
        dblBpm.setBounds (meta.removeFromRight (28));
        meta.removeFromRight (92);
        halfBpm.setBounds (meta.removeFromRight (28));
    }
    r.removeFromTop (6);
    overview.setBounds (r.removeFromTop (38));
    r.removeFromTop (6);

    auto footer = r.removeFromBottom (40);
    r.removeFromBottom (6);
    {
        // mismo orden de lectura en los dos platos; solo cambia el lado
        const bool compact = footer.getWidth() < 520;
        const int lbl = compact ? 34 : 40, wIn = compact ? 34 : 40, wOut = compact ? 40 : 44, wLen = compact ? 38 : 46;
        const int loopW = lbl + 4 + wIn + 4 + wOut + 4 + 24 + 4 + wLen + 4 + 24;
        auto loopArea = mirror ? footer.removeFromRight (loopW) : footer.removeFromLeft (loopW);
        loopLabelArea = loopArea.removeFromLeft (lbl);
        loopArea.removeFromLeft (4);
        for (auto [c, w] : { std::pair<juce::Component*, int> { &loopIn, wIn }, { &loopOut, wOut }, { &loopHalf, 24 }, { &loopLen, wLen }, { &loopDbl, 24 } })
        {
            c->setBounds (loopArea.removeFromLeft (w));
            loopArea.removeFromLeft (4);
        }
        const int wc = compact ? 58 : 70, wp = compact ? 70 : 84;
        const int trW = wc + 6 + wp + 6 + wc;
        auto tr = mirror ? footer.removeFromLeft (trW) : footer.removeFromRight (trW);
        cue.setBounds (tr.removeFromLeft (wc)); tr.removeFromLeft (6);
        play.setBounds (tr.removeFromLeft (wp)); tr.removeFromLeft (6);
        sync.setBounds (tr);
    }

    auto body = r;
    auto side = mirror ? body.removeFromRight (196) : body.removeFromLeft (196);
    auto pc = mirror ? body.removeFromLeft (70) : body.removeFromRight (70);
    {
        fxLabelArea = side.removeFromTop (16);
        {
            auto tabs = fxLabelArea;
            fxTabs[1].setBounds (tabs.removeFromRight (40)); tabs.removeFromRight (3);
            fxTabs[0].setBounds (tabs.removeFromRight (40));
        }
        side.removeFromTop (2);
        auto row = side.removeFromTop (28);
        fxOn.setBounds (row.removeFromRight (76));
        row.removeFromRight (6);
        fxType.setBounds (row);
        side.removeFromTop (2);
        auto knobs = side.removeFromTop (54);
        fxMix.setBounds (knobs.removeFromLeft (knobs.getWidth() / 2));
        fxParam.setBounds (knobs);
        side.removeFromTop (2);
        hotLabelArea = side.removeFromTop (18);
        {
            auto tabs = hotLabelArea.withTrimmedTop (1);
            tabStems.setBounds (tabs.removeFromRight (50));
            tabs.removeFromRight (3);
            tabCues.setBounds (tabs.removeFromRight (44));
        }
        side.removeFromTop (3);
        // en pantallas bajas se muestra una sola fila
        const int rows = side.getHeight() >= 2 * 22 + 5 ? 2 : 1;
        const int pw = (side.getWidth() - 3 * 5) / 4, ph = juce::jlimit (16, 30, (side.getHeight() - 5 * (rows - 1)) / rows);
        for (int i = 0; i < kNumHotcues; ++i)
        {
            hot[(size_t) i].setVisible (! showStems && i / 4 < rows);
            hot[(size_t) i].setBounds (side.getX() + (i % 4) * (pw + 5), side.getY() + (i / 4) * (ph + 5), pw, ph);
        }
        for (int i = 0; i < 4; ++i)
        {
            stemPads[(size_t) i].setVisible (showStems);
            stemPads[(size_t) i].setBounds (side.getX() + i * (pw + 5), side.getY(), pw, ph);
        }
        const int hw = (side.getWidth() - 5) / 2;
        for (int i = 4; i < 6; ++i)
        {
            stemPads[(size_t) i].setVisible (showStems && rows > 1);
            stemPads[(size_t) i].setBounds (side.getX() + (i - 4) * (hw + 5), side.getY() + ph + 5, hw, ph);
        }
    }
    {
        pitchLabelArea = pc.removeFromTop (22);
        auto bottom = pc.removeFromBottom (22);
        pitchRange.setBounds (bottom.removeFromLeft (bottom.getWidth() / 2).reduced (1, 0));
        keylock.setBounds (bottom.reduced (1, 0));
        pc.removeFromBottom (4);
        auto bend = pc.removeFromBottom (24);
        bendDown.setBounds (bend.removeFromLeft (bend.getWidth() / 2).reduced (1, 0));
        bendUp.setBounds (bend.reduced (1, 0));
        pc.removeFromBottom (4);
        pc.removeFromTop (4);
        pitch.setBounds (pc);
    }
    const int s = juce::jmin (body.getWidth() - 12, body.getHeight());
    platter.setBounds (body.withSizeKeepingCentre (s, s));
}

void DeckView::paint (juce::Graphics& g)
{
    auto b = getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (colours::panel);
    g.fillRoundedRectangle (b, 8.0f);
    g.setColour (colours::line);
    g.drawRoundedRectangle (b, 8.0f, 1.0f);

    // letra del plato
    g.setColour (accent);
    g.fillRoundedRectangle (letterArea.toFloat(), 4.0f);
    g.setColour (juce::Colours::white);
    g.setFont (uiFont (16.0f, true));
    g.drawText (juce::String (deckLetter (deck)), letterArea, juce::Justification::centred);

    // información de la canción
    g.setColour (colours::well);
    g.fillRoundedRectangle (infoArea.toFloat(), 4.0f);
    g.setColour (colours::line);
    g.drawRoundedRectangle (infoArea.toFloat(), 4.0f, 1.0f);
    auto info = infoArea.reduced (8, 4);
    auto top = info.removeFromTop (20);
    auto track = ctx.engine.getTrack (deck);
    g.setFont (uiFont (14.5f, true));
    if (loadingText.isNotEmpty())
    {
        g.setColour (colours::dim);
        g.drawText (loadingText, top, juce::Justification::centredLeft, true);
    }
    else if (track != nullptr)
    {
        g.setColour (colours::text);
        const auto title = track->title;
        const int tw = juce::GlyphArrangement::getStringWidthInt (uiFont (14.5f, true), title);
        g.drawText (title, top, juce::Justification::centredLeft, true);
        if (track->artist.isNotEmpty() && tw + 30 < top.getWidth())
        {
            g.setColour (colours::dim);
            g.setFont (uiFont (13.0f));
            g.drawText (T ("  ·  ") + track->artist, top.withTrimmedLeft (tw), juce::Justification::centredLeft, true);
        }
    }
    else
    {
        g.setColour (colours::dim);
        g.drawText (T ("Arrastra una canción aquí"), top, juce::Justification::centredLeft, true);
    }

    auto meta = info.removeFromBottom (20);
    const double pos = ctx.displayPos[(size_t) deck], dur = st.duration.load();
    g.setFont (uiFont (13.0f));
    g.setColour (colours::text);
    g.drawText (formatTime (pos), meta.removeFromLeft (60), juce::Justification::centredLeft);
    if (p.vinylOn.load())
    {
        g.setColour (colours::cue);
        g.setFont (uiFont (11.0f, true));
        g.drawText (T ("● VINILO"), meta.removeFromLeft (66), juce::Justification::centredLeft);
        g.setFont (uiFont (13.0f));
    }
    else if (track != nullptr && track->isLive())
    {
        g.setColour (colours::rec);
        g.setFont (uiFont (11.0f, true));
        g.drawText (T ("● EN DIRECTO"), meta.removeFromLeft (92), juce::Justification::centredLeft);
        g.setFont (uiFont (13.0f));
    }
    else
    {
        g.setColour (colours::dim);
        g.drawText ("-" + formatTime (dur - pos), meta.removeFromLeft (66), juce::Justification::centredLeft);
    }
    // tono: − y + a la vista (un semitono abajo/arriba, sin cambiar la velocidad); clic en el texto: más opciones
    keyMinus = keyPlus = {};
    keyArea = meta.removeFromLeft (track != nullptr && ! track->isLive() ? 132 : 92);
    if (track != nullptr && ! track->isLive())
    {
        keyMinus = keyArea.removeFromLeft (18).withSizeKeepingCentre (18, 18);
        keyPlus = keyArea.removeFromRight (18).withSizeKeepingCentre (18, 18);
        keyArea.reduce (4, 0);
        const int shift = (int) std::lround (p.keyShift.load());
        for (auto [r, t] : { std::pair { keyMinus, juce::String ("-") }, std::pair { keyPlus, juce::String ("+") } })
        {
            // con el color del plato (azul A, rojo B…), para que se vean como botones
            g.setColour (accent.withAlpha (shift != 0 ? 0.95f : 0.75f));
            g.fillRoundedRectangle (r.toFloat(), 3.0f);
            g.setColour (juce::Colours::white);
            g.setFont (uiFont (14.0f, true));
            g.drawText (t, r, juce::Justification::centred);
        }
        g.setFont (uiFont (13.0f));
        g.setColour (shift != 0 ? colours::cue : colours::text.withAlpha (0.85f));
        const auto sh = shift != 0 ? (shift > 0 ? " +" : " ") + juce::String (shift) : juce::String();
        if (track->analysis.key >= 0)
        {
            const int ek = effectiveKey (ctx.engine, deck);
            g.drawText (keyCamelot (ek) + "  " + keyName (ek) + sh, keyArea, juce::Justification::centredLeft, true);
        }
        else g.drawText (T ("tono") + (shift != 0 ? sh : juce::String (" 0")), keyArea, juce::Justification::centredLeft, true);
    }
    meta.removeFromRight (28);
    auto bpmBox = meta.removeFromRight (92);
    bpmArea = bpmBox;
    auto& bpmAreaRef = bpmBox;
    const double bpm = st.bpm.load() * st.tempo.load();
    g.setColour (colours::text);
    g.setFont (uiFont (15.0f, true));
    g.drawText (ctx.hideBpm ? juce::String ("?") : (bpm > 0 ? juce::String (bpm, 2) : juce::String ("---")), bpmAreaRef.removeFromLeft (58), juce::Justification::centredRight);
    g.setColour (colours::dim);
    g.setFont (uiFont (11.0f));
    g.drawText (st.gridVariable.load() ? T (" BPM ~") : juce::String (" BPM"), bpmAreaRef, juce::Justification::centredLeft);

    // etiquetas de secciones
    g.setFont (uiFont (10.0f, true));
    g.setColour (colours::dim);
    g.drawText ("EFECTO", fxLabelArea, juce::Justification::centredLeft);
    {
        auto lab = hotLabelArea.withTrimmedRight (100);
        if (showStems)
        {
            const auto& stTxt = ctx.stemStatus[(size_t) deck];
            g.setColour (stTxt.startsWith ("Stems") ? colours::dim : colours::cue);
            g.drawText (stTxt.isEmpty() ? juce::String ("STEMS") : stTxt.toUpperCase(), lab, juce::Justification::centredLeft, true);
            g.setColour (colours::dim);
        }
        else g.drawText ("HOT CUES", lab, juce::Justification::centredLeft);
    }
    g.drawText ("LOOP", loopLabelArea, juce::Justification::centred);

    // valor del pitch
    const float pv = p.pitch.load();
    g.setColour (colours::well);
    g.fillRoundedRectangle (pitchLabelArea.toFloat().reduced (1), 3.0f);
    g.setColour (std::abs (pv) < 0.005f ? colours::dim : colours::text);
    g.setFont (uiFont (12.0f, true));
    g.drawText ((pv >= 0 ? "+" : "") + juce::String (pv, 2) + "%", pitchLabelArea, juce::Justification::centred);
}

void DeckView::paintOverChildren (juce::Graphics& g)
{
    if (! dragOver) return;
    g.setColour (accent.withAlpha (0.18f));
    g.fillRoundedRectangle (getLocalBounds().toFloat().reduced (2), 8.0f);
    g.setColour (accent);
    g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (2), 8.0f, 2.0f);
}

void DeckView::refresh()
{
    play.setToggleState (st.playing.load(), juce::dontSendNotification);
    cue.setToggleState (st.atCue.load(), juce::dontSendNotification);
    {
        // que se vea sin dudas si el efecto suena: «APAGADO» en gris o «● ACTIVO» con el color del plato
        const bool on = (fxSlot == 0 ? p.fxOn : p.fx2On).load();
        fxOn.setToggleState (on, juce::dontSendNotification);
        const auto txt = on ? T ("● ACTIVO") : T ("APAGADO");
        if (fxOn.getButtonText() != txt) fxOn.setButtonText (txt);
    }
    for (int s = 0; s < 2; ++s)
        fxTabs[(size_t) s].setToggleState (fxSlot == s, juce::dontSendNotification);
    fxTabs[0].setButtonText (p.fxOn.load() ? T ("FX1 ●") : juce::String ("FX1"));
    fxTabs[1].setButtonText (p.fx2On.load() ? T ("FX2 ●") : juce::String ("FX2"));
    keylock.setToggleState (p.keylock.load(), juce::dontSendNotification);
    {
        const int t = (fxSlot == 0 ? p.fxType : p.fx2Type).load() + 1;
        if (fxType.getSelectedId() != t) fxType.setSelectedId (t, juce::dontSendNotification);
    }

    const bool loopOn = st.loopActive.load();
    loopLen.setToggleState (loopOn, juce::dontSendNotification);
    loopOut.setToggleState (loopOn, juce::dontSendNotification);
    loopIn.setToggleState (st.loopInSet.load() && ! loopOn, juce::dontSendNotification);
    const double size = kLoopSizes[(size_t) juce::jlimit (0, (int) kLoopSizes.size() - 1, st.loopIndex.load())];
    const auto sizeText = size >= 1 ? juce::String ((int) size) : "1/" + juce::String ((int) std::lround (1.0 / size));
    if (loopLen.getButtonText() != sizeText) loopLen.setButtonText (sizeText);
    if (p.padMode.load() != shownPadMode) updatePadLabels();
    for (int i = 0; i < kNumHotcues; ++i)
    {
        bool lit = false;
        switch (shownPadMode)
        {
            case PadCues:     lit = st.hotcues[(size_t) i].load() >= 0; break;
            case PadLoopMode: lit = loopOn && std::abs (kLoopSizes[(size_t) juce::jlimit (0, (int) kLoopSizes.size() - 1, st.loopIndex.load())] - kPadLoopSizes[(size_t) i]) < 1e-6; break;
            default:          lit = hot[(size_t) i].isDown(); break;
        }
        hot[(size_t) i].setToggleState (lit, juce::dontSendNotification);
    }
    {
        auto tr = ctx.engine.getTrack (deck);
        const bool ready = tr != nullptr && tr->stems.load() != nullptr;
        const float v = p.stem[0].load(), dr = p.stem[1].load(), b = p.stem[2].load(), o = p.stem[3].load();
        const bool on[6] = { v > 0.5f, o > 0.5f, b > 0.5f, dr > 0.5f,
                             v > 0.5f && o < 0.5f && b < 0.5f && dr < 0.5f, v < 0.5f && o > 0.5f && b > 0.5f && dr > 0.5f };
        for (int i = 0; i < 6; ++i)
        {
            stemPads[(size_t) i].setEnabled (ready);
            stemPads[(size_t) i].setToggleState (ready && on[i], juce::dontSendNotification);
        }
        // vista esencial: sin los pads de STEMS (siguen en el clic derecho de la canción)
        if (ctx.essentialView && showStems) { showStems = false; resized(); }
        tabStems.setVisible (! ctx.essentialView);
        tabCues.setToggleState (! showStems, juce::dontSendNotification);
        tabStems.setToggleState (showStems, juce::dontSendNotification);
    }

    auto& o = ctx.engine.state (ctx.partnerDeck (deck));
    bool synced = false;
    if (st.bpm.load() > 0 && o.bpm.load() > 0)
    {
        const double r = (o.bpm.load() * o.tempo.load()) / (st.bpm.load() * st.tempo.load());
        for (double k : { 0.5, 1.0, 2.0 }) synced = synced || std::abs (r - k) < 0.0015 * k;
    }
    sync.setToggleState (synced, juce::dontSendNotification);

    const float range = p.pitchRange.load();
    if (std::abs (pitch.getMaximum() - range) > 0.01) pitch.setRange (-range, range, 0.0);
    const auto rangeText = juce::String ((int) range) + "%";
    if (pitchRange.getButtonText() != rangeText) pitchRange.setButtonText (rangeText);
    pitch.refresh();
    fxMix.slider.refresh(); fxParam.slider.refresh();

    const int serial = st.trackSerial.load();
    if (serial != lastSerial && ctx.engine.getTrack (deck) != nullptr) { lastSerial = serial; loadingText.clear(); }

    repaint (headerArea);
    repaint (pitchLabelArea);
    overview.repaint();
    platter.repaint();
}

void DeckView::bindFxSlot()
{
    fxMix.slider.bind (fxSlot == 0 ? &p.fxMix : &p.fx2Mix, 0.0, 1.0, 0.5);
    fxParam.slider.bind (fxSlot == 0 ? &p.fxParam : &p.fx2Param, 0.0, 1.0, 0.5);
    refresh();
}

void DeckView::setStemPreset (int i)
{
    auto& s = p.stem;   // 0 voz, 1 batería, 2 bajo, 3 melodía
    auto set = [&s] (float v, float d, float b, float o) { s[0].store (v); s[1].store (d); s[2].store (b); s[3].store (o); };
    const bool acapella = s[0].load() > 0.5f && s[1].load() < 0.5f && s[2].load() < 0.5f && s[3].load() < 0.5f;
    const bool instrumental = s[0].load() < 0.5f && s[1].load() > 0.5f && s[2].load() > 0.5f && s[3].load() > 0.5f;
    switch (i)
    {
        case 0: s[0].store (s[0].load() > 0.5f ? 0.0f : 1.0f); break;
        case 1: s[3].store (s[3].load() > 0.5f ? 0.0f : 1.0f); break;
        case 2: s[2].store (s[2].load() > 0.5f ? 0.0f : 1.0f); break;
        case 3: s[1].store (s[1].load() > 0.5f ? 0.0f : 1.0f); break;
        case 4: if (acapella) set (1, 1, 1, 1); else set (1, 0, 0, 0); break;
        case 5: if (instrumental) set (1, 1, 1, 1); else set (0, 1, 1, 1); break;
        default: break;
    }
}

void DeckView::mouseDown (const juce::MouseEvent& e)
{
    if (keyMinus.contains (e.getPosition()) || keyPlus.contains (e.getPosition()))
    {
        const float d = keyPlus.contains (e.getPosition()) ? 1.0f : -1.0f;
        const float ns = juce::jlimit (-6.0f, 6.0f, std::round (p.keyShift.load()) + d);
        p.keyShift.store (ns);
        ctx.notify (T ("Tono del plato ") + juce::String::charToString ((juce::juce_wchar) ('A' + deck)) + ": "
                    + (ns == 0.0f ? T ("original") : (ns > 0 ? "+" : "") + juce::String ((int) ns) + T (" semitonos")) + T (" (la velocidad no cambia)"));
        repaint();
    }
    else if (keyArea.contains (e.getPosition())) showKeyMenu();
    else if (bpmArea.contains (e.getPosition())) showBpmMenu();
}

void DeckView::keyMatch()
{
    const int other = ctx.partnerDeck (deck);
    const int mine = effectiveKey (ctx.engine, deck), theirs = effectiveKey (ctx.engine, other);
    if (mine < 0 || theirs < 0) { ctx.notify (T ("Hace falta conocer la tonalidad de las dos canciones")); return; }
    auto majorEquiv = [] (int k) { return k >= 12 ? (k % 12 + 3) % 12 : k; };   // relativo mayor (8A ≡ 8B)
    int d = majorEquiv (theirs) - majorEquiv (mine);
    d = ((d % 12) + 12) % 12;
    if (d > 6) d -= 12;
    const float ns = juce::jlimit (-6.0f, 6.0f, (float) std::lround (p.keyShift.load()) + (float) d);
    p.keyShift.store (ns);
    ctx.notify (T ("Tono ajustado ") + (ns > 0 ? "+" : "") + juce::String ((int) ns) + T (" semitonos para encajar con el otro plato"));
}

void DeckView::showKeyMenu()
{
    juce::PopupMenu m;
    m.addSectionHeader (T ("Tonalidad"));
    m.addItem (T ("Igualar con el otro plato (key match)"), [this] { keyMatch(); });
    m.addItem (T ("Subir un semitono"), [this] { p.keyShift.store (juce::jmin (6.0f, std::round (p.keyShift.load()) + 1.0f)); });
    m.addItem (T ("Bajar un semitono"), [this] { p.keyShift.store (juce::jmax (-6.0f, std::round (p.keyShift.load()) - 1.0f)); });
    m.addItem (T ("Tono original"), std::abs (p.keyShift.load()) > 0.01f, false, [this] { p.keyShift.store (0.0f); });
    m.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (localAreaToGlobal (keyArea)));
}

void DeckView::showBpmMenu()
{
    if (ctx.engine.getTrack (deck) == nullptr) return;
    juce::PopupMenu m;
    m.addSectionHeader (T ("Tempo y rejilla"));
    m.addItem (T ("El compás empieza aquí (alinear rejilla)"), [this] { send (CmdType::SetDownbeat); });
    m.addItem (T ("Mover rejilla 10 ms a la izquierda"), [this] { send (CmdType::GridShift, -0.010); });
    m.addItem (T ("Mover rejilla 10 ms a la derecha"), [this] { send (CmdType::GridShift, 0.010); });
    m.addSeparator();
    m.addItem (T ("Dividir BPM entre 2"), [this] { send (CmdType::BpmScale, 0.5); });
    m.addItem (T ("Multiplicar BPM por 2"), [this] { send (CmdType::BpmScale, 2.0); });
    m.addItem (T ("Escribir el BPM…"), [this]
    {
        auto* w = new juce::AlertWindow (T ("BPM de la canción"), T ("Escribe el tempo original (por ejemplo 124 o 127,95):"), juce::MessageBoxIconType::NoIcon, this);
        w->addTextEditor ("bpm", juce::String (st.bpm.load(), 2));
        w->addButton ("Aceptar", 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton ("Cancelar", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        juce::Component::SafePointer<DeckView> safe (this);
        w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w] (int r)
        {
            if (r == 1 && safe != nullptr)
            {
                const double v = w->getTextEditorContents ("bpm").replaceCharacter (',', '.').getDoubleValue();
                if (v >= 30 && v <= 300) safe->send (CmdType::SetBpm, v);
                else safe->ctx.notify (T ("BPM no válido (debe estar entre 30 y 300)"));
            }
        }), true);
    });
    m.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (localAreaToGlobal (bpmArea)));
}

bool DeckView::isInterestedInDragSource (const SourceDetails& d)
{
    return d.description.toString().startsWith ("tracks:");
}

void DeckView::itemDropped (const SourceDetails& d)
{
    dragOver = false; repaint();
    const auto path = d.description.toString().fromFirstOccurrenceOf ("tracks:", false, false).upToFirstOccurrenceOf ("\n", false, false);
    if (path.isNotEmpty()) ctx.loadFile (deck, juce::File (path));
}

void DeckView::filesDropped (const juce::StringArray& files, int, int)
{
    dragOver = false; repaint();
    for (const auto& f : files)
        if (isSupportedAudioFile (juce::File (f))) { ctx.loadFile (deck, juce::File (f)); return; }
    ctx.notify (T ("Ese archivo no es un formato de audio compatible"));
}
} // namespace torna

namespace torna
{
void DeckView::updatePadLabels()
{
    shownPadMode = p.padMode.load();
    static const char* modeTab[] = { "CUES", "ROLL", "SLICER", "LOOP", "SAMPLER" };
    tabCues.setButtonText (modeTab[juce::jlimit (0, kNumPadModes - 1, shownPadMode)]);
    auto frac = [] (double b) { return b >= 1 ? juce::String ((int) b) : "1/" + juce::String ((int) std::lround (1.0 / b)); };
    const juce::Colour modeColour[] = { colours::hot.darker (0.25f), colours::rec.darker (0.2f), colours::deckC.darker (0.2f), colours::loop.darker (0.2f), colours::deckD.darker (0.2f) };
    for (int i = 0; i < kNumHotcues; ++i)
    {
        auto& b = hot[(size_t) i];
        juce::String text, tip;
        switch (shownPadMode)
        {
            case PadRollMode:    text = frac (kRollSizes[(size_t) i]); tip = T ("Redoble de ") + text + T (" de tiempo mientras lo aprietas; al soltar, la canción sigue donde iba"); break;
            case PadSlicerMode:  text = juce::String (i + 1); tip = T ("Slicer: toca el tiempo ") + text + T (" de los 2 compases que suenan; al soltar, la canción sigue donde iba"); break;
            case PadLoopMode:    text = frac (kPadLoopSizes[(size_t) i]); tip = T ("Bucle de ") + text + T (" tiempo(s); otra vez el mismo pad para salir"); break;
            case PadSamplerMode: text = "S" + juce::String (i + 1); tip = T ("Dispara el sonido ") + juce::String (i + 1) + T (" del sampler"); break;
            default:             text = juce::String (i + 1); tip = T ("Hot cue ") + text + T (": clic para guardar o saltar · clic derecho o Mayús+clic para borrar"); break;
        }
        b.setButtonText (text);
        b.setTooltip (tip);
        setAccent (b, modeColour[juce::jlimit (0, kNumPadModes - 1, shownPadMode)]);
    }
    repaint();
}
} // namespace torna
