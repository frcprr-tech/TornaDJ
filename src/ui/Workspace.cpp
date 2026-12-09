// TornaDJ — búsqueda de acciones, actividad y modo escenario
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Workspace.h"

namespace torna
{
// ================================================================================================ Ctrl+K
CommandPalette::CommandPalette (std::function<std::vector<PaletteItem> (const juce::String&)> p) : provider (std::move (p))
{
    input.setTextToShowWhenEmpty (T ("Busca una canción o una acción: «luces», «grabar», «karaoke», «Vivir mi vida»…"), colours::dim);
    input.setFont (uiFont (17.0f));
    input.addListener (this);
    list.setRowHeight (40);
    list.setColour (juce::ListBox::backgroundColourId, colours::panel);
    list.setColour (juce::ListBox::outlineColourId, juce::Colours::transparentBlack);
    addAndMakeVisible (input); addAndMakeVisible (list);
    setWantsKeyboardFocus (true);
    setVisible (false);
}

juce::String CommandPalette::fold (const juce::String& s)
{
    auto r = s.toLowerCase();
    const char* from[] = { "á", "é", "í", "ó", "ú", "ü", "ñ", "à", "è", "ç" };
    const char* to[]   = { "a", "e", "i", "o", "u", "u", "n", "a", "e", "c" };
    for (int i = 0; i < 10; ++i) r = r.replace (juce::String::fromUTF8 (from[i]), to[i]);
    return r;
}

bool CommandPalette::matches (const juce::String& hay, const juce::StringArray& words)
{
    const auto h = fold (hay);
    for (auto& w : words) if (! h.contains (w)) return false;
    return true;
}

void CommandPalette::open (const juce::String& text)
{
    input.setText (text, false);
    refresh();
    setVisible (true);
    toFront (true);
    input.grabKeyboardFocus();
}

void CommandPalette::close() { setVisible (false); }

void CommandPalette::refresh()
{
    results = provider (input.getText().trim());
    list.updateContent();
    list.selectRow (results.empty() ? -1 : 0);
    list.repaint();
}

void CommandPalette::run (int row)
{
    if (row < 0 || row >= (int) results.size()) return;
    auto fn = results[(size_t) row].run;
    close();
    if (fn) juce::MessageManager::callAsync (fn);
}

bool CommandPalette::keyPressed (const juce::KeyPress& k)
{
    if (k == juce::KeyPress::escapeKey) { close(); return true; }
    if (k == juce::KeyPress::downKey) { list.selectRow (juce::jmin ((int) results.size() - 1, list.getSelectedRow() + 1)); list.scrollToEnsureRowIsOnscreen (list.getSelectedRow()); return true; }
    if (k == juce::KeyPress::upKey) { list.selectRow (juce::jmax (0, list.getSelectedRow() - 1)); list.scrollToEnsureRowIsOnscreen (list.getSelectedRow()); return true; }
    return false;
}

void CommandPalette::paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected)
{
    if (row < 0 || row >= (int) results.size()) return;
    const auto& c = results[(size_t) row];
    if (selected) { g.setColour (colours::panel2); g.fillRoundedRectangle (4.0f, 2.0f, w - 8.0f, h - 4.0f, 6.0f); }
    g.setColour (colours::dim); g.setFont (uiFont (11.0f, true));
    g.drawText (upperEs (c.group), 14, 0, 110, h, juce::Justification::centredLeft, true);
    g.setColour (colours::text); g.setFont (uiFont (14.5f));
    g.drawText (c.title, 128, 0, w - 128 - 120, h, juce::Justification::centredLeft, true);
    if (c.keys.isNotEmpty()) { g.setColour (colours::dim); g.setFont (uiFont (11.5f)); g.drawText (c.keys, w - 120, 0, 106, h, juce::Justification::centredRight); }
}

void CommandPalette::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colours::black.withAlpha (0.55f));
    g.setColour (colours::panel);
    g.fillRoundedRectangle (box.toFloat(), 12.0f);
    g.setColour (colours::line);
    g.drawRoundedRectangle (box.toFloat().reduced (0.5f), 12.0f, 1.0f);
    g.setColour (colours::dim); g.setFont (uiFont (11.0f));
    g.drawText (T ("↑ ↓ elegir · Intro ejecutar · Esc cerrar"), box.withTrimmedBottom (6).removeFromBottom (18).reduced (14, 0), juce::Justification::centredRight);
}

void CommandPalette::resized()
{
    box = getLocalBounds().withSizeKeepingCentre (juce::jmin (720, getWidth() - 40), juce::jmin (480, getHeight() - 80)).withY (70);
    auto r = box.reduced (12);
    input.setBounds (r.removeFromTop (40));
    r.removeFromTop (8);
    r.removeFromBottom (20);
    list.setBounds (r);
}

// ================================================================================================ actividad
ActivityPanel::ActivityPanel (AppContext& c) : ctx (c)
{
    ctx.notices.unread = 0;
    startTimerHz (4);
    setSize (460, 520);
}

