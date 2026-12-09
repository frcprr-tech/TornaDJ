// TornaDJ — IA libre sin Internet: letras (Whisper), voces naturales (Piper), asistente (Ollama).
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Ui.h"

namespace torna
{
class AiWindow : public juce::DocumentWindow
{
public:
    struct Hooks { std::function<void (const juce::File& wav)> preview; };
    AiWindow (AppContext& c, Hooks h);
    void closeButtonPressed() override { setVisible (false); }
private:
    class Content;
    Hooks hooks;
};
}
