// TornaDJ — vinilo de control (DVS): tocadiscos con discos de timecode moviendo los platos.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Ui.h"

namespace torna
{
class VinylWindow : public juce::DocumentWindow
{
public:
    explicit VinylWindow (AppContext& c);
    void closeButtonPressed() override { setVisible (false); }
    /** Aplica los ajustes guardados (tipo de disco, revoluciones, entradas). */
    static void applySaved (AppContext& c);
private:
    class Content;
};
}
