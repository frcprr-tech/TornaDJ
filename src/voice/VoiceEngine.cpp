// TornaDJ — control por voz (puente con el reconocedor libre Vosk, sin Internet)
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "VoiceEngine.h"
#include "../library/Library.h"

namespace torna::voice
{
namespace
{
const char* kHelper = R"PY(#!/usr/bin/env python3
# TornaDJ: puente con Vosk (reconocimiento de voz libre y sin Internet). AGPLv3.
# Recibe audio de 16 kHz mono en 16 bits por un socket local y devuelve las frases en JSON, una por línea.
import sys, json, socket
try:
    from vosk import Model, KaldiRecognizer, SetLogLevel
except Exception as e:
    print(json.dumps({"error": "falta vosk: %s" % e}), flush=True); sys.exit(2)
SetLogLevel(-1)
port = int(sys.argv[1]); model_dir = sys.argv[2]
s = socket.create_connection(("127.0.0.1", port))
def send(o): s.sendall((json.dumps(o, ensure_ascii=False) + "\n").encode("utf-8"))
try:
    rec = KaldiRecognizer(Model(model_dir), 16000)
except Exception as e:
    send({"error": "no se pudo cargar el modelo: %s" % e}); sys.exit(3)
send({"ready": True})
last = ""
while True:
    data = s.recv(8192)
    if not data: break
    if rec.AcceptWaveform(data):
        t = json.loads(rec.Result()).get("text", "")
        last = ""
        if t: send({"text": t})
    else:
        p = json.loads(rec.PartialResult()).get("partial", "")
        if p and p != last:
            last = p; send({"partial": p})
)PY";
} // namespace

juce::File home() { return Library::dataDirectory().getChildFile ("voz"); }
juce::File pythonProgram()
{
   #if JUCE_WINDOWS
    return home().getChildFile ("venv/Scripts/python.exe");
   #else
    return home().getChildFile ("venv/bin/python3");
   #endif
}
juce::File modelDirectory() { return home().getChildFile ("modelo"); }
juce::File helperScript() { return home().getChildFile ("tornadj-voz.py"); }
juce::String modelUrl() { return "https://alphacephei.com/vosk/models/vosk-model-small-es-0.42.zip"; }
bool installed() { return pythonProgram().existsAsFile() && modelDirectory().getChildFile ("am").isDirectory(); }

bool writeHelper()
{
    home().createDirectory();
    return helperScript().replaceWithText (kHelper, false, false, "\n");
}

void Listener::status (const juce::String& s, bool err)
{
    juce::MessageManager::callAsync ([this, w = std::weak_ptr<bool> (alive), s, err]
    {
        if (w.expired()) return;
        if (onStatus) onStatus (s, err);
    });
}

bool Listener::start (const juce::StringArray& helperOverride)
{
    stop();
    if (helperOverride.isEmpty())
    {
        if (! installed()) { if (onStatus) onStatus (juce::String::fromUTF8 ("El reconocedor de voz no está instalado"), true); return false; }
        writeHelper();
        command = { pythonProgram().getFullPathName(), helperScript().getFullPathName(), "%PORT%", modelDirectory().getFullPathName() };
    }
    else command = helperOverride;
    tap = std::make_unique<AudioEngine::MasterTap> ((int) (engine.getSampleRate() * 2.0));
    engine.setVoiceTap (tap.get());
    startThread();
    return true;
}

void Listener::stop()
{
    signalThreadShouldExit();
    if (proc != nullptr) proc->kill();
    stopThread (3000);
    engine.setVoiceTap (nullptr);
    tap.reset();
    proc.reset();
}

void Listener::run()
{
    backgroundPriority (8);
    juce::StreamingSocket server;
    if (! server.createListener (0, "127.0.0.1")) { status (juce::String::fromUTF8 ("No se pudo abrir el socket local"), true); return; }
    auto args = command;
    for (auto& a : args) a = a.replace ("%PORT%", juce::String (server.getBoundPort()));
    proc = std::make_unique<juce::ChildProcess>();
    if (! proc->start (args, juce::ChildProcess::wantStdOut | juce::ChildProcess::wantStdErr))
    { status (juce::String::fromUTF8 ("No se pudo iniciar el reconocedor"), true); return; }
    status (juce::String::fromUTF8 ("Cargando el modelo de voz…"));

    std::unique_ptr<juce::StreamingSocket> conn;
    for (int i = 0; i < 300 && ! threadShouldExit() && conn == nullptr; ++i)
    {
        if (server.waitUntilReady (true, 100) == 1) conn.reset (server.waitForNextConnection());
        if (! proc->isRunning() && conn == nullptr)
        {
            const auto out = proc->readAllProcessOutput().trim();
            status (juce::String::fromUTF8 ("El reconocedor se cerró: ") + (out.isNotEmpty() ? out.getLastCharacters (200) : juce::String ("sin mensaje")), true);
            return;
        }
    }
    if (conn == nullptr) { status (juce::String::fromUTF8 ("El reconocedor no respondió"), true); return; }

    Resampler16k rs; rs.setInputRate (engine.getSampleRate());
    std::vector<float> inter (4096 * 2), mono (4096);
    juce::String pending;
    bool ready = false;
    while (! threadShouldExit())
    {
        // 1) audio del micrófono → 16 kHz
        const int got = tap->pull (inter.data(), 4096);
        if (got > 0)
        {
            float pk = 0;
            for (int i = 0; i < got; ++i) { mono[(size_t) i] = inter[(size_t) i * 2]; pk = std::max (pk, std::abs (mono[(size_t) i])); }
            level.store (pk);
            if (ready)
            {
                juce::MemoryOutputStream out;
                rs.process (mono.data(), got, out);
                if (out.getDataSize() > 0 && conn->write (out.getData(), (int) out.getDataSize()) < 0)
                { status (juce::String::fromUTF8 ("Se perdió la conexión con el reconocedor"), true); break; }
            }
        }
        // 2) frases reconocidas
        while (conn->waitUntilReady (true, 0) == 1)
        {
            char buf[2048];
            const int n = conn->read (buf, sizeof (buf), false);
            if (n <= 0) { status (juce::String::fromUTF8 ("El reconocedor se cerró"), true); signalThreadShouldExit(); break; }
            pending += juce::String::fromUTF8 (buf, n);
        }
        while (pending.containsChar ('\n'))
        {
            const auto line = pending.upToFirstOccurrenceOf ("\n", false, false);
            pending = pending.fromFirstOccurrenceOf ("\n", false, false);
            const auto v = juce::JSON::parse (line);
            if (v["ready"]) { ready = true; status (juce::String::fromUTF8 ("Escuchando")); }
            else if (v.hasProperty ("error")) status (v["error"].toString(), true);
            else if (v.hasProperty ("text"))
                juce::MessageManager::callAsync ([this, w = std::weak_ptr<bool> (alive), t = v["text"].toString()] { if (! w.expired() && onText) onText (t); });
            else if (v.hasProperty ("partial"))
                juce::MessageManager::callAsync ([this, w = std::weak_ptr<bool> (alive), t = v["partial"].toString()] { if (! w.expired() && onPartial) onPartial (t); });
        }
        if (got <= 0) juce::Thread::sleep (15);
    }
    conn->close();
    if (proc != nullptr) proc->kill();
}
} // namespace torna::voice
