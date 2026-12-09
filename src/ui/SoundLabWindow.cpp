// TornaDJ — «Sonido parejo por género» (ver SoundLabWindow.h)
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SoundLabWindow.h"
#include "ABPlayer.h"
#include "library/EqCurves.h"
#include "library/Processed.h"
#include "engine/Analyzer.h"
#include "ai/SetPlanner.h"

namespace torna
{
namespace
{
/** La gráfica: curva del género (con tus retoques), cómo suena la canción, la corrección y cómo quedará. */
class CurveGraph : public juce::Component
{
public:
    std::function<void (const tone::Bands&)> onOffsetChanged;   // al soltar
    std::function<void()> onDragStart;
    tone::Bands target {}, offset {}, song {}, corr {};
    bool hasCurve = false, hasSong = false, editable = true;
    bool bars = true;   // vista «10 barras con números» (si no, la curva)

    /** Vista de barras: por cada banda, lo que se le corrige a esta canción (barra naranja y número) y el
        punto de la curva del género (raya blanca, se arrastra igual que en la vista de curva). */
    void paintBars (juce::Graphics& g)
    {
        auto r = getLocalBounds().toFloat();
        g.setColour (colours::well);
        g.fillRoundedRectangle (r, 6.0f);
        auto p = plot();
        g.setFont (uiFont (11.0f));
        for (int db = -12; db <= 12; db += 3)
        {
            const float y = yOf ((float) db);
            g.setColour (db == 0 ? colours::dim.withAlpha (0.8f) : colours::line.withAlpha (0.35f));
            g.drawHorizontalLine ((int) y, p.getX(), p.getRight());
            g.setColour (colours::dim);
            g.drawText ((db > 0 ? "+" : "") + juce::String (db), (int) p.getX() - 30, (int) y - 7, 26, 14, juce::Justification::centredRight);
        }
        const float colW = p.getWidth() / (float) tone::kBands;
        for (int i = 0; i < tone::kBands; ++i)
        {
            const float cx = p.getX() + colW * ((float) i + 0.5f);
            // lo que se corrige a esta canción
            if (hasSong)
            {
                const float v = corr[(size_t) i];
                const float y0 = yOf (0.0f), y1 = yOf (juce::jlimit (-12.0f, 12.0f, v));
                g.setColour (colours::cue.withAlpha (std::abs (v) < 0.05f ? 0.25f : 0.85f));
                g.fillRect (juce::Rectangle<float> (cx - colW * 0.28f, juce::jmin (y0, y1), colW * 0.56f, juce::jmax (2.0f, std::abs (y1 - y0))));
                g.setFont (uiFont (13.0f, true));
                g.setColour (std::abs (v) < 0.05f ? colours::dim : colours::text);
                const float ty = v >= 0 ? y1 - 18.0f : y1 + 2.0f;
                g.drawText (std::abs (v) < 0.05f ? juce::String ("0") : (v > 0 ? "+" : "") + juce::String (v, 1), (int) (cx - colW / 2), (int) ty, (int) colW, 16, juce::Justification::centred);
            }
            // el punto de la curva (arrastrable)
            if (hasCurve)
            {
                const float t = target[(size_t) i] + offset[(size_t) i];
                const float y = yOf (juce::jlimit (-12.0f, 12.0f, t));
                g.setColour (i == dragging ? colours::hot : (std::abs (offset[(size_t) i]) > 0.05f ? colours::loop : colours::text.withAlpha (0.8f)));
                g.fillRoundedRectangle (cx - colW * 0.38f, y - 2.0f, colW * 0.76f, 4.0f, 2.0f);
            }
            g.setFont (uiFont (12.0f, true));
            g.setColour (colours::dim);
            g.drawText (tone::bandName (i), (int) (cx - colW / 2), (int) p.getBottom() + 2, (int) colW, 14, juce::Justification::centred);
        }
        g.setFont (uiFont (12.0f));
        int lx = (int) p.getX() + 6;
        auto legend = [&] (juce::Colour c, const juce::String& t)
        {
            g.setColour (c); g.fillRect (lx, (int) p.getY() + 8, 14, 4);
            g.setColour (colours::text); g.drawText (t, lx + 18, (int) p.getY() + 2, 400, 16, juce::Justification::centredLeft);
            lx += 22 + (int) juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), t) + 14;
        };
        if (hasSong) legend (colours::cue, T ("Corrección para esta canción (dB)"));
        if (hasCurve) legend (colours::text, T ("Curva del género (arrastra; doble clic = sin retoque)"));
        if (! hasSong)
        {
            g.setColour (colours::dim);
            g.setFont (uiFont (13.0f));
            g.drawText (T ("Elige una canción abajo para ver cuánto se le corrige en cada banda"), p.toNearestInt(), juce::Justification::centred);
        }
    }