void ActivityPanel::paint (juce::Graphics& g)
{
    g.fillAll (colours::panel);
    cancelAreas.clear();
    auto r = getLocalBounds().reduced (12);
    g.setColour (colours::text); g.setFont (uiFont (14.0f, true));
    auto head = r.removeFromTop (22);
    g.drawText (T ("Tareas"), head, juce::Justification::centredLeft);
    clearArea = head.removeFromRight (150);
    g.setColour (colours::dim); g.setFont (uiFont (11.5f));
    g.drawText (T ("Quitar las terminadas"), clearArea, juce::Justification::centredRight);
    r.removeFromTop (6);
    auto tasks = ctx.tasks.snapshot();
    std::reverse (tasks.begin(), tasks.end());
    if (tasks.empty()) { g.drawText (T ("Nada trabajando en segundo plano."), r.removeFromTop (22), juce::Justification::centredLeft); }
    int shown = 0;
    for (auto& t : tasks)
    {
        if (++shown > 7) break;
        auto row = r.removeFromTop (44);
        g.setColour (t.failed ? colours::rec : (t.done ? colours::dim : colours::text));
        g.setFont (uiFont (12.5f, ! t.done));
        auto top = row.removeFromTop (18);
        if (! t.done && t.cancel) { auto c = top.removeFromRight (70); cancelAreas.push_back ({ c, t.id }); g.setColour (colours::cue); g.drawText (T ("Cancelar"), c, juce::Justification::centredRight); g.setColour (colours::text); }
        g.drawText (t.title, top, juce::Justification::centredLeft, true);
        auto bar = row.removeFromTop (6).toFloat().withTrimmedRight (2);
        g.setColour (colours::well); g.fillRoundedRectangle (bar, 3.0f);
        g.setColour (t.failed ? colours::rec : colours::loop);
        if (t.progress >= 0) g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * juce::jlimit (0.0f, 1.0f, t.progress)), 3.0f);
        else { const float x = (float) std::fmod (juce::Time::getMillisecondCounter() / 1500.0, 1.0); g.fillRoundedRectangle (bar.withX (bar.getX() + x * bar.getWidth() * 0.75f).withWidth (bar.getWidth() * 0.25f), 3.0f); }
        g.setColour (colours::dim); g.setFont (uiFont (11.0f));
        g.drawText (t.detail, row, juce::Justification::centredLeft, true);
        r.removeFromTop (4);
    }
    r.removeFromTop (8);
    g.setColour (colours::line); g.fillRect (r.removeFromTop (1));
    r.removeFromTop (8);
    g.setColour (colours::text); g.setFont (uiFont (14.0f, true));
    g.drawText (T ("Avisos"), r.removeFromTop (22), juce::Justification::centredLeft);
    auto notes = ctx.notices.all();
    std::reverse (notes.begin(), notes.end());
    g.setFont (uiFont (12.0f));
    for (auto& n : notes)
    {
        if (r.getHeight() < 34) break;
        auto row = r.removeFromTop (34);
        g.setColour (colours::dim);
        g.drawText (n.when.formatted ("%H:%M"), row.removeFromLeft (44), juce::Justification::topLeft);
        g.setColour (colours::text);
        g.drawFittedText (n.text, row, juce::Justification::topLeft, 2, 0.9f);
    }
}

void ActivityPanel::mouseUp (const juce::MouseEvent& e)
{
    for (auto& [a, id] : cancelAreas) if (a.contains (e.getPosition())) { ctx.tasks.cancel (id); repaint(); return; }
    if (clearArea.contains (e.getPosition())) { ctx.tasks.clearDone(); repaint(); }
}

// ================================================================================================ escenario
StageView::StageView (AppContext& c, Hooks h) : ctx (c), hooks (std::move (h))
{
    auto big = [this] (juce::TextButton& b, const juce::String& t, juce::Colour acc)
    {
        b.setButtonText (t); b.getProperties().set ("bold", true); b.getProperties().set ("fontSize", 19);
        setAccent (b, acc);
        addAndMakeVisible (b);
    };
    big (play, T ("▶  PLAY / PAUSA"), colours::loop);
    big (next, T ("SIGUIENTE ⏭"), colours::deckB);
    big (automix, "AUTOMIX", colours::deckA);
    big (mic, T ("MICRÓFONO"), colours::cue);
    big (more, T ("MÁS ENERGÍA ▲"), colours::deckB);
    big (less, T ("MÁS SUAVE ▼"), colours::deckA);
    big (requests, T ("PETICIONES"), colours::text);
    exitBtn.setButtonText (T ("Salir del modo escenario"));
    addAndMakeVisible (exitBtn);
    play.onClick = [this] { hooks.command ("play", {}); };
    next.onClick = [this] { hooks.command ("siguiente", {}); };
    automix.onClick = [this] { hooks.command ("automix", st.automix ? "0" : "1"); };
    mic.onClick = [this] { hooks.command ("mic", st.mic ? "0" : "1"); };
    more.onClick = [this] { hooks.command ("energia", "1"); };
    less.onClick = [this] { hooks.command ("energia", "-1"); };
    requests.onClick = [this] { if (hooks.openRequests) hooks.openRequests(); };
    exitBtn.onClick = [this] { if (hooks.exit) hooks.exit(); };
    volume.setSliderStyle (juce::Slider::LinearHorizontal);
    volume.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    volume.setRange (0.0, 1.5, 0.01);
    volume.onValueChange = [this] { hooks.command ("volumen", juce::String ((int) std::lround (volume.getValue() * 100))); };
    addAndMakeVisible (volume);
    startTimerHz (4);
}

