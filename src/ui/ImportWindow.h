// TornaDJ — importar la biblioteca de Rekordbox, VirtualDJ o Mixxx.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Ui.h"

namespace torna
{
class ImportWindow : public juce::DocumentWindow
{
public:
    ImportWindow (AppContext& c, std::function<void()> onImported);
    void closeButtonPressed() override { setVisible (false); }
private:
    class Content;
    std::function<void()> done;
};
}
