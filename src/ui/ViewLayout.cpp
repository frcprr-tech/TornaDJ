// TornaDJ — «Mi vista»: paneles que el usuario coloca a su gusto
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ViewLayout.h"
#include "library/Library.h"

namespace torna
{
juce::String ViewLayout::panelName (int i)
{
    switch (i)
    {
        case Waves:   return T ("Ondas");
        case DeckA:   return T ("Plato A");
        case Mixer:   return T ("Mezclador");
        case DeckB:   return T ("Plato B");
        case Library: return T ("Biblioteca");
        case Side:    return T ("Pestañas (automix, sampler, evento)");
        case Video:   return T ("Vídeo fijo");
        default:      return {};
    }
}

juce::StringArray ViewLayout::presetNames()
{
    return { T ("Clásica"), T ("Ondas grandes"), T ("Karaoke (vídeo grande)"), T ("Ondas verticales"), T ("Solo biblioteca y automix") };
}

ViewLayout ViewLayout::preset (int which)
{
    ViewLayout v;
    auto set = [&v] (int i, float x, float y, float w, float h, bool on = true) { v.p[(size_t) i] = { on, { x, y, w, h } }; };
    switch (which)
    {
        case 1:   // ondas grandes
            set (Waves, 0, 0, 1, 0.26f); set (DeckA, 0, 0.26f, 0.4f, 0.36f); set (Mixer, 0.4f, 0.26f, 0.2f, 0.36f); set (DeckB, 0.6f, 0.26f, 0.4f, 0.36f);
            set (Library, 0, 0.62f, 0.72f, 0.38f); set (Side, 0.72f, 0.62f, 0.28f, 0.38f); set (Video, 0.6f, 0.62f, 0.4f, 0.38f, false);
            v.name = T ("Ondas grandes"); break;
        case 2:   // karaoke: vídeo fijo grande + automix al lado
            set (Waves, 0, 0, 1, 0.1f); set (DeckA, 0, 0.1f, 0.4f, 0.36f); set (Mixer, 0.4f, 0.1f, 0.2f, 0.36f); set (DeckB, 0.6f, 0.1f, 0.4f, 0.36f);
            set (Library, 0, 0.46f, 0.3f, 0.54f); set (Video, 0.3f, 0.46f, 0.45f, 0.54f); set (Side, 0.75f, 0.46f, 0.25f, 0.54f);
            v.name = T ("Karaoke"); break;
        case 3:   // ondas verticales en el centro, entre los platos
            set (DeckA, 0, 0, 0.33f, 0.56f); set (Waves, 0.33f, 0, 0.14f, 0.56f); set (Mixer, 0.47f, 0, 0.2f, 0.56f); set (DeckB, 0.67f, 0, 0.33f, 0.56f);
            set (Library, 0, 0.56f, 0.72f, 0.44f); set (Side, 0.72f, 0.56f, 0.28f, 0.44f); set (Video, 0.6f, 0.56f, 0.4f, 0.44f, false);
            v.verticalWaves = true; v.name = T ("Ondas verticales"); break;
        case 4:   // escuchar y programar: lista grande y automix
            set (Waves, 0, 0, 1, 0.1f); set (DeckA, 0, 0.1f, 0.4f, 0.36f, false); set (Mixer, 0.4f, 0.1f, 0.2f, 0.36f, false); set (DeckB, 0.6f, 0.1f, 0.4f, 0.36f, false);
            set (Library, 0, 0.1f, 0.62f, 0.9f); set (Side, 0.62f, 0.1f, 0.38f, 0.9f); set (Video, 0.6f, 0.5f, 0.4f, 0.5f, false);
            v.name = T ("Biblioteca y automix"); break;
        default:  // clásica
            set (Waves, 0, 0, 1, 0.14f); set (DeckA, 0, 0.14f, 0.4f, 0.4f); set (Mixer, 0.4f, 0.14f, 0.2f, 0.4f); set (DeckB, 0.6f, 0.14f, 0.4f, 0.4f);
            set (Library, 0, 0.54f, 0.73f, 0.46f); set (Side, 0.73f, 0.54f, 0.27f, 0.46f); set (Video, 0.6f, 0.54f, 0.4f, 0.46f, false);
            v.name = T ("Mi vista"); break;
    }
    return v;
}

juce::var ViewLayout::toVar() const
{
    auto* o = new juce::DynamicObject();
    o->setProperty ("app", "TornaDJ");
    o->setProperty ("tipo", "vista");
    o->setProperty ("nombre", name);
    o->setProperty ("ondasVerticales", verticalWaves);
    juce::Array<juce::var> arr;
    for (int i = 0; i < NumPanels; ++i)
    {
        auto* q = new juce::DynamicObject();
        q->setProperty ("on", p[(size_t) i].on);
        const auto& r = p[(size_t) i].r;
        q->setProperty ("x", r.getX()); q->setProperty ("y", r.getY()); q->setProperty ("w", r.getWidth()); q->setProperty ("h", r.getHeight());
        arr.add (juce::var (q));
    }
    o->setProperty ("paneles", arr);
    return juce::var (o);
}

ViewLayout ViewLayout::fromVar (const juce::var& v)
{
    ViewLayout l = preset (0);
    if (! v.isObject()) return l;
    if (v.hasProperty ("nombre")) l.name = v["nombre"].toString();
    l.verticalWaves = (bool) v["ondasVerticales"];
    if (auto* a = v["paneles"].getArray())
        for (int i = 0; i < juce::jmin ((int) NumPanels, a->size()); ++i)
        {
            const auto& q = a->getReference (i);
            auto r = juce::Rectangle<float> ((float) q["x"], (float) q["y"], (float) q["w"], (float) q["h"]);
            // a salvo de archivos raros: dentro de la ventana y con un tamaño mínimo
            r = r.withSize (juce::jlimit (0.05f, 1.0f, r.getWidth()), juce::jlimit (0.05f, 1.0f, r.getHeight()));
            r.setPosition (juce::jlimit (0.0f, 1.0f - r.getWidth(), r.getX()), juce::jlimit (0.0f, 1.0f - r.getHeight(), r.getY()));
            l.p[(size_t) i] = { (bool) q["on"], r };
        }
    return l;
}

bool ViewLayout::overlaps (int i) const
{
    if (! p[(size_t) i].on) return false;
    for (int j = 0; j < NumPanels; ++j)
        if (j != i && p[(size_t) j].on)
        {
            const auto x = p[(size_t) i].r.getIntersection (p[(size_t) j].r);
            if (x.getWidth() > 0.004f && x.getHeight() > 0.004f) return true;
        }
    return false;
}

juce::File ViewLayout::folder() { return Library::dataDirectory().getChildFile ("vistas"); }

juce::Array<juce::File> ViewLayout::savedViews()
{
    auto files = folder().findChildFiles (juce::File::findFiles, false, "*.tdjvista");
    files.sort();
    return files;
}

// ------------------------------------------------------------------------------------------------
LayoutEditor::LayoutEditor (AppContext& c, const ViewLayout& start, std::function<void (const ViewLayout&)> pv,
                            std::function<void (const ViewLayout&, bool)> d)
    : ctx (c), lay (start), original (start), preview (std::move (pv)), done (std::move (d))
{
    setWantsKeyboardFocus (true);
    from.addItem (T ("Empezar desde…"), 1);
    for (int i = 0; i < ViewLayout::presetNames().size(); ++i) from.addItem (ViewLayout::presetNames()[i], i + 2);
    from.setSelectedId (1, juce::dontSendNotification);
    from.onChange = [this]
    {
        if (from.getSelectedId() < 2) return;
        const auto keepName = lay.name;
        lay = ViewLayout::preset (from.getSelectedId() - 2);
        if (keepName.isNotEmpty() && keepName != T ("Mi vista")) lay.name = keepName;
        from.setSelectedId (1, juce::dontSendNotification);
        syncControls(); changed();
    };
    addAndMakeVisible (from);
    for (int i = 0; i < ViewLayout::NumPanels; ++i)
    {
        auto& b = shows[(size_t) i];
        b.setButtonText (i == ViewLayout::Side ? T ("Pestañas") : ViewLayout::panelName (i));
        b.setTooltip (i == ViewLayout::Video ? T ("Un vídeo siempre visible en su propio panel (la pestaña VÍDEO desaparece)")
                                             : T ("Mostrar u ocultar: ") + ViewLayout::panelName (i));
        b.onClick = [this, i] { lay.p[(size_t) i].on = shows[(size_t) i].getToggleState(); changed(); };
        addAndMakeVisible (b);
    }
    vertical.setButtonText (T ("Ondas verticales"));
    vertical.setTooltip (T ("Las ondas de los dos platos en vertical (el tiempo corre hacia abajo, como en una partitura)"));
    vertical.onClick = [this] { lay.verticalWaves = vertical.getToggleState(); placeWaves (lay.verticalWaves); changed(); };
    magnet.setButtonText (T ("Imán y empujar"));
    magnet.setTooltip (T ("Los bordes se pegan a los de los otros paneles y, al mover uno encima de otro, lo empuja en vez de taparlo"));
    magnet.setToggleState (ctx.props.getUserSettings()->getBoolValue ("layoutMagnet", true), juce::dontSendNotification);
    magnet.onClick = [this] { ctx.props.getUserSettings()->setValue ("layoutMagnet", magnet.getToggleState()); };
    addAndMakeVisible (magnet);
    addAndMakeVisible (vertical);
    name.setTextToShowWhenEmpty (T ("Nombre de la vista"), colours::dim);
    name.onTextChange = [this] { lay.name = name.getText().trim(); };
    addAndMakeVisible (name);
    save.setButtonText (T ("Guardar y usar")); setAccent (save, colours::loop);
    save.onClick = [this]
    {
        if (lay.name.isEmpty()) lay.name = T ("Mi vista");
        ViewLayout::folder().createDirectory();
        const auto f = ViewLayout::folder().getChildFile (juce::File::createLegalFileName (lay.name) + ".tdjvista");
        f.replaceWithText (lay.toJson());
        auto cb = done; auto l = lay;
        cb (l, true);   // puede destruir este editor: no tocar miembros después
    };
    exportB.setButtonText (T ("Exportar…"));
    exportB.setTooltip (T ("Guardar la vista en un archivo .tdjvista para compartirla o llevarla a otro equipo"));
    exportB.onClick = [this]
    {
        chooser = std::make_unique<juce::FileChooser> (T ("Exportar la vista"),
                      juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile (juce::File::createLegalFileName (lay.name.isEmpty() ? T ("Mi vista") : lay.name) + ".tdjvista"),
                      "*.tdjvista");
        chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting, [this] (const juce::FileChooser& fc)
        {
            const auto f = fc.getResult();
            if (f == juce::File()) return;
            ctx.notify (f.withFileExtension ("tdjvista").replaceWithText (lay.toJson()) ? T ("Vista exportada: ") + f.getFileName() : T ("No se pudo guardar el archivo"));
        });
    };
    importB.setButtonText (T ("Importar…"));
    importB.setTooltip (T ("Abrir una vista .tdjvista que te pasaron"));
    importB.onClick = [this]
    {
        chooser = std::make_unique<juce::FileChooser> (T ("Importar una vista"), juce::File::getSpecialLocation (juce::File::userDocumentsDirectory), "*.tdjvista");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& fc)
        {
            const auto f = fc.getResult();
            if (! f.existsAsFile()) return;
            const auto v = juce::JSON::parse (f);
            if (v["tipo"].toString() != "vista") { ctx.notify (T ("Ese archivo no es una vista de TornaDJ")); return; }
            lay = ViewLayout::fromVar (v);
            syncControls(); changed();
        });
    };
    cancel.setButtonText (T ("Cancelar"));
    cancel.onClick = [this] { auto cb = done; auto o = original; cb (o, false); };
    for (auto* b : { &save, &exportB, &importB, &cancel }) addAndMakeVisible (*b);
    syncControls();
}