void StageView::timerCallback()
{
    if (! isShowing()) return;
    st = hooks.state();
    if (! volume.isMouseButtonDown()) volume.setValue (st.master, juce::dontSendNotification);
    automix.setButtonText (st.automix ? T ("AUTOMIX ● ENCENDIDO") : T ("AUTOMIX APAGADO"));
    mic.setButtonText (st.mic ? T ("MICRÓFONO ● ABIERTO") : T ("MICRÓFONO"));
    play.setButtonText (st.playing ? T ("❚❚  PAUSA") : T ("▶  PLAY"));
    const int n = hooks.pendingRequests ? hooks.pendingRequests() : 0;
    requests.setButtonText (n > 0 ? T ("PETICIONES (") + juce::String (n) + ")" : T ("PETICIONES"));
    repaint (nowArea.getUnion (nextArea).getUnion (barArea));
}

void StageView::paint (juce::Graphics& g)
{
    g.fillAll (colours::bg);
    g.setColour (colours::dim); g.setFont (uiFont (15.0f, true));
    g.drawText (T ("AHORA SUENA"), nowArea.withHeight (24), juce::Justification::centredLeft);
    g.setColour (colours::text); g.setFont (uiFont (44.0f, true));
    g.drawFittedText (st.now.isNotEmpty() ? st.now : T ("Nada sonando"), nowArea.withTrimmedTop (28).withHeight (60), juce::Justification::centredLeft, 1, 0.7f);
    g.setColour (colours::dim); g.setFont (uiFont (24.0f));
    g.drawText (st.artist, nowArea.withTrimmedTop (92).withHeight (34), juce::Justification::centredLeft, true);
    // tiempo restante
    g.setColour (colours::well); g.fillRoundedRectangle (barArea.toFloat(), 6.0f);
    const int rem = (int) st.remaining;
    g.setColour (rem > 0 && rem < 30 ? colours::cue : colours::text); g.setFont (uiFont (18.0f, true));
    g.drawText (rem > 0 ? T ("Quedan ") + juce::String (rem / 60) + ":" + juce::String (rem % 60).paddedLeft ('0', 2) : juce::String(), barArea, juce::Justification::centred);
    g.setColour (colours::dim); g.setFont (uiFont (15.0f, true));
    g.drawText (T ("DESPUÉS"), nextArea.withHeight (22), juce::Justification::centredLeft);
    g.setColour (colours::text); g.setFont (uiFont (24.0f));
    g.drawText (st.next.isNotEmpty() ? st.next : (st.automix ? T ("—") : T ("(enciende el automix para que siga solo)")), nextArea.withTrimmedTop (24).withHeight (34), juce::Justification::centredLeft, true);
    g.setColour (colours::dim); g.setFont (uiFont (14.0f, true));
    g.drawText (T ("VOLUMEN"), volume.getBounds().withY (volume.getY() - 22).withHeight (20), juce::Justification::centredLeft);
}

void StageView::resized()
{
    auto r = getLocalBounds().reduced (30, 24);
    exitBtn.setBounds (r.removeFromBottom (34).removeFromRight (240));
    r.removeFromBottom (12);
    nowArea = r.removeFromTop (130);
    barArea = r.removeFromTop (34).withWidth (juce::jmin (r.getWidth(), 520));
    r.removeFromTop (18);
    nextArea = r.removeFromTop (62);
    r.removeFromTop (16);
    auto vol = r.removeFromBottom (40);
    r.removeFromBottom (36);
    volume.setBounds (vol);
    const int gap = 14;
    auto row1 = r.removeFromTop ((r.getHeight() - gap) / 2);
    r.removeFromTop (gap);
    auto row2 = r;
    auto split = [gap] (juce::Rectangle<int> row, std::initializer_list<juce::Component*> cs)
    {
        const int n = (int) cs.size(), w = (row.getWidth() - gap * (n - 1)) / n;
        for (auto* c : cs) { c->setBounds (row.removeFromLeft (w)); row.removeFromLeft (gap); }
    };
    split (row1, { &play, &next, &automix, &mic });
    split (row2, { &less, &more, &requests });
}
} // namespace torna
