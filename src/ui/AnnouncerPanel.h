// TornaDJ — micrófono del animador, jingles programados y saludos por voz.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Ui.h"

namespace torna
{
class AnnouncerPanel : public juce::Component, public juce::ListBoxModel, private juce::Timer
{
public:
    explicit AnnouncerPanel (AppContext& c);
    ~AnnouncerPanel() override;
    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;
    void resized() override;

    int getNumRows() override { return (int) jingles.size(); }
    void paintListBoxItem (int row, juce::Graphics&, int w, int h, bool selected) override;
    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override { play (row); }
    void listBoxItemClicked (int row, const juce::MouseEvent&) override;
    void deleteKeyPressed (int row) override;
    std::function<bool()> enableMicInput;   // abre la entrada de la tarjeta si hace falta
    /** Control por voz: abrir/cerrar el micrófono y lanzar un jingle por su nombre. */
    void setMic (bool on) { mic.setToggleState (on, juce::sendNotification); }
    bool playJingleNamed (const juce::String& query);
    void playJingleIndex (int i) { if (i >= 0 && i < (int) jingles.size()) play (i); }
    juce::StringArray jingleNames() const { juce::StringArray n; for (auto& j : jingles) n.add (j.name); return n; }

    /** Texto a voz con espeak-ng: crea un WAV (devuelve vacío si no hay voz instalada). */
    static juce::File speak (const juce::String& text, juce::String& error);
    /** Voz natural (Piper) elegida; vacío = la robótica (espeak-ng). La pone la ventana principal. */
    static std::function<juce::String()>& naturalVoice() { static std::function<juce::String()> f; return f; }
    void playFile (const juce::File& f, bool isVoice = false);   // isVoice: saludo sintético (se normaliza)
    /** Añade un jingle a la lista (lo usa el estudio de jingles). */
    void addJingle (const juce::File& f, const juce::String& name);
    std::function<void()> openStudio;   // abre el estudio de jingles
    static float duckGainFor (double controlValue);
private:
    struct Jingle { juce::String path, name; int everyMinutes = 0; juce::int64 lastPlayed = 0; };
    std::vector<Jingle> jingles;
    void play (int row);
    void greeting();
    void save() const;
    void load();
    void timerCallback() override;
    AppContext& ctx;
    juce::ToggleButton mic { T ("Micrófono") };
    juce::Slider micGain, duck;
    juce::ListBox list { "jingles", this };
    juce::TextButton add { T ("+ Jingle") }, voice { T ("Saludo por voz…") }, studio { T ("Estudio…") }, stop { T ("■") };
    juce::Rectangle<int> meterArea, labelArea;
    float shownPeak = 0;
    std::unique_ptr<juce::FileChooser> chooser;
};
}