    void paint (juce::Graphics& g) override
    {
        if (bars) { paintBars (g); return; }
        auto r = getLocalBounds().toFloat();
        g.setColour (colours::well);
        g.fillRoundedRectangle (r, 6.0f);
        auto p = plot();
        g.setFont (uiFont (11.0f));
        for (float f : { 20.f, 50.f, 100.f, 200.f, 500.f, 1000.f, 2000.f, 5000.f, 10000.f, 20000.f })
        {
            const float x = xOf (f);
            g.setColour (colours::line.withAlpha (0.6f));
            g.drawVerticalLine ((int) x, p.getY(), p.getBottom());
            g.setColour (colours::dim);
            g.drawText (f >= 1000 ? juce::String ((int) (f / 1000)) + "k" : juce::String ((int) f), (int) x - 20, (int) p.getBottom() + 2, 40, 14, juce::Justification::centred);
        }
        for (int db = -12; db <= 12; db += 3)
        {
            const float y = yOf ((float) db);
            g.setColour (db == 0 ? colours::dim.withAlpha (0.8f) : colours::line.withAlpha (0.5f));
            g.drawHorizontalLine ((int) y, p.getX(), p.getRight());
            g.setColour (colours::dim);
            g.drawText ((db > 0 ? "+" : "") + juce::String (db), (int) p.getX() - 30, (int) y - 7, 26, 14, juce::Justification::centredRight);
        }
        auto curvePath = [&] (std::function<float (float)> fn)
        {
            juce::Path path;
            for (int i = 0; i <= 200; ++i)
            {
                const float f = 20.0f * std::pow (1000.0f, i / 200.0f);
                const float y = yOf (juce::jlimit (-14.0f, 14.0f, fn (f)));
                if (i == 0) path.startNewSubPath (xOf (f), y); else path.lineTo (xOf (f), y);
            }
            return path;
        };
        auto interp = [] (const tone::Bands& b, float f)
        {
            const float o = std::log2 (f / tone::kCentres[0]);
            const int i0 = juce::jlimit (0, tone::kBands - 1, (int) std::floor (o));
            const int i1 = juce::jmin (tone::kBands - 1, i0 + 1);
            const float t = juce::jlimit (0.0f, 1.0f, o - (float) i0);
            return b[(size_t) i0] + (b[(size_t) i1] - b[(size_t) i0]) * t;
        };
        if (hasSong)
        {
            g.setColour (colours::deckA.withAlpha (0.9f));
            g.strokePath (curvePath ([&] (float f) { return interp (song, f); }), juce::PathStrokeType (2.0f));
            g.setColour (colours::cue);
            g.strokePath (curvePath ([&] (float f) { return tone::responseDb (corr, f); }), juce::PathStrokeType (2.0f));
            juce::Path res = curvePath ([&] (float f) { return interp (song, f) + tone::responseDb (corr, f); });
            juce::Path dashed;
            const float dash[] = { 5.0f, 4.0f };
            juce::PathStrokeType (2.0f).createDashedStroke (dashed, res, dash, 2);
            g.setColour (colours::loop);
            g.fillPath (dashed);
        }
        if (hasCurve)
        {
            g.setColour (colours::text);
            tone::Bands t {};
            for (int i = 0; i < tone::kBands; ++i) t[(size_t) i] = target[(size_t) i] + offset[(size_t) i];
            g.strokePath (curvePath ([&] (float f) { return interp (t, f); }), juce::PathStrokeType (2.5f));
            for (int i = 0; i < tone::kBands; ++i)
            {
                const float x = xOf (tone::kCentres[i]), y = yOf (t[(size_t) i]);
                g.setColour (i == dragging ? colours::hot : (std::abs (offset[(size_t) i]) > 0.05f ? colours::cue : colours::text));
                g.fillEllipse (x - 5, y - 5, 10, 10);
            }
        }
        // leyenda
        g.setFont (uiFont (12.0f));
        int lx = (int) p.getX() + 6;
        auto legend = [&] (juce::Colour c, const juce::String& t)
        {
            g.setColour (c); g.fillRect (lx, (int) p.getY() + 8, 14, 3);
            g.setColour (colours::text); g.drawText (t, lx + 18, (int) p.getY() + 2, 230, 16, juce::Justification::centredLeft);
            lx += 22 + (int) juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), t) + 14;
        };
        if (hasCurve) legend (colours::text, T ("Curva (arrastra los puntos)"));
        if (hasSong) { legend (colours::deckA, T ("Cómo suena")); legend (colours::cue, T ("Corrección")); legend (colours::loop, T ("Quedará")); }
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        dragging = -1;
        if (! hasCurve || ! editable) return;
        if (bars)
        {
            // en barras, toda la columna sirve para agarrar el punto de esa banda
            const auto p = plot();
            const int i = (int) std::floor ((e.x - p.getX()) / (p.getWidth() / (float) tone::kBands));
            if (i >= 0 && i < tone::kBands && e.y >= p.getY() && e.y <= p.getBottom()) { dragging = i; if (onDragStart) onDragStart(); }
        }
        else
        for (int i = 0; i < tone::kBands; ++i)
        {
            const float x = xOf (tone::kCentres[i]), y = yOf (target[(size_t) i] + offset[(size_t) i]);
            if (std::abs (e.x - x) < 12 && std::abs (e.y - y) < 14) { dragging = i; if (onDragStart) onDragStart(); break; }
        }
        if (e.getNumberOfClicks() == 2 && dragging >= 0) { offset[(size_t) dragging] = 0; if (onOffsetChanged) onOffsetChanged (offset); dragging = -1; }
        repaint();
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (dragging < 0) return;
        const float db = dbOf ((float) e.y);
        offset[(size_t) dragging] = juce::jlimit (-12.0f, 12.0f, std::round ((db - target[(size_t) dragging]) * 2.0f) / 2.0f);
        repaint();
    }
    void mouseUp (const juce::MouseEvent&) override
    {
        if (dragging >= 0 && onOffsetChanged) onOffsetChanged (offset);
        dragging = -1; repaint();
    }

private:
    juce::Rectangle<float> plot() const { return getLocalBounds().toFloat().reduced (36, 24).withTrimmedBottom (4).withTrimmedTop (bars ? 14.0f : 0.0f); }
    float xOf (float f) const { auto p = plot(); return p.getX() + p.getWidth() * std::log10 (f / 20.0f) / 3.0f; }
    float yOf (float db) const { auto p = plot(); return p.getCentreY() - db / 14.0f * p.getHeight() * 0.5f; }
    float dbOf (float y) const { auto p = plot(); return (p.getCentreY() - y) / (p.getHeight() * 0.5f) * 14.0f; }
    int dragging = -1;
};
} // namespace