void LayoutEditor::syncControls()
{
    for (int i = 0; i < ViewLayout::NumPanels; ++i) shows[(size_t) i].setToggleState (lay.p[(size_t) i].on, juce::dontSendNotification);
    vertical.setToggleState (lay.verticalWaves, juce::dontSendNotification);
    name.setText (lay.name, false);
}

void LayoutEditor::changed()
{
    if (preview) preview (lay);
    repaint();
}

juce::Rectangle<float> LayoutEditor::toScreen (juce::Rectangle<float> f) const
{
    const auto w = work.toFloat();
    return { w.getX() + f.getX() * w.getWidth(), w.getY() + f.getY() * w.getHeight(), f.getWidth() * w.getWidth(), f.getHeight() * w.getHeight() };
}

int LayoutEditor::hitTest (juce::Point<int> pt, int& edges) const
{
    edges = 0;
    if (bar.contains (pt)) return -1;
    // de delante hacia atrás: el vídeo y las pestañas suelen ir encima
    for (int i = ViewLayout::NumPanels - 1; i >= 0; --i)
    {
        if (! lay.p[(size_t) i].on) continue;
        const auto r = toScreen (lay.p[(size_t) i].r);
        if (! r.expanded (6).contains (pt.toFloat())) continue;
        const float m = 10.0f;
        if (std::abs (pt.x - r.getX()) < m) edges |= 1;
        if (std::abs (pt.x - r.getRight()) < m) edges |= 2;
        if (std::abs (pt.y - r.getY()) < m) edges |= 4;
        if (std::abs (pt.y - r.getBottom()) < m) edges |= 8;
        return i;
    }
    return -1;
}

