// TornaDJ — reloj MIDI y OSC
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Clock.h"

namespace torna::sync
{
juce::MemoryBlock oscMessage (const juce::String& address, const juce::Array<juce::var>& args)
{
    juce::MemoryOutputStream o;
    auto padString = [&] (const juce::String& s)
    {
        const auto u = s.toStdString();
        o.write (u.data(), u.size());
        const size_t n = u.size() + 1;
        for (size_t i = 0; i < n + ((4 - n % 4) % 4) - u.size(); ++i) o.writeByte (0);
    };
    padString (address);
    juce::String tags = ",";
    for (auto& a : args) tags << (a.isInt() || a.isInt64() || a.isBool() ? "i" : (a.isDouble() ? "f" : "s"));
    padString (tags);
    for (auto& a : args)
    {
        if (a.isInt() || a.isInt64() || a.isBool()) o.writeIntBigEndian ((int) a);
        else if (a.isDouble()) o.writeFloatBigEndian ((float) (double) a);
        else padString (a.toString());
    }
    return o.getMemoryBlock();
}

bool Sender::startMidi (const juce::String& id, juce::String& error)
{
    stopMidi();
    auto out = juce::MidiOutput::openDevice (id);
    if (out == nullptr) { error = juce::String::fromUTF8 ("no se pudo abrir esa salida MIDI"); return false; }
    { const juce::ScopedLock sl (lock); midi = std::move (out); }
    ensureRunning();
    return true;
}

void Sender::stopMidi()
{
    const juce::ScopedLock sl (lock);
    if (midi != nullptr) midi->sendMessageNow (juce::MidiMessage::midiStop());
    midi.reset();
}

bool Sender::startOsc (const juce::String& host, int port, juce::String& error)
{
    stopOsc();
    auto s = std::make_unique<juce::DatagramSocket> (true);
    if (! s->bindToPort (0)) { error = juce::String::fromUTF8 ("no se pudo abrir la red"); return false; }
    { const juce::ScopedLock sl (lock); udp = std::move (s); oscHost = host.trim().isEmpty() ? juce::String ("127.0.0.1") : host.trim(); oscPort = port; }
    ensureRunning();
    return true;
}

void Sender::stopOsc() { const juce::ScopedLock sl (lock); udp.reset(); }

void Sender::ensureRunning() { if (! isThreadRunning()) startThread (juce::Thread::Priority::high); }

void Sender::run()
{
    juce::int64 sentTicks = -1;
    int lastBeat = -1;
    bool wasPlaying = false;
    juce::String lastTitle, lastSection;
    double lastBpmSent = 0;
    while (! threadShouldExit())
    {
        Beat b;
        if (source) b = source();
        {
        const juce::ScopedLock sl (lock);
        if (midi == nullptr && udp == nullptr) break;
        const bool playing = b.playing && b.bpm > 0;
        if (midi != nullptr)
        {
            const auto ticks = (juce::int64) std::floor (b.beats * 24.0);
            if (playing && ! wasPlaying)
            {
                midi->sendMessageNow (juce::MidiMessage::midiStart());
                sentTicks = ticks;
            }
            else if (! playing && wasPlaying) midi->sendMessageNow (juce::MidiMessage::midiStop());
            if (playing)
            {
                if (sentTicks < 0 || std::abs (ticks - sentTicks) > 48) sentTicks = ticks;   // salto (otra canción, búsqueda): se vuelve a enganchar
                while (sentTicks < ticks) { midi->sendMessageNow (juce::MidiMessage::midiClock()); ++sentTicks; ++ticksSent; }
            }
            else if (b.bpm > 0)
            {
                // parado: el reloj sigue al tempo para que los equipos no pierdan la velocidad
                static double free = 0; free += 0.001 * b.bpm / 60.0 * 24.0;
                while (free >= 1.0) { midi->sendMessageNow (juce::MidiMessage::midiClock()); free -= 1.0; ++ticksSent; }
            }
        }
        if (udp != nullptr)
        {
            auto send = [&] (const juce::String& addr, const juce::Array<juce::var>& args)
            {
                const auto m = oscMessage (addr, args);
                udp->write (oscHost, oscPort, m.getData(), (int) m.getSize());
                ++oscSent;
            };
            const int beat = (int) std::floor (b.beats);
            if (playing && beat != lastBeat) { send ("/tornadj/beat", { (beat % 4 + 4) % 4 + 1, (double) b.bpm }); lastBeat = beat; }
            if (playing != wasPlaying) send ("/tornadj/play", { playing ? 1 : 0 });
            if (std::abs (b.bpm - lastBpmSent) > 0.05) { send ("/tornadj/bpm", { b.bpm }); lastBpmSent = b.bpm; }
            if (b.title != lastTitle) { send ("/tornadj/cancion", { b.title, b.artist }); send ("/tornadj/energia", { (double) b.energy }); lastTitle = b.title; }
            if (b.section != lastSection) { send ("/tornadj/seccion", { b.section }); lastSection = b.section; }
        }
        wasPlaying = playing;
        }
        juce::Thread::sleep (1);
    }
}
} // namespace torna::sync
