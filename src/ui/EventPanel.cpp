// TornaDJ — guion del evento
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "EventPanel.h"
#include "engine/TagReader.h"

namespace torna
{
juce::String EventScript::timeText (int m)
{
    return clockText (juce::Time (2000, 0, 1, m / 60, m % 60));
}

int EventScript::parseTime (const juce::String& raw)
{
    auto s = raw.toLowerCase().removeCharacters (" .").replace ("a.m", "am").replace ("p.m", "pm");
    const bool pm = s.contains ("pm"), am = s.contains ("am");
    s = s.removeCharacters ("apm");
    int h = 0, m = 0;
    if (s.containsChar (':')) { h = s.upToFirstOccurrenceOf (":", false, false).getIntValue(); m = s.fromFirstOccurrenceOf (":", false, false).getIntValue(); }
    else if (s.length() >= 3) { h = s.dropLastCharacters (2).getIntValue(); m = s.getLastCharacters (2).getIntValue(); }
    else h = s.getIntValue();
    if (s.isEmpty() || ! s.containsOnly ("0123456789:")) return -1;
    if (pm && h < 12) h += 12;
    if (am && h == 12) h = 0;
    if (h < 0 || h > 23 || m < 0 || m > 59) return -1;
    return h * 60 + m;
}

juce::var EventScript::toVar() const
{
    juce::Array<juce::var> arr;
    for (auto& m : moments)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("min", m.minuteOfDay); o->setProperty ("label", m.label); o->setProperty ("path", m.path);
        o->setProperty ("title", m.title); o->setProperty ("auto", m.autoStart);
        arr.add (juce::var (o));
    }
    auto* root = new juce::DynamicObject();
    root->setProperty ("name", name);
    root->setProperty ("moments", arr);
    return juce::var (root);
}

void EventScript::fromVar (const juce::var& j)
{
    name = j["name"].toString();
    moments.clear();
    const juce::var list = j["moments"];
    if (auto* a = list.getArray())
        for (auto& v : *a)
        {
            EventMoment m;
            m.minuteOfDay = (int) v["min"]; m.label = v["label"].toString(); m.path = v["path"].toString();
            m.title = v["title"].toString(); m.autoStart = (bool) v["auto"];
            moments.push_back (m);
        }
    sort();
}

void EventScript::save() const { saveTo (Library::dataDirectory().getChildFile ("evento.json")); }
void EventScript::load() { loadFrom (Library::dataDirectory().getChildFile ("evento.json")); }

bool EventScript::saveTo (const juce::File& f) const
{
    f.getParentDirectory().createDirectory();
    return f.replaceWithText (juce::JSON::toString (toVar()), false, false, "\n");
}

bool EventScript::loadFrom (const juce::File& f)
{
    if (! f.existsAsFile()) { name.clear(); moments.clear(); return false; }
    const auto j = juce::JSON::parse (f);
    if (! j.isObject()) return false;
    fromVar (j);
    return true;
}

juce::File EventScript::eventsFolder() { return Library::dataDirectory().getChildFile ("eventos"); }
juce::File EventScript::templatesFolder() { return Library::dataDirectory().getChildFile ("plantillas-de-evento"); }

juce::File EventScript::fileFor (const juce::File& folder, const juce::String& n)
{
    auto safe = n.replaceCharacters ("/\\:*?\"<>|", "---_____").trim();
    if (safe.isEmpty()) safe = juce::Time::getCurrentTime().formatted ("Evento %Y-%m-%d %H-%M");
    return folder.getChildFile (safe + ".json");
}

juce::Array<juce::File> EventScript::listJson (const juce::File& folder)
{
    auto files = folder.findChildFiles (juce::File::findFiles, false, "*.json");
    std::sort (files.begin(), files.end(), [] (const juce::File& a, const juce::File& b) { return a.getLastModificationTime() > b.getLastModificationTime(); });
    return files;
}

