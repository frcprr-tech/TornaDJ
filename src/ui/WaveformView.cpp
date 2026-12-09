#include "WaveformView.h"

namespace torna
{
void drawWaveColumn (juce::Graphics& g, const WaveBin& b, float x, float w, float midY, float halfH, juce::Colour c, float alpha)
{
    const float lo = b.low / 255.0f, mi = b.mid / 255.0f, hi = b.high / 255.0f;
    const float hl = juce::jmax (lo, mi) * halfH;
    g.setColour (c.darker (0.55f).withAlpha (alpha));
    g.fillRect (x, midY - hl, w, hl * 2);
    const float hm = (mi * 0.75f + lo * 0.25f) * halfH;
    g.setColour (c.withAlpha (alpha));
    g.fillRect (x, midY - hm, w, hm * 2);
    const float hh = hi * halfH * 0.85f;
    g.setColour (c.interpolatedWith (juce::Colours::white, 0.75f).withAlpha (alpha * 0.9f));
    g.fillRect (x, midY - hh, w, hh * 2);
}

void WaveformView::paint (juce::Graphics& screen)
{
    // se dibuja en una imagen propia (recorte simple: rápido) y se copia de una vez a la ventana;
    // directamente en la ventana cada rectángulo pasaba por el recorte complejo de JUCE y costaba mucho
    const int w = juce::jmax (1, getWidth()), h = juce::jmax (1, getHeight());
    if (buffer.getWidth() != w || buffer.getHeight() != h) buffer = juce::Image (juce::Image::RGB, w, h, false);
    {
        juce::Graphics g (buffer);
        paintContent (g);
    }
    screen.drawImageAt (buffer, 0, 0);
}

void WaveformView::paintContent (juce::Graphics& g)
{
    g.fillAll (juce::Colour (0xff08090a));
    auto r = getLocalBounds();
    const auto lanes = laneDecks();
    const int n = (int) lanes.size();
    for (int i = 0; i < n; ++i)
    {
        const auto area = i == n - 1 ? r : r.removeFromTop (getHeight() / n);
        paintLane (g, lanes[(size_t) i], area);
        if (i > 0) { g.setColour (juce::Colours::black); g.fillRect (0, area.getY() - 1, getWidth(), 2); }
    }
    // cabezal central
    const float cx = getWidth() * 0.5f;
    g.setColour (juce::Colours::white);
    g.fillRect (cx - 1.0f, 0.0f, 2.0f, (float) getHeight());
    juce::Path tri;
    tri.addTriangle (cx - 6, 0, cx + 6, 0, cx, 7);
    tri.addTriangle (cx - 6, (float) getHeight(), cx + 6, (float) getHeight(), cx, (float) getHeight() - 7);
    g.fillPath (tri);
}

void WaveformView::paintLane (juce::Graphics& g, int deck, juce::Rectangle<int> area)
{
    const auto col = colours::forDeck (deck);
    g.setColour (col.withAlpha (0.06f).overlaidWith (juce::Colour (0xff0b0c0e).withAlpha (0.94f)));
    g.fillRect (area);
    auto track = ctx.engine.getTrack (deck);
    if (track != nullptr && track->isLive())
    {
        g.setColour (colours::rec);
        g.setFont (uiFont (13.0f, true));
        g.drawText (T ("Plato ") + deckLetter (deck) + T (" · ● RADIO EN DIRECTO · ") + track->title, area.reduced (12, 0), juce::Justification::centredLeft, true);
        return;
    }
    if (track == nullptr || track->wave.empty())
    {
        g.setColour (colours::dim.withAlpha (0.6f));
        g.setFont (uiFont (13.0f));
        g.drawText (T ("Plato ") + juce::String (deckLetter (deck)) + T (": arrastra una canción aquí abajo"), area.reduced (12, 0), juce::Justification::centredLeft);
        return;
    }
    auto& st = ctx.engine.state (deck);
    const double pos = ctx.displayPos[(size_t) deck];
    const double tempo = juce::jmax (0.05, st.tempo.load());
    const double sec = secondsVisible * tempo;     // los dos platos se ven a la misma escala de tiempo real
    const float W = (float) area.getWidth();
    const double pxPerSec = W / sec;
    const double t0 = pos - sec * 0.5;
    const float midY = (float) area.getCentreY(), halfH = area.getHeight() * 0.5f - 3.0f;

    // loop
    if (st.loopActive.load())
    {
        const float x0 = (float) ((st.loopStart.load() - t0) * pxPerSec), x1 = (float) ((st.loopEnd.load() - t0) * pxPerSec);
        g.setColour (colours::loop.withAlpha (0.16f));
        g.fillRect (juce::Rectangle<float> (x0, (float) area.getY(), x1 - x0, (float) area.getHeight()).getIntersection (area.toFloat()));
    }
    // rejilla de tiempos
    const double bpm = st.bpm.load();
    if (st.gridVariable.load() && track->analysis.beats.size() >= 2)
    {
        // rejilla variable: cada golpe en su sitio
        const auto& b = track->analysis.beats;
        const double sh = st.gridShift.load();
        const int off = beatgrid::offsetFor (b, track->analysis.bpm, track->analysis.firstBeat) + st.gridBar.load();
        const double k0 = std::floor (beatgrid::indexAt (b, off, t0 - sh));
        for (double k = k0; ; k += 1.0)
        {
            const double t = beatgrid::timeOf (b, off, k) + sh;
            if (t > t0 + sec) break;
            if (t < 0 || t < t0) continue;
            const bool bar = (((long long) k % 4) + 4) % 4 == 0;
            g.setColour (juce::Colours::white.withAlpha (bar ? 0.32f : 0.10f));
            g.fillRect ((float) ((t - t0) * pxPerSec), (float) area.getY(), bar ? 1.5f : 1.0f, (float) area.getHeight());
        }
    }
    else if (bpm > 0)
    {
        const double beat = 60.0 / bpm, fb = st.firstBeat.load();
        for (long long k = (long long) std::ceil ((t0 - fb) / beat); ; ++k)
        {
            const double t = fb + k * beat;
            if (t > t0 + sec) break;
            if (t < 0) continue;
            const bool bar = ((k % 4) + 4) % 4 == 0;
            g.setColour (juce::Colours::white.withAlpha (bar ? 0.32f : 0.10f));
            g.fillRect ((float) ((t - t0) * pxPerSec), (float) area.getY(), bar ? 1.5f : 1.0f, (float) area.getHeight());
        }
    }
    // onda (en píxeles enteros y con los colores preparados: dibujarla era lo que más CPU gastaba de la ventana)
    const auto& wave = track->wave;
    const double bps = track->wavePerSecond;
    const int n = (int) wave.size();
    const float step = 2.0f;
    const juce::Colour cols[2][3] = {
        { col.darker (0.55f).withAlpha (0.55f), col.withAlpha (0.55f), col.interpolatedWith (juce::Colours::white, 0.75f).withAlpha (0.55f * 0.9f) },
        { col.darker (0.55f), col, col.interpolatedWith (juce::Colours::white, 0.75f).withAlpha (0.9f) } };
    const int iMid = juce::roundToInt (midY);
    for (float x = 0; x < W; x += step)
    {
        const double t = t0 + x / pxPerSec;
        const int i0 = (int) (t * bps), i1 = (int) ((t + step / pxPerSec) * bps);
        if (i1 < 0 || i0 >= n) continue;
        WaveBin b;
        for (int i = juce::jmax (0, i0); i <= juce::jmin (n - 1, juce::jmax (i0, i1 - 1)); ++i)
        {
            const auto& w = wave[(size_t) i];
            b.low = std::max (b.low, w.low); b.mid = std::max (b.mid, w.mid); b.high = std::max (b.high, w.high);
        }
        const auto* cc = cols[x < W * 0.5f ? 0 : 1];
        const int px = area.getX() + (int) x;
        const float lo = b.low / 255.0f, mi = b.mid / 255.0f, hi = b.high / 255.0f;
        const int hl = juce::roundToInt (juce::jmax (lo, mi) * halfH), hm = juce::roundToInt ((mi * 0.75f + lo * 0.25f) * halfH), hh = juce::roundToInt (hi * halfH * 0.85f);
        g.setColour (cc[0]); g.fillRect (px, iMid - hl, 2, hl * 2);
        g.setColour (cc[1]); g.fillRect (px, iMid - hm, 2, hm * 2);
        g.setColour (cc[2]); g.fillRect (px, iMid - hh, 2, hh * 2);
    }
    // marcas: cue y hot cues
    auto marker = [&] (double t, juce::Colour c, const juce::String& label)
    {
        const float x = (float) ((t - t0) * pxPerSec);
        if (x < -20 || x > W + 20) return;
        g.setColour (c);
        g.fillRect (x - 1.0f, (float) area.getY(), 2.0f, (float) area.getHeight());
        if (label.isNotEmpty())
        {
            g.fillRect (x, (float) area.getY(), 13.0f, 13.0f);
            g.setColour (juce::Colours::black);
            g.setFont (uiFont (10.0f, true));
            g.drawText (label, juce::Rectangle<float> (x, (float) area.getY(), 13.0f, 13.0f), juce::Justification::centred);
        }
    };
    marker (st.cue.load(), colours::cue, {});
    // puntos del automix: bandera verde ENTRA y roja SALE
    auto flag = [&] (double t, juce::Colour c, const juce::String& label)
    {
        if (t < 0) return;
        const float x = (float) ((t - t0) * pxPerSec);
        if (x < -60 || x > W + 60) return;
        g.setColour (c);
        g.fillRect (x - 1.0f, (float) area.getY(), 2.0f, (float) area.getHeight());
        auto tag = juce::Rectangle<float> (x, (float) area.getBottom() - 15.0f, 46.0f, 14.0f);
        g.fillRoundedRectangle (tag, 3.0f);
        g.setColour (juce::Colours::black);
        g.setFont (uiFont (9.5f, true));
        g.drawText (label, tag, juce::Justification::centred);
    };
    // comienzo de cada parte de la canción (INTRO, CORO, PUENTE…) arriba de la onda
    if (auto tt = ctx.engine.getTrack (deck); tt != nullptr)
        for (auto& sec : tt->analysis.sections)
        {
            const float x = (float) ((sec.start - t0) * pxPerSec);
            if (x < -80 || x > W) continue;
            const auto c = sectionColour (sec.kind);
            g.setColour (c.withAlpha (0.55f));
            g.fillRect (x, (float) area.getY(), 1.0f, (float) area.getHeight());
            g.setColour (c);
            g.setFont (uiFont (9.0f, true));
            g.drawText (structure::name (sec.kind).toUpperCase(), juce::Rectangle<float> (x + 3, (float) area.getY() + 1, 70, 11), juce::Justification::centredLeft);
        }
    flag (ctx.mixIn[(size_t) deck], juce::Colour (0xff3ddc84), T ("ENTRA"));
    flag (ctx.mixOut[(size_t) deck], juce::Colour (0xffff5a5a), T ("SALE"));
    for (int i = 0; i < kNumHotcues; ++i)
        if (const double h = st.hotcues[(size_t) i].load(); h >= 0) marker (h, colours::hot, juce::String (i + 1));

    g.setColour (col);
    g.setFont (uiFont (11.0f, true));
    g.drawText (juce::String (deckLetter (deck)), area.withWidth (18).withTrimmedTop (2), juce::Justification::centredTop);
}

void WaveformView::mouseDown (const juce::MouseEvent& e)
{
    {
        const auto lanes = laneDecks();
        dragDeck = lanes[(size_t) juce::jlimit (0, (int) lanes.size() - 1, e.y * (int) lanes.size() / juce::jmax (1, getHeight()))];
    }
    if (ctx.engine.getTrack (dragDeck) == nullptr) { dragDeck = -1; return; }
    if (e.mods.isPopupMenu())
    {
        // clic derecho: puntos del automix en el sitio del clic
        const int d = dragDeck;
        dragDeck = -1;
        auto& st = ctx.engine.state (d);
        const double pxPerSec = getWidth() / (secondsVisible * juce::jmax (0.05, st.tempo.load()));
        const double t = juce::jlimit (0.0, st.duration.load(), ctx.displayPos[(size_t) d] + (e.x - getWidth() * 0.5) / pxPerSec);
        const double now = st.position.load();
        const double in = ctx.mixIn[(size_t) d], out = ctx.mixOut[(size_t) d];
        juce::PopupMenu m;
        m.addSectionHeader (T ("Automix · plato ") + juce::String (deckLetter (d)));
        m.addItem (T ("La canción ENTRA aquí (") + formatTime (t, false) + ")", [this, d, t, out] { ctx.setMixPoints (d, t, out); });
        m.addItem (T ("La canción SALE aquí: la mezcla empieza en ") + formatTime (t, false), [this, d, t, in] { ctx.setMixPoints (d, in, t); });
        m.addItem (T ("ENTRA en la posición actual (") + formatTime (now, false) + ")", [this, d, now, out] { ctx.setMixPoints (d, now, out); });
        m.addItem (T ("SALE en la posición actual (") + formatTime (now, false) + ")", [this, d, now, in] { ctx.setMixPoints (d, in, now); });
        m.addSeparator();
        m.addItem (T ("Quitar la marca ENTRA"), in >= 0, false, [this, d, out] { ctx.setMixPoints (d, -1, out); });
        m.addItem (T ("Quitar la marca SALE"), out >= 0, false, [this, d, in] { ctx.setMixPoints (d, in, -1); });
        m.showMenuAsync ({});
        return;
    }
    lastX = (float) e.x;
    ctx.engine.send (CmdType::ScratchBegin, dragDeck);
}

void WaveformView::mouseDrag (const juce::MouseEvent& e)
{
    if (dragDeck < 0) return;
    const double pxPerSec = getWidth() / (secondsVisible * juce::jmax (0.05, ctx.engine.state (dragDeck).tempo.load()));
    ctx.engine.send (CmdType::ScratchMove, dragDeck, -(e.x - lastX) / pxPerSec);
    lastX = (float) e.x;
}

void WaveformView::mouseUp (const juce::MouseEvent&)
{
    if (dragDeck >= 0) ctx.engine.send (CmdType::ScratchEnd, dragDeck);
    dragDeck = -1;
}

void WaveformView::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w)
{
    secondsVisible = juce::jlimit (2.0, 32.0, secondsVisible * (w.deltaY > 0 ? 0.85 : 1.0 / 0.85));
    repaint();
}
} // namespace torna
