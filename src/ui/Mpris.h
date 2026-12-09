// TornaDJ — teclas multimedia y control desde el escritorio (MPRIS por D-Bus)
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <juce_events/juce_events.h>
#include <functional>

namespace torna
{
/**
    Publica TornaDJ como reproductor MPRIS en el bus de sesión: las teclas ⏯ ⏭ ⏮ del teclado,
    el menú de sonido de GNOME/KDE, auriculares Bluetooth y «playerctl» lo controlan, y muestran
    la canción que suena con su carátula. Usa libdbus del sistema (se carga al arrancar; si no
    existe, simplemente no hace nada).
*/
class Mpris : private juce::Timer
{
public:
    struct State
    {
        bool playing = false, loaded = false;
        juce::String title, artist, album, artUrl;
        double length = 0, position = 0, volume = 1;
        int serial = 0;
    };
    struct Hooks
    {
        std::function<void()> playPause, play, pause, stop, next, previous, raise;
        std::function<void (double)> setVolume;
        std::function<State()> state;
    };

    explicit Mpris (Hooks h);
    ~Mpris() override;
    bool isActive() const { return conn != nullptr; }
    juce::String busName() const { return name; }

private:
    void timerCallback() override;
    void handle (void* msg);
    void emitChanges (bool status, bool meta);
    Hooks hooks;
    void* conn = nullptr;
    juce::String name;
    State last;
};
} // namespace torna