// ------------------------------------------------------------------------------------------------
EventPanel::EventPanel (AppContext& c, EventScript& s) : ctx (c), script (s)
{
    list.setRowHeight (44);
    list.setColour (juce::ListBox::backgroundColourId, colours::well);
    list.setOutlineThickness (0);
    addAndMakeVisible (list);
    setAccent (add, colours::cue);
    add.setTooltip (T ("Añadir un momento con hora (también puedes arrastrar una canción aquí)"));
    add.onClick = [this] { editMoment (-1); };
    more.onClick = [this]
    {
        juce::PopupMenu m;
        m.addItem (T ("Nombre del evento…"), [this]
        {
            auto* w = new juce::AlertWindow (T ("Nombre del evento"), {}, juce::MessageBoxIconType::NoIcon, this);
            w->addTextEditor ("n", script.name);
            w->addButton ("Aceptar", 1, juce::KeyPress (juce::KeyPress::returnKey));
            w->addButton ("Cancelar", 0, juce::KeyPress (juce::KeyPress::escapeKey));
            juce::Component::SafePointer<EventPanel> safe (this);
            w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w] (int r)
            { if (r == 1 && safe != nullptr) { safe->script.name = w->getTextEditorContents ("n"); safe->script.save(); safe->repaint(); } }), true);
        });
        m.addItem (T ("Peticiones del público desde el celular…"), [this] { if (ctx.openRequests) ctx.openRequests(); });
        m.addItem (T ("Volver a dejar todos los momentos pendientes"), [this] { for (auto& x : script.moments) x.state = 0; refresh(); });
        m.addSeparator();
        // ---- eventos guardados y plantillas propias ----
        m.addItem (T ("Guardar este evento como…"), ! script.moments.empty(), false, [this]
        {
            askName (T ("Guardar el evento"), T ("Nombre (por ejemplo «Boda Ana y Luis 12-dic»). Se guarda en: ") + EventScript::eventsFolder().getFullPathName(),
                     script.name, [this] (const juce::String& nm)
            {
                if (nm.isNotEmpty()) script.name = nm;
                const auto f = EventScript::fileFor (EventScript::eventsFolder(), script.name);
                if (script.saveTo (f)) { script.save(); ctx.notify (T ("Evento guardado: ") + f.getFileName()); repaint(); }
                else ctx.notify (T ("No se pudo guardar el evento en ") + f.getFullPathName());
            });
        });
        {
            juce::PopupMenu open;
            for (auto& f : EventScript::listJson (EventScript::eventsFolder()))
                open.addItem (f.getFileNameWithoutExtension() + T ("   (") + f.getLastModificationTime().formatted ("%d/%m/%Y") + ")", [this, f]
                {
                    if (! script.moments.empty()) script.saveTo (EventScript::fileFor (EventScript::eventsFolder(), script.name));   // no se pierde el actual
                    script.loadFrom (f); script.save(); refresh();
                    ctx.notify (T ("Evento abierto: ") + f.getFileNameWithoutExtension());
                });
            if (open.getNumItems() == 0) open.addItem (T ("(todavía no has guardado ningún evento)"), false, false, [] {});
            m.addSubMenu (T ("Abrir un evento guardado"), open);
        }
        m.addItem (T ("Nuevo evento (vacío)"), [this]
        {
            if (! script.moments.empty()) script.saveTo (EventScript::fileFor (EventScript::eventsFolder(), script.name));
            script.moments.clear(); script.name.clear(); script.save(); refresh();
            ctx.notify (T ("Evento nuevo. El anterior quedó guardado en «Abrir un evento guardado»."));
        });
        m.addSeparator();
        {
            juce::PopupMenu tp;
            auto builtIn = [this] (const char* title, std::vector<std::pair<int, const char*>> items)
            {
                EventScript t; t.name = T (title);
                for (auto& [mm, l] : items) { EventMoment e; e.minuteOfDay = mm; e.label = T (l); t.moments.push_back (e); }
                return t;
            };
            const EventScript boda = builtIn ("Boda", { { 19 * 60, "Entrada de los novios" }, { 19 * 60 + 30, "Brindis" }, { 20 * 60, "Vals" },
                                                         { 20 * 60 + 15, "Baile con los padres" }, { 22 * 60, "Lanzamiento del ramo" }, { 23 * 60, "Hora loca" } });
            const EventScript quince = builtIn ("Quince años", { { 20 * 60, "Entrada de la quinceañera" }, { 20 * 60 + 20, "Vals con el padre" },
                                                                  { 20 * 60 + 40, "Cambio de zapatillas" }, { 21 * 60, "Coreografía" }, { 23 * 60, "Hora loca" } });
            const EventScript cumple = builtIn ("Cumpleaños", { { 21 * 60, "Cumpleaños feliz y torta" }, { 23 * 60, "Hora loca" } });
            tp.addSectionHeader (T ("Incluidas"));
            for (auto* t : { &boda, &quince, &cumple })
                tp.addItem (t->name, [this, tt = *t] { useTemplate (tt); });
            tp.addSectionHeader (T ("Mis plantillas"));
            const auto mine = EventScript::listJson (EventScript::templatesFolder());
            for (auto& f : mine)
                tp.addItem (f.getFileNameWithoutExtension(), [this, f] { EventScript t; if (t.loadFrom (f)) useTemplate (t); });
            if (mine.isEmpty()) tp.addItem (T ("(guarda la tuya con «Guardar este guion como plantilla…»)"), false, false, [] {});
            m.addSubMenu (T ("Usar una plantilla"), tp);
        }
        m.addItem (T ("Guardar este guion como plantilla…"), ! script.moments.empty(), false, [this]
        {
            askName (T ("Guardar como plantilla"), T ("Nombre de la plantilla (por ejemplo «Boda con mariachi»). Guarda las horas, los momentos y sus canciones."),
                     script.name, [this] (const juce::String& nm)
            {
                EventScript t = script; t.name = nm.isNotEmpty() ? nm : script.name;
                for (auto& x : t.moments) x.state = 0;
                const auto f = EventScript::fileFor (EventScript::templatesFolder(), t.name);
                ctx.notify (t.saveTo (f) ? T ("Plantilla guardada: ") + f.getFileNameWithoutExtension() : T ("No se pudo guardar la plantilla"));
            });
        });
        {
            juce::PopupMenu del;
            for (auto& f : EventScript::listJson (EventScript::templatesFolder()))
                del.addItem (f.getFileNameWithoutExtension(), [this, f] { f.deleteFile(); ctx.notify (T ("Plantilla borrada: ") + f.getFileNameWithoutExtension()); });
            for (auto& f : EventScript::listJson (EventScript::eventsFolder()))
                del.addItem (T ("Evento: ") + f.getFileNameWithoutExtension(), [this, f] { f.deleteFile(); ctx.notify (T ("Evento borrado: ") + f.getFileNameWithoutExtension()); });
            if (del.getNumItems() > 0) m.addSubMenu (T ("Borrar una plantilla o un evento guardado"), del);
        }
        m.addItem (T ("Abrir la carpeta de eventos y plantillas"), [] { EventScript::eventsFolder().createDirectory(); EventScript::templatesFolder().createDirectory(); EventScript::eventsFolder().getParentDirectory().revealToUser(); });
        m.addSeparator();
        m.addItem (T ("Borrar todo el guion"), [this] { script.moments.clear(); script.name.clear(); script.save(); refresh(); });
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&more));
    };
    addAndMakeVisible (add);
    addAndMakeVisible (more);
}