void LayoutEditor::mouseMove (const juce::MouseEvent& e)
{
    int ed = 0;
    const int h = hitTest (e.getPosition(), ed);
    if (h != hover || ed != hoverEdges) { hover = h; hoverEdges = ed; repaint(); }
    using MC = juce::MouseCursor;
    setMouseCursor (h < 0 ? MC::NormalCursor
                  : ((ed & 3) && (ed & 12)) ? ((ed == 5 || ed == 10) ? MC::TopLeftCornerResizeCursor : MC::TopRightCornerResizeCursor)
                  : (ed & 3) ? MC::LeftRightResizeCursor : (ed & 12) ? MC::UpDownResizeCursor : MC::DraggingHandCursor);
}

void LayoutEditor::mouseDown (const juce::MouseEvent& e)
{
    dragPanel = hitTest (e.getPosition(), dragEdges);
    if (dragPanel >= 0) { dragStart = lay.p[(size_t) dragPanel].r; dragStartAll = lay.p; }
}

void LayoutEditor::mouseDrag (const juce::MouseEvent& e)
{
    if (dragPanel < 0 || work.isEmpty()) return;
    // en fracciones del área, con imán a una rejilla de 1/48
    const float dx = e.getDistanceFromDragStartX() / (float) work.getWidth();
    const float dy = e.getDistanceFromDragStartY() / (float) work.getHeight();
    auto snap = [] (float v) { return std::round (v * 48.0f) / 48.0f; };
    auto r = dragStart;
    const float minW = 0.08f, minH = 0.08f;
    if (dragEdges == 0)
    {
        r.setPosition (juce::jlimit (0.0f, 1.0f - r.getWidth(), snap (r.getX() + dx)), juce::jlimit (0.0f, 1.0f - r.getHeight(), snap (r.getY() + dy)));
    }
    else
    {
        float l = r.getX(), t = r.getY(), rt = r.getRight(), b = r.getBottom();
        if (dragEdges & 1) l = juce::jlimit (0.0f, rt - minW, snap (l + dx));
        if (dragEdges & 2) rt = juce::jlimit (l + minW, 1.0f, snap (rt + dx));
        if (dragEdges & 4) t = juce::jlimit (0.0f, b - minH, snap (t + dy));
        if (dragEdges & 8) b = juce::jlimit (t + minH, 1.0f, snap (b + dy));
        r = { l, t, rt - l, b - t };
    }
    const bool mag = magnet.getToggleState();
    if (mag) r = magnetize (r, dragEdges);
    // siempre desde cómo estaban todos al empezar: empujar no se acumula al ir y volver
    auto next = dragStartAll;
    next[(size_t) dragPanel].r = r;
    if (mag)
    {
        const auto keep = lay.p;
        lay.p = next;
        pushOthers (dragPanel);
        next = lay.p;
        lay.p = keep;
    }
    bool diff = false;
    for (int i = 0; i < ViewLayout::NumPanels; ++i) diff = diff || next[(size_t) i].r != lay.p[(size_t) i].r;
    if (diff) { for (int i = 0; i < ViewLayout::NumPanels; ++i) lay.p[(size_t) i].r = next[(size_t) i].r; changed(); }
}