// =====================================================================================================
class SoundLabWindow::Content : public juce::Component, private juce::ListBoxModel
{
public:
    Content (AppContext& c, const juce::StringArray& paths) : ctx (c), player (c)
    {
        book = ctx.curves;
        if (book != nullptr) book->rebuildAutomatic();
        addAndMakeVisible (list);
        list.setRowHeight (40);
        list.setColour (juce::ListBox::backgroundColourId, colours::well);
        addAndMakeVisible (graph);
        graph.onDragStart = [this] { if (auto* uc = currentUser()) eqcurves::Book::snapshot (*uc); };
        graph.onOffsetChanged = [this] (const tone::Bands& off) { setOffset (off); };
        addAndMakeVisible (player);
        graph.bars = ctx.props.getUserSettings()->getBoolValue ("soundLabBars", true);
        for (auto* b : { &viewBars, &viewCurve })
        {
            b->setRadioGroupId (4711);
            b->setClickingTogglesState (true);
            b->setColour (juce::TextButton::buttonOnColourId, colours::loop.withAlpha (0.55f));
            addAndMakeVisible (b);
        }
        viewBars.setButtonText (T ("10 barras con números"));
        viewCurve.setButtonText (T ("Curva"));
        viewBars.setToggleState (graph.bars, juce::dontSendNotification);
        viewCurve.setToggleState (! graph.bars, juce::dontSendNotification);
        viewBars.onClick = viewCurve.onClick = [this]
        {
            graph.bars = viewBars.getToggleState();
            ctx.props.getUserSettings()->setValue ("soundLabBars", graph.bars);
            graph.repaint();
        };

        auto button = [this] (juce::TextButton& b, const char* text, const char* tip, std::function<void()> fn)
        { b.setButtonText (T (text)); b.setTooltip (T (tip)); b.onClick = std::move (fn); addAndMakeVisible (b); };
        button (newBtn, "Nueva curva con las canciones elegidas…", "Elige en la biblioteca canciones que suenen como te gusta (5 a 20 del mismo género) y crea con ellas la curva de ese género", [this] { newCurve(); });
        button (addBtn, "Sumar las elegidas a esta curva", "La curva mejora con cada canción de referencia que le sumes", [this] { addToCurve(); });
        button (copyBtn, "Hacer mía (copiar)", "Copia esta curva automática como curva tuya, para retocarla y compartirla", [this] { copyCurve(); });
        button (delBtn, "Borrar", "Borra esta curva tuya (las automáticas no se borran: se recalculan con tu biblioteca)", [this] { deleteCurve(); });
        button (histBtn, "Versiones ▾", "Vuelve a una versión anterior de la curva", [this] { historyMenu(); });
        button (resetBtn, "Quitar retoques", "Deja la curva como la calculó TornaDJ (sin tus retoques a mano)", [this] { tone::Bands z {}; if (auto* uc = currentUser()) eqcurves::Book::snapshot (*uc); setOffset (z); });
        button (impBtn, "Importar…", "Abre una curva que te compartieron (archivo .json de TornaDJ)", [this] { importCurve(); });
        button (expBtn, "Exportar…", "Guarda esta curva en un archivo para compartirla", [this] { exportCurve(); });
        button (batchBtn, "Guardar canciones procesadas…", "Escribe copias ecualizadas y con el volumen igualado en otra carpeta (los originales no se tocan)", [this] { showBatch(); });
        setAccent (newBtn, colours::loop);
        setAccent (batchBtn, colours::cue);

        enabled.setButtonText (T ("Sonido parejo activado (al sonar, sin tocar los archivos)"));
        enabled.setToggleState (ctx.engine.global().toneMatch.load(), juce::dontSendNotification);
        enabled.onClick = [this]
        {
            ctx.engine.global().toneMatch.store (enabled.getToggleState());
            ctx.props.getUserSettings()->setValue ("toneMatch", enabled.getToggleState());
        };
        addAndMakeVisible (enabled);
        auto slider = [this] (juce::Slider& s, juce::Label& l, const char* text, const char* tip, double lo, double hi, double step, double v, const char* suffix)
        {
            s.setSliderStyle (juce::Slider::LinearHorizontal);
            s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 64, 20);
            s.setRange (lo, hi, step); s.setValue (v, juce::dontSendNotification);
            s.setTextValueSuffix (T (suffix));
            s.setTooltip (T (tip));
            s.onDragEnd = [this] { settingsChanged(); };
            s.onValueChange = [this, &s] { if (! s.isMouseButtonDown()) settingsChanged(); else updateSong(); };
            l.setText (T (text), juce::dontSendNotification);
            l.setTooltip (T (tip));
            l.setColour (juce::Label::textColourId, colours::text);
            addAndMakeVisible (s); addAndMakeVisible (l);
        };
        const auto& st = book != nullptr ? book->settings : tone::Settings();
        slider (strength, strengthL, "Intensidad", "Cuánto se acerca cada canción a la curva de su género. 60 % respeta el carácter de cada una; 100 % la iguala del todo", 0, 100, 5, st.strength * 100, " %");
        slider (limit, limitL, "Tope por banda", "Lo máximo que se sube o se baja una banda. ±4 dB es seguro; ±6 dB para música muy desigual", 1, 8, 0.5, st.limitDb, " dB");
        slider (dead, deadL, "No tocar si está a menos de", "Lo que ya está cerca de su curva se deja como está", 0, 4, 0.5, st.deadzoneDb, " dB");
        slider (tilt, tiltL, "Más cálido ↔ más brillante", "Tu gusto, encima de cualquier curva: a la izquierda más graves, a la derecha más agudos", -3, 3, 0.5, st.tiltDb, " dB");
        genresL.setText (T ("Géneros de esta curva"), juce::dontSendNotification);
        genresL.setColour (juce::Label::textColourId, colours::text);
        genres.setTooltip (T ("Separados por comas. Las variantes se unen solas (reguetón, reggaeton y regueton son lo mismo). «*» = para todas las canciones sin curva propia"));
        genres.onReturnKey = [this] { saveGenres(); };
        genres.onFocusLost = [this] { saveGenres(); };
        addAndMakeVisible (genresL); addAndMakeVisible (genres);
        excludeBtn.setButtonText (T ("No ecualizar esta canción"));
        excludeBtn.setTooltip (T ("Para las que ya suenan perfectas: se dejan siempre como están"));
        excludeBtn.onClick = [this]
        {
            if (book == nullptr || songPath.isEmpty()) return;
            book->setExcluded (songPath, excludeBtn.getToggleState());
            if (ctx.curvesChanged) ctx.curvesChanged();
            updateSong();
        };
        addAndMakeVisible (excludeBtn);
        songs.setTextWhenNothingSelected (T ("Elige una canción para ver y escuchar el cambio"));
        songs.onChange = [this] { loadSong (songs.getSelectedId() - 1); };
        addAndMakeVisible (songs);
        pickBtn.setButtonText (T ("De mi biblioteca…"));
        pickBtn.setTooltip (T ("Busca cualquier canción de tu biblioteca escribiendo parte del título o del artista"));
        pickBtn.onClick = [this]
        {
            juce::Component::SafePointer<Content> safe (this);
            pickLibrarySong (ctx, pickBtn, [safe] (const juce::String& p)
            {
                if (safe == nullptr) return;
                int at = safe->songList.indexOf (p);
                if (at < 0)
                {
                    safe->songList.add (p);
                    at = safe->songList.size() - 1;
                    LibEntry e;
                    const auto name = safe->ctx.library.lookupFast (p, e) && e.title.isNotEmpty() ? (e.artist.isNotEmpty() ? e.artist + T (" — ") : juce::String()) + e.title : juce::File (p).getFileNameWithoutExtension();
                    safe->songs.addItem (name + (e.genre.isNotEmpty() ? T ("  (") + e.genre + ")" : juce::String()), at + 1);
                }
                safe->songs.setSelectedId (at + 1);
            });
        };
        addAndMakeVisible (pickBtn);
        setSongs (paths);
        list.updateContent();
        if (! rows().empty()) list.selectRow (0);
        setSize (1120, 760);
    }

    ~Content() override { player.clear(); }
    void stopPlayback() { player.stop(); }

    void setSongs (const juce::StringArray& paths)
    {
        songList = paths;
        // y lo que suena en los platos
        for (int d = 0; d < kNumDecks; ++d) if (auto t = ctx.engine.getTrack (d)) songList.addIfNotAlreadyThere (t->file.getFullPathName());
        songs.clear (juce::dontSendNotification);
        for (int i = 0; i < songList.size(); ++i)
        {
            LibEntry e;
            const auto name = ctx.library.lookupFast (songList[i], e) && e.title.isNotEmpty() ? (e.artist.isNotEmpty() ? e.artist + T (" — ") : juce::String()) + e.title : juce::File (songList[i]).getFileNameWithoutExtension();
            songs.addItem (name + (e.genre.isNotEmpty() ? T ("  (") + e.genre + ")" : juce::String()), i + 1);
            if (i >= 400) break;
        }
        batchBtn.setButtonText (T ("Guardar ") + juce::String (paths.size()) + T (" canciones procesadas…"));
        batchBtn.setEnabled (! paths.isEmpty());
        addBtn.setEnabled (! paths.isEmpty());
        newBtn.setEnabled (! paths.isEmpty());
        if (songList.size() > 0 && songs.getSelectedId() == 0) songs.setSelectedId (1);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (12);
        auto left = r.removeFromLeft (300);
        step1 = left.removeFromTop (22);
        auto lb = left.removeFromBottom (5 * 32);
        list.setBounds (left.withTrimmedBottom (8));
        auto row = [&] () { auto x = lb.removeFromTop (28); lb.removeFromTop (4); return x; };
        newBtn.setBounds (row());
        { auto x = row(); addBtn.setBounds (x.removeFromLeft (x.getWidth() / 2 - 2)); x.removeFromLeft (4); copyBtn.setBounds (x); }
        { auto x = row(); histBtn.setBounds (x.removeFromLeft (x.getWidth() / 2 - 2)); x.removeFromLeft (4); resetBtn.setBounds (x); }
        { auto x = row(); impBtn.setBounds (x.removeFromLeft (x.getWidth() / 3 - 2)); x.removeFromLeft (4); expBtn.setBounds (x.removeFromLeft (x.getWidth() / 2 - 2)); x.removeFromLeft (4); delBtn.setBounds (x); }
        batchBtn.setBounds (row());
        r.removeFromLeft (12);
        auto right = r.removeFromRight (300);
        enabled.setBounds (right.removeFromTop (28)); right.removeFromTop (8);
        for (auto [s, l] : { std::pair<juce::Slider*, juce::Label*> { &strength, &strengthL }, { &limit, &limitL }, { &dead, &deadL }, { &tilt, &tiltL } })
        {
            l->setBounds (right.removeFromTop (20)); s->setBounds (right.removeFromTop (26)); right.removeFromTop (6);
        }
        right.removeFromTop (6);
        genresL.setBounds (right.removeFromTop (20)); genres.setBounds (right.removeFromTop (26)); right.removeFromTop (10);
        infoArea = right.removeFromTop (juce::jmax (60, right.getHeight() - 10));
        r.removeFromRight (12);
        auto bottom = r.removeFromBottom (128);
        songs.setBounds (r.removeFromBottom (28).withTrimmedRight (360));
        pickBtn.setBounds (songs.getRight() + 6, songs.getY(), 150, 28);
        excludeBtn.setBounds (pickBtn.getRight() + 8, songs.getY(), 196, 28);
        step2 = r.removeFromBottom (22).withTrimmedBottom (2);
        r.removeFromBottom (4);
        {
            auto top = r.removeFromTop (28);
            viewCurve.setBounds (top.removeFromRight (90));
            top.removeFromRight (4);
            viewBars.setBounds (top.removeFromRight (190));
            graphTitle = top;
            r.removeFromTop (4);
        }
        graph.setBounds (r);
        player.setBounds (bottom.withTrimmedTop (8));
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        // los pasos, para que se entienda por dónde empezar
        g.setFont (uiFont (13.0f, true));
        g.setColour (colours::loop);
        g.drawText (T ("1. Elige la curva (el género)"), step1, juce::Justification::centredLeft, true);
        g.drawText (T ("2. Elige una canción para ver y escuchar el cambio"), step2, juce::Justification::bottomLeft, true);
        g.setColour (colours::text);
        g.drawText (selectedCurve() != nullptr ? T ("Curva: ") + selectedCurve()->name : T ("Sin curva elegida"), graphTitle, juce::Justification::centredLeft, true);
        g.setColour (colours::text.withAlpha (0.85f));
        g.setFont (uiFont (13.0f));
        juce::String info;
        if (const auto* c = selectedCurve())
        {
            info << c->name << "\n" << (c->automatic ? T ("Automática") : T ("Tuya")) << T (" · ") << juce::String (c->songs) << T (" canciones")
                 << (c->automatic ? juce::String() : T (" · ") + juce::String ((int) c->history.size()) + T (" versiones guardadas")) << "\n\n";
            info << c->references.upToFirstOccurrenceOf ("\n\n", false, false).substring (0, 700);
        }
        if (songPath.isNotEmpty()) info << "\n\n" << T ("Esta canción usa: ") << songCurve;
        g.drawFittedText (info, infoArea, juce::Justification::topLeft, 30);
    }

