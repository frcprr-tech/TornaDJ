// TornaDJ — sincronía con otros equipos: reloj MIDI (24 pulsos por tiempo) y mensajes OSC
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "../engine/Common.h"
#include <juce_audio_devices/juce_audio_devices.h>
#include <functional>

namespace torna::sync
{
/** Estado del tempo maestro (lo que más suena). */
struct Beat
{
    bool playing = false;
    double bpm = 0, beats = 0;     // tiempos desde el principio (con fracción)
    float energy = 0;
    juce::String title, artist, section;
};

/** Mensaje OSC 1.0 (dirección, etiquetas de tipo y argumentos int/float/texto). */
juce::MemoryBlock oscMessage (const juce::String& address, const juce::Array<juce::var>& args);

/**
    Envía el reloj MIDI a otra máquina (caja de ritmos, sintetizador, otro programa, consola de luces)
    y mensajes OSC a programas de vídeo o luces (Resolume, QLC+, TouchDesigner…): cada tiempo,
    el BPM, la canción, la energía y la parte de la canción.
*/
class Sender : private juce::Thread
{
public:
    Sender() : juce::Thread ("TornaDJ reloj") {}
    ~Sender() override { stopAll(); }
    std::function<Beat()> source;            // se llama desde este hilo: solo datos atómicos
    bool startMidi (const juce::String& deviceIdentifier, juce::String& error);
    void stopMidi();
    bool startOsc (const juce::String& host, int port, juce::String& error);
    void stopOsc();
    void stopAll() { stopMidi(); stopOsc(); }
    bool midiOn() const { return midi != nullptr; }
    bool oscOn() const { return udp != nullptr; }
    std::atomic<juce::int64> ticksSent { 0 }, oscSent { 0 };
private:
    void run() override;
    void ensureRunning();
    juce::CriticalSection lock;
    std::unique_ptr<juce::MidiOutput> midi;
    std::unique_ptr<juce::DatagramSocket> udp;
    juce::String oscHost; int oscPort = 7000;
};
} // namespace torna::sync