juce::Rectangle<float> LayoutEditor::magnetize (juce::Rectangle<float> r, int edges) const
{
    // distancia de imán: unos 14 píxeles en pantalla
    const float tx = work.getWidth() > 0 ? 14.0f / work.getWidth() : 0.01f, ty = work.getHeight() > 0 ? 14.0f / work.getHeight() : 0.01f;
    std::vector<float> xs { 0.0f, 1.0f }, ys { 0.0f, 1.0f };
    for (int i = 0; i < ViewLayout::NumPanels; ++i)
    {
        if (i == dragPanel || ! lay.p[(size_t) i].on) continue;
        const auto o = dragStartAll[(size_t) i].r;
        xs.push_back (o.getX()); xs.push_back (o.getRight());
        ys.push_back (o.getY()); ys.push_back (o.getBottom());
    }
    auto nearest = [] (float v, const std::vector<float>& cands, float tol, float& best)
    {
        float bestD = tol; bool found = false;
        for (auto c : cands) if (std::abs (c - v) < bestD) { bestD = std::abs (c - v); best = c; found = true; }
        return found;
    };
    float l = r.getX(), t = r.getY(), rt = r.getRight(), b = r.getBottom(), s = 0;
    if (edges == 0)
    {
        // mover: se pega el borde (izquierdo o derecho; arriba o abajo) que quede más cerca
        float dl = 1e9f, dr = 1e9f, dt = 1e9f, db = 1e9f;
        if (nearest (l, xs, tx, s)) dl = s - l;
        if (nearest (rt, xs, tx, s)) dr = s - rt;
        if (nearest (t, ys, ty, s)) dt = s - t;
        if (nearest (b, ys, ty, s)) db = s - b;
        const float mx = std::abs (dl) <= std::abs (dr) ? dl : dr, my = std::abs (dt) <= std::abs (db) ? dt : db;
        if (std::abs (mx) < 1.0f) r.translate (mx, 0);
        if (std::abs (my) < 1.0f) r.translate (0, my);
        return r.withPosition (juce::jlimit (0.0f, 1.0f - r.getWidth(), r.getX()), juce::jlimit (0.0f, 1.0f - r.getHeight(), r.getY()));
    }
    if ((edges & 1) && nearest (l, xs, tx, s) && s < rt - 0.05f) l = s;
    if ((edges & 2) && nearest (rt, xs, tx, s) && s > l + 0.05f) rt = s;
    if ((edges & 4) && nearest (t, ys, ty, s) && s < b - 0.05f) t = s;
    if ((edges & 8) && nearest (b, ys, ty, s) && s > t + 0.05f) b = s;
    return { l, t, rt - l, b - t };
}

