// TornaDJ — IA libre sin Internet: letras (Whisper) y voces naturales (Piper)
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "AiTools.h"
#include "../library/Library.h"
#include "../net/Http.h"

namespace torna::aitools
{
namespace
{
juce::String U (const char* s) { return juce::String::fromUTF8 (s); }

const char* kLyricsHelper = R"PY(#!/usr/bin/env python3
# TornaDJ: letras sincronizadas con faster-whisper (sin Internet una vez descargado el modelo). AGPLv3.
import sys, os, json
wav, out, lang, model = sys.argv[1:5]
from faster_whisper import WhisperModel
device, ct = "cpu", "int8"
try:
    import ctranslate2
    if ctranslate2.get_cuda_device_count() > 0:
        device, ct = "cuda", "float16"
except Exception:
    pass
here = os.path.dirname(os.path.abspath(__file__))
m = WhisperModel(model, device=device, compute_type=ct, download_root=os.path.join(here, "modelos-whisper"))
# El WAV ya viene a 16 kHz mono: se lee aquí y se pasa como números, sin PyAV (sus versiones 15+ rompen
# decode_audio con «unexpected keyword argument 'metadata_errors'»).
audio = wav
try:
    import wave, numpy as np
    with wave.open(wav, "rb") as wf:
        if wf.getframerate() == 16000 and wf.getnchannels() == 1 and wf.getsampwidth() == 2:
            audio = np.frombuffer(wf.readframes(wf.getnframes()), dtype=np.int16).astype(np.float32) / 32768.0
except Exception:
    audio = wav
segs, info = m.transcribe(audio, language=None if lang == "auto" else lang, vad_filter=True, word_timestamps=True)
dur = info.duration or 1.0
def stamp(t):
    mm = int(t // 60)
    return "%02d:%05.2f" % (mm, t - mm * 60)
lines = []
for s in segs:
    cur, start = [], None
    for w in (s.words or []):
        word = w.word.strip()
        if not word:
            continue
        if start is None:
            start = w.start
        cur.append((w.start, word))
        text = " ".join(x for _, x in cur)
        if len(text) > 38 or (word[-1] in ".!?" and len(cur) > 2):
            lines.append((start, cur)); cur, start = [], None
    if cur:
        lines.append((start if start is not None else s.start, cur))
    print(json.dumps({"progreso": min(1.0, s.end / dur)}), flush=True)
with open(out, "w", encoding="utf-8") as f:
    f.write("[re:TornaDJ - Whisper]\n")
    # LRC extendido: cada palabra con su tiempo (el karaoke la colorea justo cuando se canta)
    for t, words in lines:
        f.write("[%s]%s\n" % (stamp(t), " ".join("<%s>%s" % (stamp(ws), x) for ws, x in words)))
print(json.dumps({"lineas": len(lines), "dispositivo": device}), flush=True)
)PY";

const char* kVoiceHelper = R"PY(#!/usr/bin/env python3
# TornaDJ: voz natural con Piper (sin Internet). AGPLv3.
import sys, wave
model, out, text = sys.argv[1], sys.argv[2], sys.argv[3]
if model.startswith("kokoro:"):
    # Kokoro (Apache 2.0): voces más naturales. model = «kokoro:VOZ:carpeta-de-los-modelos»
    _, voice, folder = model.split(":", 2)
    import os, soundfile as sf
    from kokoro_onnx import Kokoro
    k = Kokoro(os.path.join(folder, "kokoro-v1.0.onnx"), os.path.join(folder, "voices-v1.0.bin"))
    samples, sr = k.create(text, voice=voice, speed=1.0, lang="es")
    sf.write(out, samples, sr, subtype="PCM_16")
    sys.exit(0)
from piper import PiperVoice
v = PiperVoice.load(model)
with wave.open(out, "wb") as w:
    if hasattr(v, "synthesize_wav"):
        v.synthesize_wav(text, w)
    else:
        v.synthesize(text, w)
)PY";

juce::String hfBase() { return "https://huggingface.co/rhasspy/piper-voices/resolve/main/es/"; }
} // namespace

