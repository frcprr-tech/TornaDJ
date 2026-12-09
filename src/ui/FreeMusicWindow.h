// TornaDJ — buscar y descargar música libre (Jamendo, Internet Archive, ccMixter)
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Ui.h"

namespace torna
{
class FreeMusicWindow : public juce::DocumentWindow
{
public:
    explicit FreeMusicWindow (AppContext& c);
    void closeButtonPressed() override { setVisible (false); }
private:
    class Content;
};
}
