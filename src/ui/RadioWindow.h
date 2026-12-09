// TornaDJ — radios por Internet: buscar emisoras, guardarlas y ponerlas en un plato.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Ui.h"
#include "engine/Radio.h"

namespace torna
{
class RadioWindow : public juce::DocumentWindow
{
public:
    struct Hooks { std::function<void (int deck, const radio::Station&)> play; };
    RadioWindow (AppContext& c, Hooks h);
    void closeButtonPressed() override { setVisible (false); }
    /** Emisoras guardadas (radios.json en la carpeta de datos). */
    static std::vector<radio::Station> loadFavourites();
    static void saveFavourites (const std::vector<radio::Station>&);
private:
    class Content;
    Hooks hooks;
};
}
