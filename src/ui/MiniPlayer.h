// TornaDJ — mini reproductor: una barra flotante para escuchar música mientras haces otras cosas.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Ui.h"

namespace torna
{
class MiniPlayer : public juce::DocumentWindow, private juce::Timer
{
public:
    struct Hooks
    {
        std::function<void()> playPause, next, previous, restore;
        std::function<bool()> isPlaying;
        std::function<int()> audibleDeck;
        std::function<juce::String()> status;
    };
    MiniPlayer (AppContext& c, Hooks h);
    ~MiniPlayer() override;
    void closeButtonPressed() override { setVisible (false); }
    void showNear();   // aparece donde se dejó la última vez
private:
    class Content;
    void timerCallback() override;
    AppContext& ctx;
    Hooks hooks;
    Content* content = nullptr;
};
} // namespace torna