void EventPanel::refresh() { list.updateContent(); list.repaint(); repaint(); }

void EventPanel::askName (const juce::String& title, const juce::String& help, const juce::String& initial, std::function<void (const juce::String&)> done)
{
    auto* w = new juce::AlertWindow (title, help, juce::MessageBoxIconType::NoIcon, this);
    w->addTextEditor ("n", initial);
    w->addButton (T ("Guardar"), 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton (T ("Cancelar"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
    juce::Component::SafePointer<EventPanel> safe (this);
    w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w, done] (int r)
    { if (r == 1 && safe != nullptr) done (w->getTextEditorContents ("n").trim()); }), true);
}

void EventPanel::useTemplate (const EventScript& t)
{
    auto apply = [this, t] (bool replace)
    {
        if (replace) { if (! script.moments.empty()) script.saveTo (EventScript::fileFor (EventScript::eventsFolder(), script.name)); script.moments.clear(); }
        for (auto m : t.moments) { m.state = 0; script.moments.push_back (m); }
        if (script.name.isEmpty()) script.name = t.name;
        script.sort(); script.save(); refresh();
        ctx.notify (T ("Plantilla «") + t.name + T ("» aplicada: cambia las horas con doble clic"));
    };
    if (script.moments.empty()) { apply (true); return; }
    auto* w = new juce::AlertWindow (T ("Usar la plantilla «") + t.name + "»", T ("Ya tienes momentos en el guion."), juce::MessageBoxIconType::QuestionIcon, this);
    w->addButton (T ("Reemplazar (el actual queda guardado)"), 1);
    w->addButton (T ("Añadir a lo que hay"), 2);
    w->addButton (T ("Cancelar"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
    juce::Component::SafePointer<EventPanel> safe (this);
    w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, apply] (int r) { if (safe != nullptr && r > 0) apply (r == 1); }), true);
}

