// TornaDJ — identificar una canción (MusicBrainz por el nombre, AcoustID por el sonido) y traer su portada.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Ui.h"
#include "net/Identify.h"

namespace torna
{
class IdentifyPanel : public juce::Component, public juce::ListBoxModel
{
public:
    using Done = std::function<void (const identify::Candidate&, const juce::Image& cover)>;
    IdentifyPanel (AppContext& c, const juce::File& song, const juce::String& artist, const juce::String& title, double duration, Done done);
    /** Abre el panel como diálogo (encima del editor de etiquetas). */
    static void show (AppContext& c, const juce::File& song, const juce::String& artist, const juce::String& title, double duration, Done done);

    int getNumRows() override { return (int) results.size(); }
    void paintListBoxItem (int row, juce::Graphics&, int w, int h, bool selected) override;
    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override { use (row); }
    void paint (juce::Graphics&) override;
    void resized() override;
private:
    void searchByName();
    void searchBySound();
    void use (int row);
    void setResults (std::vector<identify::Candidate> r, const juce::String& err);
    AppContext& ctx;
    juce::File song;
    double duration;
    Done done;
    juce::TextEditor artist, title, key;
    juce::TextButton byName, bySound, getKey, installFp, useBtn;
    juce::ToggleButton withCover;
    juce::ListBox list { "resultados", this };
    std::vector<identify::Candidate> results;
    juce::String status;
    juce::Rectangle<int> statusArea, keyLabel;
    bool busy = false;
};
}
