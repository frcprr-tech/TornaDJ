// TornaDJ — asistente DJ: armar un set entero a partir de una frase.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Ui.h"
#include "ai/SetPlanner.h"

namespace torna
{
class AssistantWindow : public juce::DocumentWindow
{
public:
    struct Hooks
    {
        std::function<void (const juce::StringArray& paths, bool replace)> toAutomix;
        std::function<void()> listsChanged;
    };
    AssistantWindow (AppContext& c, Hooks h);
    void closeButtonPressed() override { setVisible (false); }
private:
    class Content;
    Hooks hooks;
};
}
