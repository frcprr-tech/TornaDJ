// TornaDJ — «Sonido parejo por género»: las curvas de ecualización (ver, crear, retocar, versiones, compartir),
// comparar una canción antes y después y guardar canciones procesadas por lotes.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Ui.h"

namespace torna
{
class SoundLabWindow : public juce::DocumentWindow
{
public:
    SoundLabWindow (AppContext& c, const juce::StringArray& paths);
    ~SoundLabWindow() override;
    void closeButtonPressed() override;
    /** Canciones elegidas en la biblioteca (para crear curvas, comparar y procesar). */
    void setSongs (const juce::StringArray& paths);
private:
    class Content;
    Content* content = nullptr;
};
} // namespace torna
