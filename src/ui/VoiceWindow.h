// TornaDJ — control por voz: instalar, activar, palabra de activación y qué se puede decir.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Ui.h"
#include "voice/VoiceEngine.h"

namespace torna
{
struct VoiceState
{
    juce::String status, heard, partial, lastAction;
    bool error = false;
};

class VoiceWindow : public juce::DocumentWindow
{
public:
    struct Hooks
    {
        std::function<void (bool on)> setEnabled;
        std::function<bool()> isRunning;
        std::function<float()> level;
    };
    VoiceWindow (AppContext& c, VoiceState& st, Hooks h);
    void closeButtonPressed() override { setVisible (false); }
private:
    class Content;
    Hooks hooks;
};
}
