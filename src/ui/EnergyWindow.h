// TornaDJ — mapa de energía de la sesión y sugerencias para subirla, mantenerla o bajarla.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Ui.h"
#include "library/Library.h"

namespace torna
{
class EnergyWindow : public juce::DocumentWindow
{
public:
    struct Hooks
    {
        std::function<juce::File()> currentTrack;                   // lo que suena
        std::function<std::vector<LibEntry>()> upcoming;            // la cola por sonar
        std::function<void (const juce::String& path)> addNext;     // poner como siguiente
    };
    EnergyWindow (AppContext& c, Hooks h);
    void closeButtonPressed() override { setVisible (false); }
    /** Mejor candidata de la biblioteca para pasar de «from» con la energía pedida (-1 bajar, 0 mantener, 1 subir). */
    static LibEntry suggest (Library& lib, const LibEntry& from, int direction, const juce::StringArray& exclude);
private:
    class Content;
    Hooks hooks;
};
}