juce::File home() { return Library::dataDirectory().getChildFile ("ia"); }
#if JUCE_WINDOWS
juce::File sharedPython() { return home().getChildFile ("python/python.exe"); }   // el Python portátil de Windows trae python.exe en su raíz
juce::File envPython (const juce::String& env) { return home().getChildFile (env).getChildFile ("Scripts/python.exe"); }
#else
juce::File sharedPython() { return home().getChildFile ("python/bin/python3"); }
juce::File envPython (const juce::String& env) { return home().getChildFile (env).getChildFile ("bin/python3"); }
#endif
bool lyricsInstalled() { return envPython ("letras").existsAsFile() && home().getChildFile ("letras/.listo").existsAsFile(); }
bool piperInstalled() { return envPython ("voces").existsAsFile() && home().getChildFile ("voces/.listo").existsAsFile(); }
juce::File helperScript (const juce::String& name) { return home().getChildFile (name); }

void writeHelpers()
{
    home().createDirectory();
    helperScript ("tornadj-letras.py").replaceWithText (kLyricsHelper, false, false, "\n");
    helperScript ("tornadj-voz-natural.py").replaceWithText (kVoiceHelper, false, false, "\n");
}

bool writeVocalsWav (const TrackData& t, const juce::File& out, const StemSet* stemsOverride)
{
    const auto* st = stemsOverride != nullptr ? stemsOverride : t.stems.load();
    const int64_t n = t.numSamples;
    if (n <= 0) return false;
    const double ratio = t.sampleRate / 16000.0;
    const int64_t m = (int64_t) (n / ratio);
    juce::AudioBuffer<float> mono (1, (int) m);
    auto src = [&] (int64_t i)
    {
        if (st != nullptr && st->readyAt (i) && i < (int64_t) st->data[StemSet::Vocals][0].size())
            return 0.5f * (st->data[StemSet::Vocals][0][(size_t) i] + st->data[StemSet::Vocals][1][(size_t) i]) / 32767.0f;
        if (st != nullptr && st->fallback != nullptr && i < (int64_t) st->fallback->data[StemSet::Vocals][0].size())
            return 0.5f * (st->fallback->data[StemSet::Vocals][0][(size_t) i] + st->fallback->data[StemSet::Vocals][1][(size_t) i]) / 32767.0f;
        return 0.5f * (t.sample (0, i) + t.sample (1, i));
    };
    // promedio de la ventana (filtro anti-aliasing sencillo) y diezmado
    float* d = mono.getWritePointer (0);
    for (int64_t j = 0; j < m; ++j)
    {
        const int64_t a = (int64_t) (j * ratio), b = juce::jmin (n, (int64_t) ((j + 1) * ratio));
        double s = 0; for (int64_t i = a; i < b; ++i) s += src (i);
        d[j] = (float) (s / (double) juce::jmax<int64_t> (1, b - a));
    }
    out.deleteFile();
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::OutputStream> os (out.createOutputStream());
    std::unique_ptr<juce::AudioFormatWriter> w (os != nullptr ? wav.createWriterFor (os.get(), 16000, 1, 16, {}, 0) : nullptr);
    if (w == nullptr) return false;
    os.release();
    return w->writeFromAudioSampleBuffer (mono, 0, (int) m);
}

