// TornaDJ — base común de todas las vistas: búsqueda de acciones (Ctrl+K), actividad (tareas y avisos)
// y el modo escenario (pantalla sencilla con botones grandes).
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Ui.h"
#include "party/Remote.h"

namespace torna
{
/** Una acción que se puede buscar y ejecutar desde Ctrl+K. */
struct PaletteItem
{
    juce::String title, group, keys;
    std::function<void()> run;
};

/** Ventana de búsqueda (Ctrl+K): canciones y acciones en un solo sitio. */
class CommandPalette : public juce::Component, public juce::ListBoxModel, private juce::TextEditor::Listener
{
public:
    explicit CommandPalette (std::function<std::vector<PaletteItem> (const juce::String&)> provider);
    void open (const juce::String& text = {});
    void close();
    static juce::String fold (const juce::String& s);   // sin tildes, en minúsculas
    static bool matches (const juce::String& haystack, const juce::StringArray& words);

    int getNumRows() override { return (int) results.size(); }
    void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected) override;
    void listBoxItemClicked (int row, const juce::MouseEvent&) override { run (row); }
    void paint (juce::Graphics& g) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent& e) override { if (! box.contains (e.getPosition())) close(); }
    bool keyPressed (const juce::KeyPress& k) override;
private:
    void textEditorTextChanged (juce::TextEditor&) override { refresh(); }
    void textEditorReturnKeyPressed (juce::TextEditor&) override { run (list.getSelectedRow()); }
    void textEditorEscapeKeyPressed (juce::TextEditor&) override { close(); }
    void refresh();
    void run (int row);
    std::function<std::vector<PaletteItem> (const juce::String&)> provider;
    std::vector<PaletteItem> results;
    SearchBox input;
    juce::ListBox list { "acciones", this };
    juce::Rectangle<int> box;
};

/** Actividad: tareas en segundo plano (con progreso y cancelar) y el historial de avisos. */
class ActivityPanel : public juce::Component, private juce::Timer
{
public:
    explicit ActivityPanel (AppContext& c);
    void paint (juce::Graphics& g) override;
    void mouseUp (const juce::MouseEvent& e) override;
    void timerCallback() override { repaint(); }
private:
    AppContext& ctx;
    std::vector<std::pair<juce::Rectangle<int>, int>> cancelAreas;
    juce::Rectangle<int> clearArea;
};

/** Modo escenario: lo justo, en grande, para quien no es DJ (dueño del bar, quien atiende la fiesta). */
class StageView : public juce::Component, private juce::Timer
{
public:
    struct Hooks
    {
        std::function<RemoteControl::State()> state;
        std::function<void (const juce::String& cmd, const juce::String& arg)> command;
        std::function<int()> pendingRequests;
        std::function<void()> openRequests, exit;
    };
    StageView (AppContext& c, Hooks h);
    void paint (juce::Graphics& g) override;
    void resized() override;
    void timerCallback() override;
private:
    AppContext& ctx;
    Hooks hooks;
    RemoteControl::State st;
    juce::TextButton play, next, automix, mic, more, less, requests, exitBtn;
    juce::Slider volume;
    juce::Rectangle<int> nowArea, nextArea, barArea;
};
} // namespace torna