void EventPanel::paint (juce::Graphics& g)
{
    g.fillAll (colours::panel);
    g.setColour (colours::dim);
    g.setFont (uiFont (11.5f));
    const auto now = juce::Time::getCurrentTime();
    g.drawText ((script.name.isNotEmpty() ? script.name + T ("  ·  ") : juce::String()) + T ("Ahora: ") + clockText (now),
                getLocalBounds().reduced (8).withTrimmedTop (36).removeFromTop (16), juce::Justification::centredLeft, true);
    if (script.moments.empty())
    {
        g.setFont (uiFont (13.0f));
        g.drawFittedText (T ("Arma aquí el guion de tu evento: cada momento con su hora y su canción.\n\n"
                             "Pulsa «+ Momento» o arrastra una canción aquí. «Evento ▾» trae plantillas de boda, quince años y cumpleaños.\n\n"
                             "Un minuto antes TornaDJ te avisa y prepara la canción; a la hora en punto la mezcla (con automix) "
                             "o la deja lista en el plato libre."),
                          list.getBounds().reduced (14), juce::Justification::centred, 10);
    }
}

void EventPanel::resized()
{
    auto r = getLocalBounds().reduced (8);
    auto top = r.removeFromTop (30);
    add.setBounds (top.removeFromLeft (top.getWidth() / 2 - 3));
    top.removeFromLeft (6);
    more.setBounds (top);
    r.removeFromTop (22);
    list.setBounds (r);
}

void EventPanel::paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected)
{
    if (row < 0 || row >= (int) script.moments.size()) return;
    const auto& m = script.moments[(size_t) row];
    const auto now = juce::Time::getCurrentTime();
    const int nowMin = now.getHours() * 60 + now.getMinutes();
    const int left = m.minuteOfDay - nowMin;
    g.fillAll (selected ? colours::panel2 : (row % 2 ? colours::well : colours::well.brighter (0.03f)));
    juce::Colour accent = m.state == 2 ? colours::dim : (left >= 0 && left <= 10 ? colours::cue : colours::loop);
    g.setColour (accent);
    g.fillRect (0, 0, 3, h);
    g.setFont (uiFont (16.0f, true));
    g.drawText (EventScript::timeText (m.minuteOfDay), 8, 0, 92, h, juce::Justification::centredLeft);
    g.setColour (m.state == 2 ? colours::dim : colours::text);
    g.setFont (uiFont (13.5f, true));
    g.drawText (m.label.isNotEmpty() ? m.label : T ("(sin nombre)"), 100, 3, w - 104, h / 2, juce::Justification::bottomLeft, true);
    g.setFont (uiFont (11.5f));
    g.setColour (m.path.isEmpty() ? colours::rec : colours::dim);
    juce::String sub = m.path.isEmpty() ? T ("Sin canción: arrastra una aquí") : (m.title.isNotEmpty() ? m.title : juce::File (m.path).getFileNameWithoutExtension());
    if (m.state == 2) sub = T ("✓ sonó  ·  ") + sub;
    else if (m.state == 3) sub = T ("pasó sin lanzarse  ·  ") + sub;
    else if (left >= 0 && left <= 60) sub = T ("en ") + juce::String (left) + T (" min  ·  ") + sub;
    g.drawText (sub, 100, h / 2 + 1, w - 104, h / 2 - 3, juce::Justification::topLeft, true);
}