bool transcribe (const juce::File& wav, const juce::File& outLrc, const juce::String& language, const juce::String& model,
                 const std::atomic<bool>& cancel, std::function<void (float)> progress, juce::String& error, const juce::StringArray& helperOverride)
{
    juce::StringArray args;
    if (helperOverride.isEmpty())
    {
        if (! lyricsInstalled()) { error = U ("las letras con IA no están instaladas"); return false; }
        writeHelpers();
        args = { envPython ("letras").getFullPathName(), helperScript ("tornadj-letras.py").getFullPathName() };
    }
    else args = helperOverride;
    args.addArray ({ wav.getFullPathName(), outLrc.getFullPathName(), language.isEmpty() ? juce::String ("es") : language, model.isEmpty() ? juce::String ("small") : model });
    outLrc.getParentDirectory().createDirectory();
    juce::ChildProcess p;
    if (! p.start (args, juce::ChildProcess::wantStdOut | juce::ChildProcess::wantStdErr)) { error = U ("no se pudo iniciar Whisper"); return false; }
    juce::String buf, tail;
    while (p.isRunning() || buf.isNotEmpty())
    {
        if (cancel.load()) { p.kill(); error = "Cancelado"; return false; }
        char b[1024];
        const int got = p.readProcessOutput (b, sizeof (b));
        if (got > 0) buf += juce::String::fromUTF8 (b, got);
        else if (! p.isRunning()) { buf += p.readAllProcessOutput(); }
        else juce::Thread::sleep (50);
        while (buf.containsChar ('\n'))
        {
            const auto line = buf.upToFirstOccurrenceOf ("\n", false, false);
            buf = buf.fromFirstOccurrenceOf ("\n", false, false);
            tail = (tail + line + "\n").getLastCharacters (600);
            const auto v = juce::JSON::parse (line);
            if (v.hasProperty ("progreso") && progress) progress ((float) (double) v["progreso"]);
        }
        if (! p.isRunning() && ! buf.containsChar ('\n')) { tail += buf; buf.clear(); }
    }
    if (! outLrc.existsAsFile() || outLrc.getSize() < 20)
    {
        error = tail.containsIgnoreCase ("connect") || tail.containsIgnoreCase ("resolve")
              ? U ("la primera vez hace falta Internet para descargar el modelo de Whisper")
              : U ("Whisper no generó la letra: ") + tail.trim().getLastCharacters (200);
        return false;
    }
    return true;
}

// ------------------------------------------------------------------------------------------------
std::vector<Voice> voices()
{
    // Todas las voces en español del catálogo libre de Piper (no hay más latinas: 2 de México y 1 de Argentina),
    // más las de Kokoro, que suenan más naturales (más lentas de generar: unos segundos por frase).
    const juce::String kk = "https://github.com/thewh1teagle/kokoro-onnx/releases/download/model-files-v1.0/";
    return {
        { "es_MX-claude-high",     U ("Mujer · México (alta calidad)"),            hfBase() + "es_MX/claude/high/es_MX-claude-high.onnx" },
        { "es_MX-ald-medium",      U ("Hombre · México"),                          hfBase() + "es_MX/ald/medium/es_MX-ald-medium.onnx" },
        { "es_AR-daniela-high",    U ("Mujer · Argentina (alta calidad)"),         hfBase() + "es_AR/daniela/high/es_AR-daniela-high.onnx" },
        { "kokoro:ef_dora",        U ("Mujer · Dora (Kokoro, más natural)"),       kk },
        { "kokoro:em_alex",        U ("Hombre · Alex (Kokoro, más natural)"),      kk },
        { "kokoro:em_santa",       U ("Hombre · Santa (Kokoro, voz grave)"),       kk },
        { "es_ES-davefx-medium",   U ("Hombre · España"),                          hfBase() + "es_ES/davefx/medium/es_ES-davefx-medium.onnx" },
        { "es_ES-sharvard-medium", U ("Hombre y mujer · España (Sharvard)"),       hfBase() + "es_ES/sharvard/medium/es_ES-sharvard-medium.onnx" },
        { "es_ES-mls_10246-low",   U ("Hombre · España (calidad básica)"),         hfBase() + "es_ES/mls_10246/low/es_ES-mls_10246-low.onnx" },
        { "es_ES-mls_9972-low",    U ("Mujer · España (calidad básica)"),          hfBase() + "es_ES/mls_9972/low/es_ES-mls_9972-low.onnx" },
        { "es_ES-carlfm-x_low",    U ("Hombre · España (muy ligera)"),             hfBase() + "es_ES/carlfm/x_low/es_ES-carlfm-x_low.onnx" } };
}

bool isKokoro (const juce::String& id) { return id.startsWith ("kokoro:"); }
static juce::File kokoroFolder() { return home().getChildFile ("voces-modelos").getChildFile ("kokoro"); }