void LayoutEditor::pushOthers (int moved)
{
    // en cadena: el que se empuja puede empujar a otro (hasta que no haya solapes o pocas vueltas)
    const float minW = 0.08f, minH = 0.08f;
    std::vector<int> queue { moved };
    std::array<bool, ViewLayout::NumPanels> fixed {};
    fixed[(size_t) moved] = true;
    for (size_t qi = 0; qi < queue.size() && qi < 24; ++qi)
    {
        const auto a = lay.p[(size_t) queue[qi]].r;
        for (int i = 0; i < ViewLayout::NumPanels; ++i)
        {
            if (fixed[(size_t) i] || ! lay.p[(size_t) i].on) continue;
            auto& o = lay.p[(size_t) i].r;
            const auto inter = a.getIntersection (o);
            if (inter.getWidth() <= 0.001f || inter.getHeight() <= 0.001f) continue;
            // se empuja por el lado en que menos se solapan
            const float pushR = a.getRight() - o.getX(), pushL = o.getRight() - a.getX();
            const float pushD = a.getBottom() - o.getY(), pushU = o.getBottom() - a.getY();
            const float m = juce::jmin (pushR, pushL, juce::jmin (pushD, pushU));
            if (m == pushR)      { const float nx = a.getRight(); o = { nx, o.getY(), juce::jmax (minW, juce::jmin (o.getWidth(), 1.0f - nx)), o.getHeight() }; if (o.getRight() > 1.0f) o.setX (1.0f - o.getWidth()); }
            else if (m == pushL) { const float nr = a.getX(); const float w = juce::jmax (minW, juce::jmin (o.getWidth(), nr)); o = { nr - w, o.getY(), w, o.getHeight() }; if (o.getX() < 0) o.setX (0); }
            else if (m == pushD) { const float ny = a.getBottom(); o = { o.getX(), ny, o.getWidth(), juce::jmax (minH, juce::jmin (o.getHeight(), 1.0f - ny)) }; if (o.getBottom() > 1.0f) o.setY (1.0f - o.getHeight()); }
            else                 { const float nb = a.getY(); const float h = juce::jmax (minH, juce::jmin (o.getHeight(), nb)); o = { o.getX(), nb - h, o.getWidth(), h }; if (o.getY() < 0) o.setY (0); }
            fixed[(size_t) i] = true;
            queue.push_back (i);
        }
    }
}

