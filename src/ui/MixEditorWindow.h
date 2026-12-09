// TornaDJ — grabación editable: ver la sesión, arreglar mezclas, quitar tramos y exportar.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Ui.h"

namespace torna
{
class MixEditorWindow : public juce::DocumentWindow
{
public:
    explicit MixEditorWindow (AppContext& c);
    void closeButtonPressed() override { setVisible (false); }
    void openRecording (const juce::File& wav);
private:
    class Content;
    Content* content = nullptr;
};
}
