#pragma once

#include "Ui.h"

namespace torna
{
/** Vista general de toda la canción (clic para saltar). */
class Overview : public juce::Component
{
public:
    Overview (AppContext& c, int d) : ctx (c), deck (d) { setOpaque (true); }
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent& e) override { seek (e); }
    void mouseDrag (const juce::MouseEvent& e) override { seek (e); }
    void resized() override { cachedSerial = -1; }
private:
    void seek (const juce::MouseEvent&);
    void rebuild (const TrackData&);
    AppContext& ctx;
    int deck;
    juce::Image cache;
    int cachedSerial = -1, cachedGen = -1;
};

/** Plato giratorio: arrastrar en círculo hace scratch; la rueda del ratón empuja el tempo. */
class Platter : public juce::Component
{
public:
    Platter (AppContext& c, int d) : ctx (c), deck (d) {}
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
private:
    float angleAt (juce::Point<float> p) const;
    AppContext& ctx;
    int deck;
    float lastAngle = 0;
    bool touching = false;
};

class DeckView : public juce::Component,
                 public juce::DragAndDropTarget,
                 public juce::FileDragAndDropTarget
{
public:
    DeckView (AppContext& c, int deckIndex);
    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;
    void resized() override;
    void resizedCompact();
    bool isCompact() const { return compact; }
    void refresh();
    void setLoadingText (const juce::String& s) { loadingText = s; repaint(); }
    void showStemsTab (bool b) { showStems = b; resized(); repaint(); }

    bool isInterestedInDragSource (const SourceDetails&) override;
    void itemDragEnter (const SourceDetails&) override { dragOver = true; repaint(); }
    void itemDragExit (const SourceDetails&) override { dragOver = false; repaint(); }
    void itemDropped (const SourceDetails&) override;
    bool isInterestedInFileDrag (const juce::StringArray&) override { return true; }
    void fileDragEnter (const juce::StringArray&, int, int) override { dragOver = true; repaint(); }
    void fileDragExit (const juce::StringArray&) override { dragOver = false; repaint(); }
    void filesDropped (const juce::StringArray&, int, int) override;

private:
    void send (CmdType t, double v = 0.0) { ctx.engine.send (t, deck, v); }
    void mouseDown (const juce::MouseEvent&) override;
    void showKeyMenu();
    void showBpmMenu();
    void keyMatch();
    void setStemPreset (int preset);
    void bindFxSlot();
    void updatePadLabels();
    int shownPadMode = -1;
    juce::TextButton& makeButton (juce::TextButton& b, const juce::String& text, const juce::String& tip, bool bold = false);

    AppContext& ctx;
    const int deck;
    const juce::Colour accent;
    DeckParams& p;
    DeckState& st;

    Overview overview;
    Platter platter;
    juce::ComboBox fxType;
    juce::TextButton fxOn, halfBpm, dblBpm, pitchRange, keylock, loopIn, loopOut, loopHalf, loopLen, loopDbl, play, sync;
    PressButton cue, bendDown, bendUp;
    std::array<PressButton, kNumHotcues> hot;
    Knob fxMix { "MEZCLA", colours::text, false }, fxParam { T ("PARÁMETRO"), colours::text, false };
    BoundSlider pitch;
    juce::TextButton tabCues { "CUES" }, tabStems { "STEMS" };
    std::array<juce::TextButton, 6> stemPads;
    bool showStems = false, compact = false;
    int fxSlot = 0;
    std::array<juce::TextButton, 2> fxTabs;
    juce::Rectangle<int> keyArea, bpmArea, keyMinus, keyPlus;

    juce::Rectangle<int> headerArea, letterArea, infoArea, fxLabelArea, hotLabelArea, loopLabelArea, pitchLabelArea;
    juce::String loadingText;
    bool dragOver = false;
    int lastSerial = -1;
};
} // namespace torna