private:
    // ------------------------------------------------------------------ lista de curvas
    std::vector<const eqcurves::Curve*> rows() const
    {
        std::vector<const eqcurves::Curve*> v;
        if (book == nullptr) return v;
        for (const auto& c : book->userCurves()) v.push_back (&c);
        for (const auto& c : book->automaticCurves()) v.push_back (&c);
        return v;
    }
    int getNumRows() override { return (int) rows().size(); }
    void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool sel) override
    {
        const auto r = rows();
        if (row < 0 || row >= (int) r.size()) return;
        const auto* c = r[(size_t) row];
        if (sel) { g.setColour (colours::deckA.withAlpha (0.25f)); g.fillRect (0, 0, w, h); }
        g.setColour (colours::text);
        g.setFont (uiFont (14.0f, true));
        g.drawText (c->name, 10, 3, w - 20, 20, juce::Justification::centredLeft);
        g.setColour (c->automatic ? colours::dim : colours::loop);
        g.setFont (uiFont (12.0f));
        g.drawText ((c->automatic ? T ("automática · ") : T ("tuya · ")) + juce::String (c->songs) + T (" canciones")
                    + (std::any_of (c->offset.begin(), c->offset.end(), [] (float v) { return std::abs (v) > 0.05f; }) ? T (" · retocada") : juce::String()),
                    10, 21, w - 20, 16, juce::Justification::centredLeft);
    }
    void selectedRowsChanged (int) override { showCurve(); }

    const eqcurves::Curve* selectedCurve() const
    {
        const auto r = rows();
        const int i = list.getSelectedRow();
        return i >= 0 && i < (int) r.size() ? r[(size_t) i] : nullptr;
    }
    eqcurves::Curve* currentUser()
    {
        const auto* c = selectedCurve();
        return c != nullptr && ! c->automatic && book != nullptr ? book->find (c->id) : nullptr;
    }

    void showCurve()
    {
        if (const auto* c = selectedCurve())
        {
            graph.target = c->target; graph.offset = c->offset; graph.hasCurve = true;
            genres.setText (c->genres.joinIntoString (", "), juce::dontSendNotification);
            genres.setReadOnly (c->automatic);
            delBtn.setEnabled (! c->automatic); histBtn.setEnabled (! c->automatic && ! c->history.empty());
            addBtn.setEnabled (! c->automatic && ! songList.isEmpty());
            copyBtn.setEnabled (true);
        }
        else graph.hasCurve = false;
        graph.repaint(); repaint();
    }

    void setOffset (const tone::Bands& off)
    {
        if (book == nullptr) return;
        if (auto* uc = currentUser()) { uc->offset = off; uc->modified = juce::Time::currentTimeMillis(); book->save(); }
        else if (const auto* c = selectedCurve()) book->setAutoOffset (c->id, off);
        if (ctx.curvesChanged) ctx.curvesChanged();
        const int sel = list.getSelectedRow();
        list.updateContent(); list.selectRow (sel);
        showCurve(); updateSong();
    }

    void settingsChanged()
    {
        if (book == nullptr) return;
        book->settings.strength = (float) strength.getValue() / 100.0f;
        book->settings.limitDb = (float) limit.getValue();
        book->settings.deadzoneDb = (float) dead.getValue();
        book->settings.tiltDb = (float) tilt.getValue();
        book->save();
        if (ctx.curvesChanged) ctx.curvesChanged();
        updateSong (true);
    }

    void saveGenres()
    {
        auto* uc = currentUser();
        if (uc == nullptr || book == nullptr) return;
        juce::StringArray g;
        for (auto& t : juce::StringArray::fromTokens (genres.getText(), ",", {}))
        {
            const auto x = t.trim();
            if (x == "*") g.addIfNotAlreadyThere ("*");
            else if (x.isNotEmpty()) g.addIfNotAlreadyThere (setplan::genreGroup (x));
        }
        if (g == uc->genres) return;
        uc->genres = g; book->save();
        if (ctx.curvesChanged) ctx.curvesChanged();
        updateSong();
    }

    std::vector<LibEntry> chosenEntries() const
    {
        std::vector<LibEntry> v;
        for (const auto& p : songList) { LibEntry e; if (ctx.library.lookupFast (p, e)) v.push_back (e); }
        return v;
    }

    void newCurve()
    {
        if (book == nullptr) return;
        const auto es = chosenEntries();
        int measured = 0; juce::StringArray gs;
        for (const auto& e : es) { if (e.analysis.hasBands) ++measured; if (e.genre.isNotEmpty()) gs.addIfNotAlreadyThere (setplan::genreGroup (e.genre)); }
        if (measured == 0) { ctx.notify (T ("Esas canciones aún no están medidas: cárgalas una vez en un plato o analízalas (Herramientas › Analizar)")); return; }
        auto* w = new juce::AlertWindow (T ("Nueva curva"), T ("Se hará con ") + juce::String (measured) + T (" canciones. Ponle un nombre y di a qué géneros se aplica."), juce::MessageBoxIconType::NoIcon);
        w->addTextEditor ("name", gs.isEmpty() ? T ("Mi curva") : eqcurves::Book::genreTitle (gs[0]), T ("Nombre"));
        w->addTextEditor ("genres", gs.joinIntoString (", "), T ("Géneros (separados por comas)"));
        w->addButton (T ("Crear"), 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton (T ("Cancelar"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
        juce::Component::SafePointer<Content> safe (this);
        w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w, es] (int r)
        {
            if (safe == nullptr || r == 0) return;
            juce::StringArray g;
            for (auto& t : juce::StringArray::fromTokens (w->getTextEditorContents ("genres"), ",", {}))
                if (t.trim().isNotEmpty()) g.addIfNotAlreadyThere (t.trim() == "*" ? juce::String ("*") : setplan::genreGroup (t.trim()));
            auto& c = safe->book->createFromSongs (w->getTextEditorContents ("name").trim(), g, es);
            safe->list.updateContent();
            const auto rr = safe->rows();
            for (int i = 0; i < (int) rr.size(); ++i) if (rr[(size_t) i]->id == c.id) safe->list.selectRow (i);
            if (safe->ctx.curvesChanged) safe->ctx.curvesChanged();
            safe->ctx.notify (T ("Curva «") + c.name + T ("» creada con ") + juce::String (c.songs) + T (" canciones"));
        }), true);
    }

    void addToCurve()
    {
        auto* uc = currentUser();
        if (uc == nullptr || book == nullptr) return;
        if (book->addSongs (uc->id, chosenEntries()))
        {
            ctx.notify (T ("Sumadas. La curva «") + uc->name + T ("» ahora se basa en ") + juce::String (uc->songs) + T (" canciones"));
            if (ctx.curvesChanged) ctx.curvesChanged();
            const int sel = list.getSelectedRow(); list.updateContent(); list.selectRow (sel); showCurve(); updateSong();
        }
        else ctx.notify (T ("Ninguna de esas canciones está medida todavía"));
    }

    void copyCurve()
    {
        const auto* c = selectedCurve();
        if (c == nullptr || book == nullptr) return;
        eqcurves::Curve n = *c;
        n.id = "user:" + juce::Uuid().toString().substring (0, 8);
        n.automatic = false; n.history.clear();
        n.name = c->name + T (" (mía)");
        n.modified = juce::Time::currentTimeMillis();
        book->userCurves().push_back (n);
        book->save();
        list.updateContent(); list.selectRow (0 + (int) book->userCurves().size() - 1);
        if (ctx.curvesChanged) ctx.curvesChanged();
    }

    void deleteCurve()
    {
        auto* uc = currentUser();
        if (uc == nullptr) return;
        const auto id = uc->id, name = uc->name;
        juce::Component::SafePointer<Content> safe (this);
        juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, T ("Borrar la curva"), T ("¿Borrar «") + name + T ("»? Las canciones de su género volverán a la curva automática."),
            T ("Borrar"), T ("Cancelar"), nullptr, juce::ModalCallbackFunction::create ([safe, id] (int r)
            {
                if (safe == nullptr || r == 0) return;
                safe->book->remove (id);
                safe->list.updateContent(); safe->list.selectRow (0);
                if (safe->ctx.curvesChanged) safe->ctx.curvesChanged();
            }));
    }

    void historyMenu()
    {
        auto* uc = currentUser();
        if (uc == nullptr || uc->history.empty()) return;
        juce::PopupMenu m;
        for (int i = (int) uc->history.size() - 1; i >= 0; --i)
        {
            const auto& v = uc->history[(size_t) i];
            m.addItem (juce::Time (v.when).formatted ("%d/%m/%Y %H:%M") + T ("  ·  ") + juce::String (v.songs) + T (" canciones"), [this, i]
            {
                auto* c = currentUser();
                if (c == nullptr || i >= (int) c->history.size()) return;
                const auto v2 = c->history[(size_t) i];
                eqcurves::Book::snapshot (*c);
                c->target = v2.target; c->offset = v2.offset; c->songs = v2.songs;
                book->save();
                if (ctx.curvesChanged) ctx.curvesChanged();
                showCurve(); updateSong();
                ctx.notify (T ("Curva devuelta a la versión del ") + juce::Time (v2.when).formatted ("%d/%m/%Y %H:%M"));
            });
        }
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&histBtn));
    }

    void exportCurve()
    {
        const auto* c = selectedCurve();
        if (c == nullptr) return;
        const auto v = c->toVar();
        chooser = std::make_unique<juce::FileChooser> (T ("Guardar la curva"), juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile (cdSafe (c->name) + ".json"), "*.json");
        chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting, [this, v] (const juce::FileChooser& fc)
        {
            const auto f = fc.getResult();
            if (f == juce::File()) return;
            f.withFileExtension ("json").replaceWithText (juce::JSON::toString (v));
            ctx.notify (T ("Curva guardada en ") + f.getFullPathName());
        });
    }

    void importCurve()
    {
        chooser = std::make_unique<juce::FileChooser> (T ("Abrir una curva"), juce::File::getSpecialLocation (juce::File::userDocumentsDirectory), "*.json");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& fc)
        {
            const auto f = fc.getResult();
            if (! f.existsAsFile() || book == nullptr) return;
            const auto v = juce::JSON::parse (f);
            if (v["format"].toString() != "tornadj-curva-eq-1") { ctx.notify (T ("Ese archivo no es una curva de TornaDJ")); return; }
            auto c = eqcurves::Curve::fromVar (v);
            c.id = "user:" + juce::Uuid().toString().substring (0, 8);
            c.automatic = false;
            c.references = T ("Importada de ") + f.getFileName() + "\n" + c.references;
            book->userCurves().push_back (c);
            book->save();
            list.updateContent(); list.selectRow ((int) book->userCurves().size() - 1);
            if (ctx.curvesChanged) ctx.curvesChanged();
            ctx.notify (T ("Curva «") + c.name + T ("» importada"));
        });
    }

    static juce::String cdSafe (const juce::String& s) { return s.replaceCharacters ("\\/:*?\"<>|", "_________"); }

    // ------------------------------------------------------------------ canción: gráfica y A/B
    void loadSong (int idx)
    {
        if (idx < 0 || idx >= songList.size()) return;
        songPath = songList[idx];
        excludeBtn.setToggleState (book != nullptr && book->isExcluded (songPath), juce::dontSendNotification);
        player.clear();
        songAudio.setSize (0, 0);
        updateSong();
        // decodificar en segundo plano (para escuchar antes y después)
        juce::Component::SafePointer<Content> safe (this);
        const auto path = songPath;
        launchBackground ([safe, path]
        {
            juce::AudioFormatManager fm; fm.registerBasicFormats();
            auto buf = std::make_shared<juce::AudioBuffer<float>>();
            double sr = 0; juce::String err;
            const bool ok = analyzer::decodeFile (fm, juce::File (path), *buf, sr, err);
            tone::Bands b {};
            const bool measured = ok && tone::measureBands (*buf, sr, b);
            juce::MessageManager::callAsync ([safe, path, buf, sr, ok, measured, b]
            {
                if (safe == nullptr || safe->songPath != path) return;
                if (! ok) { safe->ctx.notify (T ("No se pudo leer esa canción")); return; }
                safe->songAudio = std::move (*buf); safe->songRate = sr;
                if (measured) { safe->ctx.library.storeBands (juce::File (path), b); safe->songBands = b; safe->songMeasured = true; }
                safe->updateSong (true);
            });
        }, 8);
    }

    void updateSong (bool rebuildAudio = false)
    {
        graph.hasSong = false;
        songCurve.clear();
        if (songPath.isNotEmpty() && book != nullptr)
        {
            LibEntry e;
            if (! ctx.library.lookupFast (songPath, e)) e.path = songPath;
            if (songMeasured) { std::copy (songBands.begin(), songBands.end(), e.analysis.bands.begin()); e.analysis.hasBands = true; }
            if (e.analysis.hasBands)
            {
                tone::Settings keep = book->settings;
                book->settings.strength = (float) strength.getValue() / 100.0f; book->settings.limitDb = (float) limit.getValue();
                book->settings.deadzoneDb = (float) dead.getValue(); book->settings.tiltDb = (float) tilt.getValue();
                graph.corr = book->correctionFor (e, &songCurve);
                book->settings = keep;
                std::copy (e.analysis.bands.begin(), e.analysis.bands.end(), graph.song.begin());
                graph.hasSong = true;
            }
        }
        graph.repaint(); repaint();
        if (rebuildAudio && songAudio.getNumSamples() > 0)
        {
            // ecualizar la canción entera y medir su volumen tarda hasta un par de segundos: en segundo plano
            // (antes congelaba la ventana 1 s al elegir una canción o mover un control)
            auto a = std::make_shared<juce::AudioBuffer<float>>(); a->makeCopyOf (songAudio);
            const auto corr = graph.corr;
            const double rate = songRate;
            const int ticket = ++audioTicket;
            juce::Component::SafePointer<Content> safe (this);
            launchBackground ([safe, a, corr, rate, ticket]
            {
                auto b = std::make_shared<juce::AudioBuffer<float>>(); b->makeCopyOf (*a);
                tone::GraphicEq eq; eq.prepare (rate); eq.setTarget (corr); eq.processBuffer (*b);
                const auto l = ABPlayer::measureLufs (*a, rate, *b, rate);
                juce::MessageManager::callAsync ([safe, a, b, rate, ticket, l]
                {
                    if (safe == nullptr || ticket != safe->audioTicket) return;   // ya se pidió otra versión: esta sobra
                    safe->player.setAudio (std::move (*a), rate, std::move (*b), rate, {}, 0, T ("A · Como está"), T ("B · Con su curva"), {}, &l);
                });
            }, 4);
        }
    }

    // ------------------------------------------------------------------ lote
    void showBatch();

    AppContext& ctx;
    eqcurves::Book* book = nullptr;
    juce::ListBox list { "curvas", this };
    CurveGraph graph;
    juce::TextButton viewBars, viewCurve, pickBtn;
    juce::Rectangle<int> step1, step2, graphTitle;
    ABPlayer player;
    juce::TextButton newBtn, addBtn, copyBtn, delBtn, histBtn, resetBtn, impBtn, expBtn, batchBtn;
    juce::ToggleButton enabled, excludeBtn;
    juce::Slider strength, limit, dead, tilt;
    juce::Label strengthL, limitL, deadL, tiltL, genresL;
    juce::TextEditor genres;
    juce::ComboBox songs;
    juce::StringArray songList;
    juce::String songPath, songCurve;
    juce::AudioBuffer<float> songAudio;
    double songRate = 44100;
    tone::Bands songBands {};
    bool songMeasured = false;
    int audioTicket = 0;
    juce::Rectangle<int> infoArea;
    std::unique_ptr<juce::FileChooser> chooser;
};

