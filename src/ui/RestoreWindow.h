// TornaDJ — taller de restauración de vinilos, casetes y grabaciones antiguas (ventana).
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Ui.h"

namespace torna
{
class RestoreWindow : public juce::DocumentWindow
{
public:
    explicit RestoreWindow (AppContext& c);
    ~RestoreWindow() override;
    void closeButtonPressed() override;
    /** Abre una grabación (WAV, FLAC, MP3…) para restaurarla. */
    void openFile (const juce::File& f);
private:
    class Content;
    Content* content = nullptr;
};
} // namespace torna