void LayoutEditor::placeWaves (bool verticalWaves)
{
    using V = ViewLayout;
    // la franja que ocupan ondas, platos y mezclador
    float top = 1.0f, bottom = 0.0f;
    for (int i : { (int) V::Waves, (int) V::DeckA, (int) V::Mixer, (int) V::DeckB })
        if (lay.p[(size_t) i].on) { top = juce::jmin (top, lay.p[(size_t) i].r.getY()); bottom = juce::jmax (bottom, lay.p[(size_t) i].r.getBottom()); }
    if (bottom <= top) { top = 0; bottom = 0.56f; }
    const float h = bottom - top;
    auto set = [this] (int i, float x, float y, float w, float hh) { lay.p[(size_t) i].r = { x, y, w, hh }; };
    if (verticalWaves)
    {
        // como en la plantilla «Ondas verticales»: plato A | ondas | mezclador | plato B
        set (V::DeckA, 0, top, 0.33f, h); set (V::Waves, 0.33f, top, 0.14f, h); set (V::Mixer, 0.47f, top, 0.2f, h); set (V::DeckB, 0.67f, top, 0.33f, h);
    }
    else
    {
        const float wh = juce::jmin (0.16f, h * 0.3f);
        set (V::Waves, 0, top, 1, wh); set (V::DeckA, 0, top + wh, 0.4f, h - wh); set (V::Mixer, 0.4f, top + wh, 0.2f, h - wh); set (V::DeckB, 0.6f, top + wh, 0.4f, h - wh);
    }
    lay.p[(size_t) V::Waves].on = true;
}

void LayoutEditor::mouseUp (const juce::MouseEvent&) { dragPanel = -1; }

bool LayoutEditor::keyPressed (const juce::KeyPress& k)
{
    if (k == juce::KeyPress::escapeKey) { cancel.triggerClick(); return true; }
    if (k == juce::KeyPress::returnKey) { save.triggerClick(); return true; }
    return true;   // mientras se edita, los atajos del programa no actúan
}

