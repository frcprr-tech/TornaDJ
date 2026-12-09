#pragma once

#include "Ui.h"

namespace torna
{
class MixerView : public juce::Component
{
public:
    explicit MixerView (AppContext& c);
    void paint (juce::Graphics&) override;
    void resized() override;
    void refresh();

private:
    struct Channel
    {
        Channel (int deck);
        int deck;
        Knob gain, high, mid, low, filter;
        juce::TextButton pfl;
        BoundSlider fader;
        LevelMeter meterL, meterR;
        juce::Rectangle<int> labelArea;
    };
    AppContext& ctx;
    std::array<std::unique_ptr<Channel>, kNumDecks> ch;
    Knob cueMix { T ("CUE/MASTER"), colours::text, true }, headVol { "VOLUMEN", colours::text, false };
    BoundSlider crossfader;
    juce::Rectangle<int> headLabel, xfLabelA, xfLabelB;
};
} // namespace torna
