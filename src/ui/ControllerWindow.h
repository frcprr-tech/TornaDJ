// TornaDJ — presets de controladoras: aplicar las asignaciones libres de Mixxx, exportar e importar.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Ui.h"
#include "midi/ControllerPresets.h"

namespace torna
{
class ControllerWindow : public juce::DocumentWindow
{
public:
    ControllerWindow (AppContext& c, std::function<void()> onChanged);
    void closeButtonPressed() override { setVisible (false); }
private:
    class Content;
    std::function<void()> changed;
};
}