void LayoutEditor::paint (juce::Graphics& g)
{
    // los paneles de verdad se ven detrás: aquí solo marcos, nombres y una rejilla tenue
    g.setColour (juce::Colours::black.withAlpha (0.25f));
    g.fillRect (work);
    g.setColour (juce::Colours::white.withAlpha (0.05f));
    for (int i = 1; i < 12; ++i)
    {
        g.drawVerticalLine (work.getX() + work.getWidth() * i / 12, (float) work.getY(), (float) work.getBottom());
        g.drawHorizontalLine (work.getY() + work.getHeight() * i / 12, (float) work.getX(), (float) work.getRight());
    }
    const juce::Colour cols[] = { juce::Colour (0xff29b0d4), colours::deckA, juce::Colour (0xffc0c6cf), colours::deckB,
                                  juce::Colour (0xff2fd27a), juce::Colour (0xffffc857), juce::Colour (0xffff5fa2) };
    for (int i = 0; i < ViewLayout::NumPanels; ++i)
    {
        if (! lay.p[(size_t) i].on) continue;
        const auto r = toScreen (lay.p[(size_t) i].r).reduced (3);
        const bool bad = lay.overlaps (i);
        const auto c = bad ? colours::rec : cols[i];
        g.setColour (c.withAlpha (i == hover ? 0.22f : 0.12f));
        g.fillRoundedRectangle (r, 6.0f);
        g.setColour (c.withAlpha (0.95f));
        g.drawRoundedRectangle (r, 6.0f, i == hover || i == dragPanel ? 3.0f : 2.0f);
        auto label = r.withSizeKeepingCentre (juce::jmin (r.getWidth() - 8, 300.0f), 46.0f);
        g.setColour (juce::Colours::black.withAlpha (0.7f));
        g.fillRoundedRectangle (label, 6.0f);
        g.setColour (juce::Colours::white);
        g.setFont (uiFont (15.0f, true));
        g.drawFittedText (ViewLayout::panelName (i) + (i == ViewLayout::Waves && lay.verticalWaves ? T (" (verticales)") : juce::String()),
                          label.toNearestInt().removeFromTop (26), juce::Justification::centred, 1);
        g.setFont (uiFont (11.5f));
        g.setColour (bad ? colours::rec.brighter (0.4f) : juce::Colours::white.withAlpha (0.75f));
        g.drawFittedText (bad ? T ("tapa a otro panel") : T ("arrastra: mover  ·  bordes: tamaño"),
                          label.toNearestInt().removeFromBottom (20), juce::Justification::centred, 1);
    }
    g.setColour (colours::panel.withAlpha (0.97f));
    g.fillRoundedRectangle (bar.toFloat(), 8.0f);
    g.setColour (colours::line);
    g.drawRoundedRectangle (bar.toFloat(), 8.0f, 1.0f);
    g.setColour (colours::text);
    g.setFont (uiFont (14.0f, true));
    g.drawText (T ("EDITOR DE VISTA"), bar.withWidth (150).withTrimmedLeft (12), juce::Justification::centredLeft);
}

void LayoutEditor::resized()
{
    if (work.isEmpty()) work = getLocalBounds();
    bar = juce::Rectangle<int> (8, 6, getWidth() - 16, 74);
    auto r = bar.reduced (10, 6).withTrimmedLeft (150);
    auto row1 = r.removeFromTop (30);
    auto row2 = r.withTrimmedTop (2);
    from.setBounds (row1.removeFromLeft (220)); row1.removeFromLeft (10);
    name.setBounds (row1.removeFromLeft (220)); row1.removeFromLeft (10);
    cancel.setBounds (row1.removeFromRight (100)); row1.removeFromRight (6);
    save.setBounds (row1.removeFromRight (150)); row1.removeFromRight (6);
    importB.setBounds (row1.removeFromRight (100)); row1.removeFromRight (6);
    exportB.setBounds (row1.removeFromRight (100));
    const int bw = juce::jmin (150, row2.getWidth() / (ViewLayout::NumPanels + 2));
    for (auto& b : shows) b.setBounds (row2.removeFromLeft (bw));
    vertical.setBounds (row2.removeFromLeft (bw + 20));
    magnet.setBounds (row2.removeFromLeft (bw + 20));
}
} // namespace torna
