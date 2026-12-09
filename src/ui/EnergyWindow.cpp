// TornaDJ — mapa de energía
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "EnergyWindow.h"
#include "engine/Analyzer.h"

namespace torna
{
static float energyOf (const LibEntry& e) { return e.analysis.energy > 0 ? e.analysis.energy : analyzer::estimateEnergy (e.analysis.bpm, e.analysis.gainDb); }

static bool keysMatch (int a, int b)
{
    if (a < 0 || b < 0 || a == b) return true;
    const auto ca = keyCamelot (a), cb = keyCamelot (b);
    const int na = ca.getIntValue(), nb = cb.getIntValue();
    if (ca.getLastCharacter() == cb.getLastCharacter()) return std::abs (na - nb) == 1 || std::abs (na - nb) == 11;
    return na == nb;
}

LibEntry EnergyWindow::suggest (Library& lib, const LibEntry& from, int dir, const juce::StringArray& exclude)
{
    const float e0 = energyOf (from);
    const float target = e0 + dir * 1.5f;
    LibEntry best;
    double bestScore = 1e9;
    const auto now = juce::Time::currentTimeMillis();
    for (const auto& c : lib.allEntries())
    {
        if (! c.analyzed || c.path == from.path || exclude.contains (c.path)) continue;
        if (now - c.lastPlayed < 2LL * 3600 * 1000) continue;            // no repetir lo de las últimas 2 horas
        const float e = energyOf (c);
        if (e <= 0) continue;
        double s = std::abs (e - target) * 2.0;
        if (dir > 0 && e <= e0) s += 4; if (dir < 0 && e >= e0) s += 4;
        if (from.analysis.bpm > 0 && c.analysis.bpm > 0)
        {
            double r = c.analysis.bpm / from.analysis.bpm;
            while (r > 1.5) r *= 0.5; while (r < 0.75) r *= 2.0;
            s += std::abs (r - 1.0) * 40.0;                                   // tempo parecido
        }
        if (! keysMatch (from.analysis.key, c.analysis.key)) s += 3.0;       // tonos compatibles
        if (c.artist.isNotEmpty() && c.artist == from.artist) s += 2.0;
        s -= c.rating * 0.3 + (c.favourite ? 0.5 : 0.0);
        if (! juce::File (c.path).existsAsFile()) continue;
        if (s < bestScore) { bestScore = s; best = c; }
    }
    return best;
}

class EnergyWindow::Content : public juce::Component, private juce::Timer
{
public:
    Content (AppContext& c, Hooks& h) : ctx (c), hooks (h)
    {
        const char* labels[] = { "▲ Subir la energía", "■ Mantenerla", "▼ Bajarla" };
        for (int i = 0; i < 3; ++i)
        {
            auto& b = buttons[(size_t) i];
            b.setButtonText (T (labels[i]));
            setAccent (b, i == 0 ? colours::rec : (i == 1 ? colours::loop : colours::deckA));
            b.onClick = [this, i] { pick (1 - i); };
            addAndMakeVisible (b);
        }
        setSize (820, 460);
        startTimer (2000);
        timerCallback();
    }
    void timerCallback() override
    {
        // historial de hoy (lo que sonó) + la cola por sonar
        played.clear();
        const auto sessions = ctx.library.history();
        if (! sessions.empty())
            for (auto& it : sessions.back().items)
            {
                LibEntry e;
                if (ctx.library.lookup (juce::File (it.path), e)) played.push_back ({ it.title, energyOf (e) });
                else played.push_back ({ it.title, 0.0f });
            }
        coming.clear();
        if (hooks.upcoming) for (auto& e : hooks.upcoming()) coming.push_back ({ e.title, energyOf (e) });
        repaint();
    }
    void pick (int dir)
    {
        LibEntry cur;
        const auto f = hooks.currentTrack ? hooks.currentTrack() : juce::File();
        if (! f.existsAsFile() || ! ctx.library.lookup (f, cur)) { ctx.notify (T ("Pon a sonar una canción analizada para recibir sugerencias")); return; }
        juce::StringArray exclude;
        if (hooks.upcoming) for (auto& e : hooks.upcoming()) exclude.add (e.path);
        const auto s = EnergyWindow::suggest (ctx.library, cur, dir, exclude);
        if (s.path.isEmpty()) { ctx.notify (T ("No encontré una canción adecuada (analiza más música)")); return; }
        if (hooks.addNext) hooks.addNext (s.path);
        lastSuggestion = s.title + T (" · ") + s.artist + T ("  (energía ") + juce::String (energyOf (s), 1) + ")";
        timerCallback();
    }
    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        auto r = getLocalBounds().reduced (16);
        g.setColour (colours::text);
        g.setFont (uiFont (15.0f, true));
        g.drawText (T ("Mapa de energía de la sesión"), r.removeFromTop (22), juce::Justification::centredLeft);
        g.setColour (colours::dim);
        g.setFont (uiFont (12.0f));
        g.drawText (T ("Cada barra es una canción: las de hoy (sólidas) y las que vienen en la cola (claras). 1 = tranquila, 10 = a tope."),
                    r.removeFromTop (18), juce::Justification::centredLeft);
        auto chart = r.removeFromTop (r.getHeight() - 70).reduced (0, 8);
        g.setColour (colours::well);
        g.fillRoundedRectangle (chart.toFloat(), 6.0f);
        const int nAll = (int) (played.size() + coming.size());
        if (nAll == 0)
        {
            g.setColour (colours::dim);
            g.drawText (T ("Aún no ha sonado nada hoy"), chart, juce::Justification::centred);
        }
        else
        {
            const float bw = juce::jmin (40.0f, (chart.getWidth() - 20.0f) / (float) nAll);
            juce::Path line;
            for (int i = 0; i < nAll; ++i)
            {
                const bool past = i < (int) played.size();
                const auto& it = past ? played[(size_t) i] : coming[(size_t) (i - (int) played.size())];
                const float h = (chart.getHeight() - 20.0f) * juce::jlimit (0.0f, 1.0f, it.second / 10.0f);
                const float x = chart.getX() + 10.0f + i * bw;
                const auto col = juce::Colour::fromHSV (0.62f - 0.62f * juce::jlimit (0.0f, 1.0f, (it.second - 1.0f) / 9.0f), 0.75f, 0.95f, past ? 1.0f : 0.4f);
                g.setColour (col);
                g.fillRoundedRectangle (x + 2, chart.getBottom() - 10.0f - h, bw - 4, h, 3.0f);
                const float cy = chart.getBottom() - 10.0f - h;
                if (i == 0) line.startNewSubPath (x + bw / 2, cy); else line.lineTo (x + bw / 2, cy);
            }
            g.setColour (colours::text.withAlpha (0.6f));
            g.strokePath (line, juce::PathStrokeType (1.5f));
        }
        g.setColour (colours::cue);
        g.setFont (uiFont (12.5f));
        g.drawText (lastSuggestion.isNotEmpty() ? T ("Siguiente sugerida: ") + lastSuggestion : T ("Pide una sugerencia: TornaDJ busca en tu biblioteca una canción con tempo y tono compatibles."),
                    r.removeFromBottom (20), juce::Justification::centredLeft, true);
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced (16).removeFromBottom (64).removeFromTop (34);
        const int w = r.getWidth() / 3;
        for (auto& b : buttons) { b.setBounds (r.removeFromLeft (w).reduced (4, 0)); }
    }
private:
    AppContext& ctx;
    Hooks& hooks;
    std::array<juce::TextButton, 3> buttons;
    std::vector<std::pair<juce::String, float>> played, coming;
    juce::String lastSuggestion;
};

EnergyWindow::EnergyWindow (AppContext& c, Hooks h)
    : juce::DocumentWindow (T ("TornaDJ · Mapa de energía"), colours::panel, juce::DocumentWindow::allButtons), hooks (std::move (h))
{
    setUsingNativeTitleBar (true);
    setContentOwned (new Content (c, hooks), true);
    setResizable (true, false);
    centreWithSize (getWidth(), getHeight()); setupToolWindow (*this);
}
} // namespace torna
