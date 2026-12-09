// TornaDJ — tanda 6: control remoto, luces, sincronía con otros equipos
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Ui.h"
#include "party/Remote.h"
#include "party/RequestServer.h"
#include "lights/Lights.h"
#include "sync/Clock.h"

namespace torna
{
class RemoteWindow : public juce::DocumentWindow
{
public:
    RemoteWindow (AppContext& c, RemoteControl& rc, RequestServer& srv);
    void closeButtonPressed() override { setVisible (false); }
private:
    class Content;
};

class LightsWindow : public juce::DocumentWindow
{
public:
    LightsWindow (AppContext& c, lights::Sender& s);
    void closeButtonPressed() override { setVisible (false); }
    static std::vector<lights::Fixture> loadFixtures();
    static void saveFixtures (const std::vector<lights::Fixture>&);
private:
    class Content;
};

class SyncWindow : public juce::DocumentWindow
{
public:
    SyncWindow (AppContext& c, sync::Sender& s);
    void closeButtonPressed() override { setVisible (false); }
private:
    class Content;
};
}
