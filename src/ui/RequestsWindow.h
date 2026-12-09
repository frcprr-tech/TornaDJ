// TornaDJ — ventana de peticiones del público: activar, código QR y aceptar o rechazar.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Ui.h"
#include "party/RequestServer.h"

namespace torna
{
class RequestsWindow : public juce::DocumentWindow
{
public:
    struct Hooks
    {
        std::function<void (const juce::String& path, bool soon)> accept;   // a la cola del automix
        std::function<void (bool show, const juce::Image& qr)> showOnVideo;
        std::function<void (bool on)> onToggle;
    };
    RequestsWindow (AppContext& c, RequestServer& s, Hooks h);
    void closeButtonPressed() override { setVisible (false); }
private:
    class Content;
    Hooks hooks;
};
}