// ============================================================================================= lote
namespace
{
class BatchPanel : public juce::Component
{
public:
    BatchPanel (AppContext& c, const juce::StringArray& p) : ctx (c), paths (p)
    {
        auto lbl = [this] (juce::Label& l, const char* t) { l.setText (T (t), juce::dontSendNotification); l.setColour (juce::Label::textColourId, colours::text); addAndMakeVisible (l); };
        lbl (folderL, "Carpeta de destino (los originales nunca se tocan)");
        lbl (formatL, "Formato");
        lbl (targetL, "¿Dónde va a sonar?");
        folder.setText (juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile (juce::String::fromUTF8 ("TornaDJ Procesadas")).getFullPathName());
        addAndMakeVisible (folder);
        pick.setButtonText (T ("Elegir…"));
        pick.onClick = [this]
        {
            chooser = std::make_unique<juce::FileChooser> (T ("Carpeta de destino"), juce::File (folder.getText()));
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories, [this] (const juce::FileChooser& fc)
            { if (fc.getResult() != juce::File()) folder.setText (fc.getResult().getFullPathName()); });
        };
        addAndMakeVisible (pick);
        format.addItem (T ("Igual que el original"), 1); format.addItem (T ("FLAC (sin pérdida)"), 2);
        format.addItem (T ("MP3 a 320 kbps (se recomprime: pierde un poco)"), 3); format.addItem (T ("WAV de 24 bits"), 4);
        format.setSelectedId (1);
        format.onChange = [this] { repaint(); };
        addAndMakeVisible (format);
        for (int i = 0; i < (int) processed::targets().size(); ++i) target.addItem (T (processed::targets()[(size_t) i].name), i + 1);
        target.setSelectedId (1);
        addAndMakeVisible (target);
        curve.setButtonText (T ("Ecualizar cada canción con la curva de su género"));
        curve.setToggleState (true, juce::dontSendNotification);
        limiter.setButtonText (T ("Limitador de pico real (sin saturar nunca)"));
        limiter.setToggleState (true, juce::dontSendNotification);
        keep.setButtonText (T ("Mantener las subcarpetas"));
        keep.setToggleState (true, juce::dontSendNotification);
        for (auto* b : { &curve, &limiter, &keep }) addAndMakeVisible (b);
        dry.setButtonText (T ("Simulacro (no escribe nada)"));
        dry.onClick = [this] { run (true); };
        go.setButtonText (T ("Procesar"));
        setAccent (go, colours::loop);
        go.onClick = [this] { run (false); };
        addAndMakeVisible (dry); addAndMakeVisible (go);
        report.setMultiLine (true); report.setReadOnly (true);
        report.setColour (juce::TextEditor::backgroundColourId, colours::well);
        addAndMakeVisible (report);
        setSize (680, 560);
        summary();
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (14);
        folderL.setBounds (r.removeFromTop (20));
        { auto x = r.removeFromTop (28); pick.setBounds (x.removeFromRight (90)); x.removeFromRight (6); folder.setBounds (x); }
        r.removeFromTop (8);
        formatL.setBounds (r.removeFromTop (20)); format.setBounds (r.removeFromTop (28)); r.removeFromTop (8);
        targetL.setBounds (r.removeFromTop (20)); target.setBounds (r.removeFromTop (28)); r.removeFromTop (8);
        curve.setBounds (r.removeFromTop (26)); limiter.setBounds (r.removeFromTop (26)); keep.setBounds (r.removeFromTop (26));
        r.removeFromTop (8);
        { auto x = r.removeFromTop (32); go.setBounds (x.removeFromRight (140)); x.removeFromRight (8); dry.setBounds (x.removeFromRight (220)); }
        r.removeFromTop (8);
        report.setBounds (r);
    }
    void paint (juce::Graphics& g) override { g.fillAll (colours::panel); }

private:
    processed::Options options() const
    {
        processed::Options o;
        o.folder = juce::File (folder.getText());
        o.format = (processed::Format) (format.getSelectedId() - 1);
        o.target = target.getSelectedId() - 1;
        o.applyCurve = curve.getToggleState();
        o.limiter = limiter.getToggleState();
        o.keepFolders = keep.getToggleState();
        // carpeta común de todas las canciones (para copiar las subcarpetas)
        juce::File root;
        for (const auto& p : paths)
        {
            const auto d = juce::File (p).getParentDirectory();
            if (root == juce::File()) root = d;
            while (root != juce::File() && ! (d == root || d.isAChildOf (root))) root = root.getParentDirectory();
        }
        o.commonRoot = root;
        return o;
    }