void EventPanel::listBoxItemClicked (int row, const juce::MouseEvent& e)
{
    if (! e.mods.isPopupMenu() || row < 0 || row >= (int) script.moments.size()) return;
    juce::PopupMenu m;
    m.addItem (T ("Editar…"), [this, row] { editMoment (row); });
    m.addItem (T ("Que suene ya"), script.moments[(size_t) row].path.isNotEmpty(), false, [this, row] { if (onTriggerNow) onTriggerNow (row); });
    m.addItem (T ("Volver a dejarlo pendiente"), [this, row] { script.moments[(size_t) row].state = 0; refresh(); });
    m.addItem (T ("Quitar"), [this, row] { script.moments.erase (script.moments.begin() + row); script.save(); refresh(); });
    m.showMenuAsync ({});
}

void EventPanel::deleteKeyPressed (int row)
{
    if (row < 0 || row >= (int) script.moments.size()) return;
    script.moments.erase (script.moments.begin() + row);
    script.save();
    refresh();
}

void EventPanel::itemDropped (const SourceDetails& d)
{
    const auto paths = juce::StringArray::fromLines (d.description.toString().fromFirstOccurrenceOf ("tracks:", false, false));
    if (paths.isEmpty()) return;
    const auto lp = list.getLocalPoint (this, d.localPosition);
    const int row = list.getRowContainingPosition (lp.x, lp.y);
    if (row >= 0 && row < (int) script.moments.size())
    {
        auto& m = script.moments[(size_t) row];
        m.path = paths[0];
        m.title = readTags (juce::File (paths[0])).title;
        if (m.title.isEmpty()) m.title = juce::File (paths[0]).getFileNameWithoutExtension();
        m.state = 0;
        script.save();
        refresh();
        ctx.notify (T ("«") + m.title + T ("» sonará a las ") + EventScript::timeText (m.minuteOfDay));
        return;
    }
    editMoment (-1, paths[0]);
}

void EventPanel::editMoment (int row, const juce::String& newPath)
{
    EventMoment m;
    if (row >= 0 && row < (int) script.moments.size()) m = script.moments[(size_t) row];
    else
    {
        const auto now = juce::Time::getCurrentTime();
        m.minuteOfDay = ((now.getHours() + 1) % 24) * 60;
    }
    if (newPath.isNotEmpty()) { m.path = newPath; m.title = juce::File (newPath).getFileNameWithoutExtension(); }
    auto* w = new juce::AlertWindow (row >= 0 ? T ("Editar momento") : T ("Nuevo momento"),
                                     T ("Hora en formato 20:30 (o 8:30 pm). La canción se elige arrastrándola desde la biblioteca al momento."),
                                     juce::MessageBoxIconType::NoIcon, this);
    w->addTextEditor ("time", EventScript::timeText (m.minuteOfDay), T ("Hora:"));
    w->addTextEditor ("label", m.label, T ("Momento (ej. Vals):"));
    w->addComboBox ("auto", { T ("Si no suena nada, que arranque sola"), T ("Solo dejarla preparada y avisarme") }, T ("Con el automix apagado:"));
    w->getComboBoxComponent ("auto")->setSelectedItemIndex (m.autoStart ? 0 : 1);
    w->addButton ("Guardar", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Cancelar", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    juce::Component::SafePointer<EventPanel> safe (this);
    w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w, m, row] (int r) mutable
    {
        if (r != 1 || safe == nullptr) return;
        const int t = EventScript::parseTime (w->getTextEditorContents ("time"));
        if (t < 0) { safe->ctx.notify (T ("Hora no válida: escribe por ejemplo 20:30")); return; }
        m.minuteOfDay = t;
        m.label = w->getTextEditorContents ("label").trim();
        m.autoStart = w->getComboBoxComponent ("auto")->getSelectedItemIndex() == 0;
        m.state = 0;
        auto& s = safe->script;
        if (row >= 0 && row < (int) s.moments.size()) s.moments[(size_t) row] = m;
        else s.moments.push_back (m);
        s.sort();
        s.save();
        safe->refresh();
    }), true);
}
} // namespace torna
