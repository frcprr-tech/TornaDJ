// TornaDJ — sonido de otra aplicación
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "AppAudio.h"

namespace torna::appaudio
{
static juce::String run (const juce::StringArray& args, int* exitCode = nullptr)
{
    juce::ChildProcess p;
    juce::StringArray a { "/usr/bin/env", "LANG=C", "LC_ALL=C" };
    a.addArray (args);
    if (! p.start (a, juce::ChildProcess::wantStdOut | juce::ChildProcess::wantStdErr)) { if (exitCode) *exitCode = -1; return {}; }
    auto out = p.readAllProcessOutput();
    p.waitForProcessToFinish (5000);
    if (exitCode) *exitCode = (int) p.getExitCode();
    return out;
}

static juce::File pactl()
{
    for (auto* f : { "/usr/bin/pactl", "/bin/pactl", "/usr/local/bin/pactl" }) if (juce::File (f).existsAsFile()) return juce::File (f);
    return {};
}

bool available() { return pactl().existsAsFile(); }

std::vector<App> parsePactl (const juce::String& text)
{
    std::vector<App> out;
    App cur;
    juce::String sink;
    auto flush = [&] { if (cur.id >= 0 && ! cur.binary.containsIgnoreCase ("tornadj") && ! cur.name.containsIgnoreCase ("tornadj") && sink != kSinkName) out.push_back (cur); };
    for (auto line : juce::StringArray::fromLines (text))
    {
        line = line.trim();
        if (line.startsWith ("Sink Input #")) { flush(); cur = {}; sink = {}; cur.id = line.fromFirstOccurrenceOf ("#", false, false).getIntValue(); continue; }
        auto val = [&] { return line.fromFirstOccurrenceOf ("=", false, false).trim().unquoted(); };
        if (line.startsWith ("application.name")) cur.name = val();
        else if (line.startsWith ("media.name")) cur.media = val();
        else if (line.startsWith ("application.process.binary")) cur.binary = val();
        else if (line.startsWith ("Sink:")) sink = line.fromFirstOccurrenceOf (":", false, false).trim();
    }
    flush();
    for (auto& a : out) if (a.name.isEmpty()) a.name = a.binary.isNotEmpty() ? a.binary : "App";
    return out;
}

std::vector<App> playing()
{
    if (! available()) return {};
    return parsePactl (run ({ pactl().getFullPathName(), "list", "sink-inputs" }));
}

static juce::String sinkIndexByName (const juce::String& name)
{
    for (auto& l : juce::StringArray::fromLines (run ({ pactl().getFullPathName(), "list", "short", "sinks" })))
    {
        auto f = juce::StringArray::fromTokens (l, "\t", "");
        if (f.size() > 1 && f[1] == name) return f[0];
    }
    return {};
}

juce::String capture (const App& a, juce::String& error)
{
    if (! available()) { error = juce::String::fromUTF8 ("Falta «pactl» (paquete pulseaudio-utils): sudo dnf install pulseaudio-utils"); return {}; }
    if (sinkIndexByName (kSinkName).isEmpty())
    {
        int code = 0;
        run ({ pactl().getFullPathName(), "load-module", "module-null-sink", juce::String ("sink_name=") + kSinkName,
               "sink_properties=device.description=TornaDJ_entrada" }, &code);
        if (code != 0 || sinkIndexByName (kSinkName).isEmpty()) { error = juce::String::fromUTF8 ("No se pudo crear la salida virtual (¿PipeWire o PulseAudio en marcha?)"); return {}; }
    }
    int code = 0;
    run ({ pactl().getFullPathName(), "move-sink-input", juce::String (a.id), kSinkName }, &code);
    if (code != 0) { error = juce::String::fromUTF8 ("No se pudo llevar el sonido de ") + a.name + juce::String::fromUTF8 (" (¿se cerró?)"); return {}; }
    return juce::String ("pulse:") + kSinkName + ".monitor";
}

void releaseAll()
{
    if (! available()) return;
    const auto idx = sinkIndexByName (kSinkName);
    if (idx.isEmpty()) return;
    // las aplicaciones que estaban en la salida virtual vuelven a la normal
    juce::String def = run ({ pactl().getFullPathName(), "get-default-sink" }).trim();
    for (auto& l : juce::StringArray::fromLines (run ({ pactl().getFullPathName(), "list", "short", "sink-inputs" })))
    {
        auto f = juce::StringArray::fromTokens (l, "\t", "");
        if (f.size() > 1 && f[1] == idx && def.isNotEmpty()) run ({ pactl().getFullPathName(), "move-sink-input", f[0], def });
    }
    for (auto& l : juce::StringArray::fromLines (run ({ pactl().getFullPathName(), "list", "short", "modules" })))
        if (l.contains ("module-null-sink") && l.contains (juce::String ("sink_name=") + kSinkName))
            run ({ pactl().getFullPathName(), "unload-module", juce::StringArray::fromTokens (l, "\t", "")[0] });
}
} // namespace torna::appaudio