juce::File voiceFile (const juce::String& id)
{
    if (isKokoro (id)) return kokoroFolder().getChildFile ("kokoro-v1.0.onnx");
    return home().getChildFile ("voces-modelos").getChildFile (id + ".onnx");
}
bool voiceInstalled (const juce::String& id)
{
    if (isKokoro (id)) return kokoroFolder().getChildFile ("kokoro-v1.0.onnx").getSize() > 100000000 && kokoroFolder().getChildFile ("voices-v1.0.bin").existsAsFile();
    return voiceFile (id).existsAsFile() && voiceFile (id).getSiblingFile (id + ".onnx.json").existsAsFile();
}

bool downloadVoice (const juce::String& id, juce::String& error)
{
    for (auto& v : voices())
        if (v.id == id)
        {
            if (isKokoro (id))
            {
                // quien instaló las voces antes de esta versión no tiene Kokoro en su entorno: se añade
                {
                    juce::ChildProcess chk;
                    bool have = chk.start ({ envPython ("voces").getFullPathName(), "-c", "import kokoro_onnx, soundfile" }) && chk.waitForProcessToFinish (60000) && chk.getExitCode() == 0;
                    if (! have)
                    {
                        juce::ChildProcess pip;
                        if (! pip.start ({ envPython ("voces").getFullPathName(), "-m", "pip", "install", "-q", "kokoro-onnx", "soundfile" }, juce::ChildProcess::wantStdErr | juce::ChildProcess::wantStdOut))
                        { error = U ("no se pudo instalar Kokoro"); return false; }
                        const auto log = pip.readAllProcessOutput();
                        pip.waitForProcessToFinish (1800000);
                        juce::ChildProcess chk2;
                        if (! (chk2.start ({ envPython ("voces").getFullPathName(), "-c", "import kokoro_onnx, soundfile" }) && chk2.waitForProcessToFinish (60000) && chk2.getExitCode() == 0))
                        { error = U ("no se pudo instalar Kokoro: ") + log.trim().getLastCharacters (160); return false; }
                    }
                }
                // un solo modelo (330 MB) para las tres voces de Kokoro
                kokoroFolder().createDirectory();
                auto r = net::download (v.url + "kokoro-v1.0.onnx", kokoroFolder().getChildFile ("kokoro-v1.0.onnx"), 1800);
                if (r.ok()) r = net::download (v.url + "voices-v1.0.bin", kokoroFolder().getChildFile ("voices-v1.0.bin"), 600);
                if (! r.ok()) { error = r.error.isNotEmpty() ? r.error : U ("no se pudo descargar Kokoro"); kokoroFolder().deleteRecursively(); return false; }
                return true;
            }
            const auto f = voiceFile (id);
            auto r = net::download (v.url, f, 900);
            if (r.ok()) r = net::download (v.url + ".json", f.getSiblingFile (id + ".onnx.json"), 120);
            if (! r.ok()) { error = r.error.isNotEmpty() ? r.error : U ("no se pudo descargar la voz"); f.deleteFile(); return false; }
            return true;
        }
    error = U ("voz desconocida");
    return false;
}

bool speak (const juce::String& id, const juce::String& text, const juce::File& out, juce::String& error)
{
    if (! piperInstalled()) { error = U ("las voces naturales no están instaladas"); return false; }
    if (! voiceInstalled (id)) { error = U ("esa voz no está descargada"); return false; }
    writeHelpers();
    out.deleteFile();
    juce::ChildProcess p;
    if (! p.start ({ envPython ("voces").getFullPathName(), helperScript ("tornadj-voz-natural.py").getFullPathName(),
                     isKokoro (id) ? id + ":" + kokoroFolder().getFullPathName() : voiceFile (id).getFullPathName(), out.getFullPathName(), text }, juce::ChildProcess::wantStdOut | juce::ChildProcess::wantStdErr))
    { error = U ("no se pudo iniciar Piper"); return false; }
    const auto log = p.readAllProcessOutput();
    p.waitForProcessToFinish (120000);
    if (! out.existsAsFile() || out.getSize() < 1000) { error = U ("Piper no generó el audio: ") + log.trim().getLastCharacters (160); return false; }
    return true;
}
} // namespace torna::aitools