    void summary()
    {
        juce::int64 bytes = 0;
        for (const auto& p : paths) bytes += juce::File (p).getSize();
        const double gb = bytes / 1073741824.0;
        const auto freeB = juce::File (folder.getText()).getParentDirectory().getBytesFreeOnVolume();
        report.setText (juce::String (paths.size()) + T (" canciones elegidas (") + juce::String (gb, 2) + T (" GB). Espacio libre en el destino: ")
                        + juce::String (freeB / 1073741824.0, 1) + T (" GB.\n\nConsejo: haz primero el simulacro y escucha dos o tres canciones en «Comparar» antes de procesar todo.\n")
                        + T ("Si un lote se interrumpe, al volver a procesar se salta lo que ya se guardó."));
    }

    void run (bool dryRun)
    {
        if (running) return;
        const auto o = options();
        if (o.folder.getFullPathName().isEmpty()) return;
        auto* book = ctx.curves;
        // lo que se hará con cada canción
        struct Job { juce::File src, dst; tone::Bands corr {}; juce::String curveName; bool measured = false; };
        auto jobs = std::make_shared<std::vector<Job>>();
        int skip = 0, unmeasured = 0, excluded = 0;
        std::map<juce::String, int> perCurve;
        for (const auto& p : paths)
        {
            Job j; j.src = juce::File (p); j.dst = processed::destinationFor (j.src, o);
            LibEntry e;
            if (! ctx.library.lookupFast (p, e)) e.path = p;
            if (book != nullptr && o.applyCurve)
            {
                j.corr = book->correctionFor (e, &j.curveName);
                if (! e.analysis.hasBands) ++unmeasured;
                if (book->isExcluded (p)) ++excluded;
            }
            if (j.dst.existsAsFile()) ++skip;
            ++perCurve[j.curveName.isEmpty() ? T ("(sin curva)") : j.curveName];
            jobs->push_back (j);
        }
        juce::String txt;
        txt << (dryRun ? T ("SIMULACRO — no se escribió nada.\n\n") : T ("Procesando en segundo plano (se ve en las tareas)…\n\n"));
        txt << T ("Se procesarán ") << juce::String ((int) jobs->size() - skip) << T (" canciones; ") << juce::String (skip) << T (" ya estaban en el destino y se saltan.\n");
        if (unmeasured > 0) txt << juce::String (unmeasured) << T (" no están medidas todavía: se guardan sin ecualizar (solo el volumen). Cárgalas una vez o analízalas.\n");
        if (excluded > 0) txt << juce::String (excluded) << T (" están marcadas «No ecualizar».\n");
        txt << T ("\nCurvas que se usarán:\n");
        for (const auto& [n, k] : perCurve) txt << T ("  • ") << n << T (": ") << juce::String (k) << "\n";
        const auto& t = processed::targets()[(size_t) juce::jlimit (0, (int) processed::targets().size() - 1, o.target)];
        txt << T ("\nVolumen: ") << T (t.name) << T ("\nDestino: ") << o.folder.getFullPathName() << "\n";
        if (o.format == processed::Format::Mp3 || (o.format == processed::Format::SameAsOriginal && paths.joinIntoString ("|").containsIgnoreCase (".mp3")))
            txt << T ("\nOjo: los MP3 se recomprimen (a 320 kbps, la mejor calidad posible), lo que pierde un poco cada vez. En FLAC no se pierde nada.\n");
        if (dryRun)
        {
            txt << T ("\nPrimeras canciones:\n");
            for (size_t i = 0; i < juce::jmin ((size_t) 15, jobs->size()); ++i)
            {
                const auto& j = (*jobs)[i];
                float mx = 0; for (float v : j.corr) mx = std::max (mx, std::abs (v));
                txt << T ("  • ") << j.src.getFileName() << T ("  →  ") << j.dst.getFileName() << T ("  (") << j.curveName << T (", hasta ") << juce::String (mx, 1) << T (" dB)") << "\n";
            }
            report.setText (txt);
            return;
        }
        report.setText (txt);
        running = true;
        auto stop = std::make_shared<std::atomic<bool>> (false);
        const int task = ctx.tasks.begin (T ("Guardar ") + juce::String ((int) jobs->size()) + T (" canciones procesadas"), [stop] { stop->store (true); });
        auto* tasks = &ctx.tasks;
        juce::Component::SafePointer<BatchPanel> safe (this);
        auto notify = ctx.notify;
        launchBackground ([jobs, o, stop, task, tasks, safe, notify]
        {
            int done = 0, failed = 0, skipped = 0;
            juce::StringArray errors;
            for (size_t i = 0; i < jobs->size() && ! stop->load(); ++i)
            {
                const auto& j = (*jobs)[i];
                const auto r = processed::processFile (j.src, j.dst, j.corr, o, stop.get());
                if (r.skipped) ++skipped; else if (r.ok) ++done; else { ++failed; errors.add (j.src.getFileName() + ": " + r.error); }
                const float fr = (float) (i + 1) / (float) jobs->size();
                const auto name = j.src.getFileName();
                juce::MessageManager::callAsync ([tasks, task, fr, name] { tasks->progress (task, fr, name); });
            }
            juce::MessageManager::callAsync ([=]
            {
                const juce::String res = juce::String (done) + T (" guardadas, ") + juce::String (skipped) + T (" ya estaban, ") + juce::String (failed) + T (" con error");
                tasks->end (task, res, failed > 0);
                if (notify) notify (T ("Canciones procesadas: ") + res);
                if (safe != nullptr)
                {
                    safe->running = false;
                    safe->report.setText (safe->report.getText() + T ("\nTerminado: ") + res + (errors.isEmpty() ? juce::String() : T ("\n\nErrores:\n") + errors.joinIntoString ("\n")));
                }
            });
        }, 12);
    }

