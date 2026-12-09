// TornaDJ — guion del evento: momentos con hora y canción (entrada de los novios, vals, hora loca…).
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Ui.h"
#include "library/Library.h"

namespace torna
{
struct EventMoment
{
    int minuteOfDay = 20 * 60;     // 0-1439
    juce::String label, path, title;
    bool autoStart = true;         // con el automix apagado y nada sonando, arranca sola
    int state = 0;                 // 0 pendiente, 1 avisado, 2 hecho, 3 pasó sin lanzarse
};

class EventScript
{
public:
    std::vector<EventMoment> moments;
    juce::String name;
    void sort() { std::stable_sort (moments.begin(), moments.end(), [] (auto& a, auto& b) { return a.minuteOfDay < b.minuteOfDay; }); }
    void load();
    void save() const;
    /** El guion a/desde JSON (también los eventos guardados y las plantillas). */
    juce::var toVar() const;
    void fromVar (const juce::var& v);
    bool saveTo (const juce::File& f) const;
    bool loadFrom (const juce::File& f);
    /** Carpetas: eventos guardados con nombre y plantillas propias (dentro de la carpeta de datos de TornaDJ). */
    static juce::File eventsFolder();
    static juce::File templatesFolder();
    static juce::File fileFor (const juce::File& folder, const juce::String& name);
    static juce::Array<juce::File> listJson (const juce::File& folder);
    static juce::String timeText (int minuteOfDay);
    static int parseTime (const juce::String& s);   // «20:30», «8:30 pm», «20.30» → minutos (-1 si no vale)
};

class EventPanel : public juce::Component, public juce::ListBoxModel, public juce::DragAndDropTarget
{
public:
    EventPanel (AppContext& c, EventScript& s);
    void paint (juce::Graphics&) override;
    void resized() override;
    void refresh();
    void useTemplate (const EventScript& t);
    void askName (const juce::String& title, const juce::String& help, const juce::String& initial, std::function<void (const juce::String&)> done);

    int getNumRows() override { return (int) script.moments.size(); }
    void paintListBoxItem (int row, juce::Graphics&, int w, int h, bool selected) override;
    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override { editMoment (row); }
    void listBoxItemClicked (int row, const juce::MouseEvent&) override;
    void deleteKeyPressed (int row) override;

    bool isInterestedInDragSource (const SourceDetails& d) override { return d.description.toString().startsWith ("tracks:"); }
    void itemDropped (const SourceDetails&) override;

    std::function<void (int index)> onTriggerNow;   // «probar ahora»
private:
    void editMoment (int row, const juce::String& newPath = {});
    AppContext& ctx;
    EventScript& script;
    juce::ListBox list { "evento", this };
    juce::TextButton add { T ("+ Momento") }, more { T ("Evento ▾") };
};
} // namespace torna