    AppContext& ctx;
    juce::StringArray paths;
    juce::Label folderL, formatL, targetL;
    juce::TextEditor folder, report;
    juce::TextButton pick, dry, go;
    juce::ComboBox format, target;
    juce::ToggleButton curve, limiter, keep;
    std::unique_ptr<juce::FileChooser> chooser;
    bool running = false;
};
} // namespace

void SoundLabWindow::Content::showBatch()
{
    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned (new BatchPanel (ctx, songList.isEmpty() ? juce::StringArray() : songList));
    o.dialogTitle = T ("Guardar canciones procesadas");
    o.dialogBackgroundColour = colours::panel;
    o.useNativeTitleBar = false;
    o.resizable = true;
    o.componentToCentreAround = this;
    launchWithAllButtons (o);
}

// =====================================================================================================
SoundLabWindow::SoundLabWindow (AppContext& c, const juce::StringArray& paths)
    : juce::DocumentWindow (T ("TornaDJ · Sonido parejo por género"), colours::panel, juce::DocumentWindow::allButtons)
{
    setUsingNativeTitleBar (true);
    content = new Content (c, paths);
    setContentOwned (content, true);
    setResizable (true, false);
    centreWithSize (getWidth(), getHeight()); setupToolWindow (*this);
}
SoundLabWindow::~SoundLabWindow() = default;
void SoundLabWindow::closeButtonPressed() { if (content != nullptr) content->stopPlayback(); setVisible (false); }
void SoundLabWindow::setSongs (const juce::StringArray& paths) { if (content != nullptr) content->setSongs (paths); }
} // namespace torna
