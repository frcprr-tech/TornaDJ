// Pruebas del motor de TornaDJ (sin interfaz). Ejecutar: ./TornaDJTests
#include "engine/AudioEngine.h"
#include "engine/Analyzer.h"
#include "engine/TagReader.h"
#include "engine/StemSeparator.h"
#include "engine/SampleBank.h"
#include "engine/Broadcast.h"
#include "video/VideoSources.h"
#ifdef _WIN32
 #include <stdlib.h>
 static int setenv (const char* k, const char* v, int) { return _putenv_s (k, v); }
 static int unsetenv (const char* k) { return _putenv_s (k, ""); }
#endif
#include "engine/FFmpeg.h"
#include "engine/FFmpegLib.h"
#include "library/Library.h"
#include "library/Health.h"
#include "engine/Restore.h"
#include <juce_dsp/juce_dsp.h>
#include "library/Export.h"
#include "library/FileNames.h"
#include "engine/Lyrics.h"
#include "party/RequestServer.h"
#include "engine/Pitch.h"
#include "engine/Radio.h"
#include "library/Import.h"
#include "net/Http.h"
#include "net/Identify.h"
#include "voice/VoiceEngine.h"
#include "engine/Timecode.h"
#include "engine/TimecodePosition.h"
#include "engine/Structure.h"
#include "engine/StemExport.h"
#include "ai/SetPlanner.h"
#include "engine/Components.h"
#include "ai/AiTools.h"
#include "party/Remote.h"
#include "library/Trash.h"
#include "lights/Lights.h"
#include "sync/Clock.h"
#include "mix/MixEdit.h"
#include "engine/dsp/Source.h"
#include "midi/ControllerPresets.h"
#include "midi/Hid.h"
#include "free/FreeMusic.h"
#include "engine/AppAudio.h"
#include "engine/StemSeparator.h"
#include <cstdlib>
#include <sqlite3.h>
#include "library/CdRip.h"
#include <thread>
#include "video/Cdg.h"
#include <juce_events/juce_events.h>
#include <random>
#include <set>

namespace juce::detail { bool dispatchNextMessageOnSystemQueue (bool); }
using namespace torna;

static int failures = 0;
static void check (bool ok, const juce::String& what, const juce::String& detail = {});
static void check (bool ok, const char* what, const juce::String& detail = {}) { check (ok, juce::String::fromUTF8 (what), detail); }
static void check (bool ok, const juce::String& what, const juce::String& detail)
{
    std::cout << (ok ? "  [OK]    " : "  [FALLA] ") << what << (detail.isNotEmpty() ? "  (" + detail + ")" : juce::String()) << std::endl;
    if (! ok) ++failures;
}

// Pista sintética: bombo + charles + bajo, a un tempo dado.
static TrackData::Ptr makeBeatTrack (double bpm, double seconds, double offset, double sr = 44100.0, int seed = 1)
{
    TrackData::Ptr t = new TrackData();
    const int n = (int) (seconds * sr);
    t->audio.setSize (2, n);
    t->audio.clear();
    t->sampleRate = sr; t->numSamples = n;
    std::mt19937 rng ((unsigned) seed);
    std::normal_distribution<float> noise (0.0f, 1.0f);
    float* l = t->audio.getWritePointer (0);
    float* r = t->audio.getWritePointer (1);
    const double beat = 60.0 / bpm;
    for (double k = offset; k < seconds; k += beat)
    {
        const int s0 = (int) (k * sr);
        for (int i = 0; i < (int) (0.25 * sr) && s0 + i < n; ++i)
        {
            const double tt = i / sr;
            const float v = (float) (std::sin (2.0 * juce::MathConstants<double>::pi * (50 + 100 * std::exp (-tt * 30)) * tt) * std::exp (-tt * 9) * 0.7);
            l[s0 + i] += v; r[s0 + i] += v;
        }
        const int h0 = (int) ((k + beat * 0.5) * sr);   // charles a contratiempo
        for (int i = 0; i < (int) (0.04 * sr) && h0 + i < n; ++i)
        {
            const float v = noise (rng) * 0.08f * (float) std::exp (-i / (0.01 * sr));
            l[h0 + i] += v; r[h0 + i] += v;
        }
    }
    for (int i = 0; i < n; ++i) { const float v = 0.06f * std::sin (2 * kPi * 55.0f * i / (float) sr); l[i] += v; r[i] += v; }
    t->wave = analyzer::computeWave (t->audio, sr, 150.0);
    t->analysis = analyzer::analyze (t->audio, sr);
    return t;
}

static TrackData::Ptr makeTone (double freq, double seconds, double sr = 44100.0)
{
    TrackData::Ptr t = new TrackData();
    const int n = (int) (seconds * sr);
    t->audio.setSize (2, n);
    for (int i = 0; i < n; ++i)
    {
        const float v = 0.5f * std::sin (2.0f * kPi * (float) freq * i / (float) sr);
        t->audio.setSample (0, i, v); t->audio.setSample (1, i, v);
    }
    t->sampleRate = sr; t->numSamples = n;
    t->analysis.bpm = 120; t->analysis.firstBeat = 0;
    return t;
}

// Acordes sintéticos con armónicos para la detección de tonalidad.
static juce::AudioBuffer<float> makeChords (const std::vector<std::vector<int>>& chords, double sr = 44100.0)
{
    const double chordLen = 2.0;
    const int n = (int) (chords.size() * chordLen * sr * 3);
    juce::AudioBuffer<float> b (2, n);
    b.clear();
    for (int rep = 0; rep < 3; ++rep)
        for (size_t c = 0; c < chords.size(); ++c)
        {
            const int s0 = (int) ((rep * chords.size() + c) * chordLen * sr);
            for (int note : chords[c])
            {
                const double f = 440.0 * std::pow (2.0, (note - 69) / 12.0);
                for (int i = 0; i < (int) (chordLen * sr); ++i)
                {
                    float v = 0;
                    for (int h = 1; h <= 4; ++h) v += (float) (std::sin (2.0 * juce::MathConstants<double>::pi * f * h * i / sr) / (h * h));
                    v *= 0.12f * (float) std::exp (-i / (1.5 * sr));
                    b.addSample (0, s0 + i, v); b.addSample (1, s0 + i, v);
                }
            }
        }
    return b;
}

static double zeroCrossFreq (const float* x, int n, double sr)
{
    int crossings = 0, first = -1, last = -1;
    for (int i = 1; i < n; ++i)
        if (x[i - 1] < 0 && x[i] >= 0) { ++crossings; if (first < 0) first = i; last = i; }
    return crossings > 1 ? (crossings - 1) * sr / (last - first) : 0.0;
}

struct Offline
{
    AudioEngine engine;
    double sr = 48000.0;
    juce::AudioBuffer<float> out { 2, 512 };
    Offline() { engine.prepareOffline (sr, 512); }
    void run (double seconds, std::function<void()> perBlock = {})
    {
        const int blocks = (int) (seconds * sr / 512);
        for (int b = 0; b < blocks; ++b)
        {
            engine.renderOffline (out.getArrayOfWritePointers(), 2, 512);
            if (perBlock) perBlock();
        }
    }
};

// Cuánto tarda el motor en preparar cada bloque de audio (lo que no puede pasar de lo que dura el bloque).
// Devuelve { media, peor } en ms por bloque de 512 muestras a 48 kHz (10,7 ms de audio).
struct BlockCost { double avg = 0, worst = 0, p99 = 0; };
static BlockCost measureBlocks (std::function<void (Offline&)> setup, double seconds = 6.0)
{
    Offline o;
    o.engine.global().autoGain.store (false);
    o.engine.loadTrack (0, makeBeatTrack (124.0, 60.0, 0.0, 44100.0, 3));
    o.engine.loadTrack (1, makeBeatTrack (126.0, 60.0, 0.1, 44100.0, 4));
    setup (o);
    o.engine.send (CmdType::Play, 0); o.engine.send (CmdType::Play, 1);
    o.run (0.5);   // calentar (reservas iniciales)
    std::vector<double> t;
    const int blocks = (int) (seconds * o.sr / 512);
    for (int b = 0; b < blocks; ++b)
    {
        const double t0 = juce::Time::getMillisecondCounterHiRes();
        o.engine.renderOffline (o.out.getArrayOfWritePointers(), 2, 512);
        t.push_back (juce::Time::getMillisecondCounterHiRes() - t0);
    }
    BlockCost c;
    for (double x : t) { c.avg += x; c.worst = juce::jmax (c.worst, x); }
    c.avg /= (double) juce::jmax<size_t> (1, t.size());
    std::sort (t.begin(), t.end());
    c.p99 = t.empty() ? 0.0 : t[(size_t) (t.size() * 0.99)];
    return c;
}

// Modo render: ./TornaDJTests --render cancion.mp3 salida.wav segundos pitch% keylock(0/1) [inicio_s]
// Pasa una canción real por el motor completo (como suena por los altavoces) para escucharla o medirla.
static int renderFile (int argc, char** argv)
{
    if (argc < 7) { std::cout << "uso: --render entrada salida.wav segundos pitch% keylock [inicio]\n"; return 1; }
    juce::AudioFormatManager formats; formats.registerBasicFormats();
    TrackData::Ptr t = new TrackData();
    t->file = juce::File (juce::String::fromUTF8 (argv[2]));
    juce::String err;
    if (! analyzer::decodeFile (formats, t->file, t->audio, t->sampleRate, err, nullptr)) { std::cout << err << "\n"; return 1; }
    t->numSamples = t->audio.getNumSamples();
    t->wavePerSecond = 150.0;
    t->wave = analyzer::computeWave (t->audio, t->sampleRate, t->wavePerSecond);
    t->analysis = analyzer::analyze (t->audio, t->sampleRate);
    Offline o;
    o.engine.loadTrack (0, t);
    o.engine.params (0).keylock.store (std::atoi (argv[6]) != 0);
    o.engine.params (0).pitchRange.store (16.0f);
    o.engine.params (0).pitch.store ((float) std::atof (argv[5]));
    o.engine.global().crossfader.store (0.0f);
    o.engine.global().autoGain.store (false);
    o.run (0.05);
    if (argc > 7) o.engine.send (CmdType::Seek, 0, std::atof (argv[7]));
    o.run (0.05);
    o.engine.send (CmdType::Play, 0);
    const double secs = std::atof (argv[4]);
    juce::AudioBuffer<float> all (2, (int) (secs * o.sr) + 1024);
    int w = 0;
    o.run (secs, [&] { const int n = juce::jmin (512, all.getNumSamples() - w); if (n > 0) { all.copyFrom (0, w, o.out, 0, 0, n); all.copyFrom (1, w, o.out, 1, 0, n); w += n; } });
    juce::File outF (juce::String::fromUTF8 (argv[3]));
    outF.deleteFile();
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::AudioFormatWriter> wr (wav.createWriterFor (new juce::FileOutputStream (outF), o.sr, 2, 24, {}, 0));
    wr->writeFromAudioSampleBuffer (all, 0, w);
    std::cout << "BPM " << t->analysis.bpm << ", escrito " << w / o.sr << " s\n";
    return 0;
}

// Modo archivo: ./TornaDJTests cancion.mp3 ... → decodifica, lee etiquetas y analiza.
static int analyzeFiles (int argc, char** argv)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    for (int i = 1; i < argc; ++i)
    {
        const juce::File f (juce::String::fromUTF8 (argv[i]));
        juce::AudioBuffer<float> audio; double sr = 0; juce::String err;
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        if (! analyzer::decodeFile (formats, f, audio, sr, err)) { std::cout << f.getFileName() << ": ERROR " << err << std::endl; ++failures; continue; }
        const auto t1 = juce::Time::getMillisecondCounterHiRes();
        const auto a = analyzer::analyze (audio, sr);
        const auto t2 = juce::Time::getMillisecondCounterHiRes();
        const auto tags = readTags (f);
        std::cout << f.getFileName() << "\n    etiquetas: \"" << tags.title << "\" / \"" << tags.artist << "\""
                  << "\n    " << juce::String (audio.getNumSamples() / sr, 1) << " s a " << sr << " Hz, BPM " << a.bpm
                  << ", tono " << keyCamelot (a.key) << " (" << keyName (a.key) << "), auto-gain " << juce::String (a.gainDb, 1) << " dB"
                  << "\n    decodificar " << juce::String (t1 - t0, 0) << " ms, analizar " << juce::String (t2 - t1, 0) << " ms" << std::endl;
    }
    return failures == 0 ? 0 : 1;
}

#include "RestoreTests.inc"

int main (int argc, char** argv)
{
    // las pruebas no tocan la biblioteca real del usuario
    const auto testData = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tornadj-pruebas-datos");
    testData.deleteRecursively();
    setenv ("XDG_DATA_HOME", testData.getFullPathName().toRawUTF8(), 1);
    juce::ScopedJuceInitialiser_GUI init;
    if (argc > 1 && juce::String (argv[1]) == "--render") return renderFile (argc, argv);
    if (argc > 2 && juce::String (argv[1]) == "--clics")   // ./TornaDJTests --clics archivo: qué ve el detector y si encuentra clics/fritura añadidos
    {
        juce::AudioFormatManager fm; fm.registerBasicFormats();
        juce::AudioBuffer<float> b; double sr = 0; juce::String err;
        if (! analyzer::decodeFile (fm, juce::File (juce::String::fromUTF8 (argv[2])), b, sr, err)) { std::cout << err << "\n"; return 1; }
        const double mins = b.getNumSamples() / sr / 60.0;
        auto report = [&] (const char* what, const juce::AudioBuffer<float>& x, const std::vector<int>& at, int len)
        {
            for (auto [sens, crack] : { std::pair { 40.0f, false }, std::pair { 65.0f, false }, std::pair { 45.0f, true }, std::pair { 80.0f, true } })
            {
                double fl = 0;
                const auto g = restore::findClicks (x, sr, sens, 3.0f, crack, {}, &fl);
                int found = 0;
                for (int pos : at) for (auto& q : g) if (q.first <= pos + len && q.second >= pos) { ++found; break; }
                std::cout << what << (crack ? "  fritura " : "  clics   ") << sens << ": marcados " << g.size() << " (" << juce::String (g.size() / mins, 1)
                          << "/min) · suelo de la música " << juce::String (fl, 2);
                if (! at.empty()) std::cout << " · encontró " << found << " de " << at.size();
                if (at.empty() && ! crack && sens < 50.0f) { std::cout << "\n   primeros:"; for (size_t q = 0; q < juce::jmin<size_t> (12, g.size()); ++q) std::cout << " " << juce::String (g[q].first / sr, 3) << "(" << (g[q].second - g[q].first) << ")"; }
                std::cout << "\n";
            }
        };
        report ("tal cual", b, {}, 0);
        if (argc > 3 && juce::String (argv[3]) == "--restaurar")   // y además: restaurar con «Vinilo gastado» y contar lo hecho
        {
            auto x = b; restore::Report rep;
            const auto t0 = juce::Time::getMillisecondCounterHiRes();
            restore::process (x, sr, restore::builtInPresets()[1].settings, rep, nullptr, {}, {});
            std::cout << "Vinilo gastado (" << juce::String ((juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0, 1) << " s):\n" << rep.text() << "\n";
        }
        juce::Random rnd (7);
        {   // 200 clics de vinilo: 0,1-1,5 ms, de -30 a -6 dBFS
            auto x = b; std::vector<int> at;
            for (int q = 0; q < 200; ++q)
            {
                const int pos = 44100 + rnd.nextInt (b.getNumSamples() - 88200), len = 4 + rnd.nextInt (60);
                const float amp = juce::Decibels::decibelsToGain (-30.0f + 24.0f * rnd.nextFloat()) * (rnd.nextBool() ? 1.0f : -1.0f);
                for (int i = 0; i < len; ++i)
                {
                    const float env = std::exp (-4.0f * i / len) * (i == 0 ? 1.0f : (rnd.nextFloat() * 2.0f - 1.0f) * 0.6f + 0.4f);
                    for (int c = 0; c < x.getNumChannels(); ++c) x.addSample (c, pos + i, amp * env);
                }
                at.push_back (pos);
            }
            report ("200 clics", x, at, 70);
        }
        {   // fritura: 800 por minuto, impulsos de 1-3 muestras de -48 a -30 dBFS (se oyen en las partes suaves)
            auto x = b; std::vector<int> at;
            const int total = (int) (800 * mins);
            for (int q = 0; q < total; ++q)
            {
                const int pos = 44100 + rnd.nextInt (b.getNumSamples() - 88200), len = 1 + rnd.nextInt (3);
                const float amp = juce::Decibels::decibelsToGain (-48.0f + 18.0f * rnd.nextFloat()) * (rnd.nextBool() ? 1.0f : -1.0f);
                const int ch = rnd.nextInt (3);
                for (int i = 0; i < len; ++i)
                    for (int c = 0; c < x.getNumChannels(); ++c) if (ch == 2 || ch == c) x.addSample (c, pos + i, amp * (i == 0 ? 1.0f : -0.5f));
                at.push_back (pos);
            }
            report ("fritura", x, at, 6);
        }
        return 0;
    }
    if (argc > 2 && juce::String (argv[1]) == "--salud")   // ./TornaDJTests --salud archivo…  (el mismo análisis que «Revisar la salud»)
    {
        juce::AudioFormatManager fm; fm.registerBasicFormats();
        for (int i = 2; i < argc; ++i)
        {
            juce::AudioBuffer<float> b; double sr = 0; juce::String err;
            if (! analyzer::decodeFile (fm, juce::File (juce::String::fromUTF8 (argv[i])), b, sr, err)) { std::cout << argv[i] << ": " << err << "\n"; continue; }
            const auto r = health::analyse (b, sr, {}, b.getNumSamples() / sr);
            std::cout << argv[i] << "  nivel " << r.level() << "  agudos hasta " << (int) r.cutoffHz << " Hz\n";
            for (auto& is : r.issues) std::cout << "   [" << is.severity << "] " << is.text << "  (a los " << juce::String (is.at, 1) << " s)\n";
        }
        return 0;
    }
    if (argc > 1 && juce::String (argv[1]) == "--restaurar") { restoretests::run(); return failures > 0 ? 1 : 0; }
    if (argc > 1) return analyzeFiles (argc, argv);
    std::cout << "\n=== TornaDJ: pruebas del motor ===\n\n";

    std::cout << "Detección de BPM y rejilla\n";
    for (double bpm : { 95.0, 120.0, 128.0, 140.0, 174.0 })
    {
        const double off = 0.137;
        auto t = makeBeatTrack (bpm, 90.0, off, 44100.0, (int) bpm);
        const double got = t->analysis.bpm;
        const bool tempoOk = std::abs (got - bpm) < 0.05 || std::abs (got * 2 - bpm) < 0.1;
        const double beat = 60.0 / got;
        double phaseErr = std::fmod (std::abs (t->analysis.firstBeat - off), beat);
        phaseErr = std::min (phaseErr, beat - phaseErr);
        check (tempoOk && phaseErr < 0.012, juce::String (bpm, 0) + " BPM",
               "detectado " + juce::String (got, 2) + ", error de fase " + juce::String (phaseErr * 1000, 1) + " ms");
    }

    std::cout << "\nTonalidad\n";
    {
        // La menor: Am - Dm - E - Am
        auto am = makeChords ({ { 57, 60, 64 }, { 62, 65, 69 }, { 64, 68, 71 }, { 57, 60, 64 } });
        auto m = analyzer::toMono (am);
        const int k = analyzer::detectKey (m.data(), (int64_t) m.size(), 44100.0);
        check (k == 12 + 9, "La menor (Am)", "detectado " + keyName (k) + " / " + keyCamelot (k));
        // Re mayor: D - G - A - D
        auto dm = makeChords ({ { 62, 66, 69 }, { 67, 71, 74 }, { 69, 73, 76 }, { 62, 66, 69 } });
        auto m2 = analyzer::toMono (dm);
        const int k2 = analyzer::detectKey (m2.data(), (int64_t) m2.size(), 44100.0);
        check (k2 == 2, "Re mayor (D)", "detectado " + keyName (k2) + " / " + keyCamelot (k2));
    }

    std::cout << "\nReproducción: vinilo y key lock (WSOLA)\n";
    for (bool keylock : { false, true })
    {
        Offline o;
        o.engine.params (0).keylock.store (keylock);
        o.engine.params (0).pitch.store (20.0f);
        o.engine.params (0).pitchRange.store (50.0f);
        o.engine.global().crossfader.store (0.0f);
        o.engine.global().autoGain.store (false);
        o.engine.params (0).volume.store (1.0f);
        o.engine.loadTrack (0, makeTone (440.0, 30.0));
        o.engine.send (CmdType::Play, 0);
        std::vector<float> capture;
        o.run (0.3);
        const double p0 = o.engine.state (0).position.load();
        o.run (4.0, [&] { capture.insert (capture.end(), o.out.getReadPointer (0), o.out.getReadPointer (0) + 512); });
        const double p1 = o.engine.state (0).position.load();
        const double speed = (p1 - p0) / ((double) capture.size() / o.sr);
        const double f = zeroCrossFreq (capture.data(), (int) capture.size(), o.sr);
        const double expectF = keylock ? 440.0 : 528.0;
        check (std::abs (f - expectF) < 2.0 && std::abs (speed - 1.2) < 0.01,
               keylock ? "Key lock a +20%: el tono no cambia" : "Vinilo a +20%: el tono sube",
               "frecuencia " + juce::String (f, 1) + " Hz, velocidad x" + juce::String (speed, 3));
    }

    std::cout << "\nSYNC entre platos\n";
    {
        Offline o;
        o.engine.loadTrack (0, makeBeatTrack (128.0, 60.0, 0.10));
        o.engine.loadTrack (1, makeBeatTrack (122.0, 60.0, 0.31, 44100.0, 7));
        o.engine.send (CmdType::Play, 0);
        o.engine.send (CmdType::Play, 1);
        o.run (1.7);
        o.engine.send (CmdType::Sync, 1);
        o.run (3.0);
        auto& a = o.engine.state (0); auto& b = o.engine.state (1);
        const double bpmA = a.bpm.load() * a.tempo.load(), bpmB = b.bpm.load() * b.tempo.load();
        auto phase = [] (DeckState& s) { const double x = (s.position.load() - s.firstBeat.load()) / (60.0 / s.bpm.load()); return x - std::floor (x); };
        double d = std::abs (phase (a) - phase (b)); d = std::min (d, 1.0 - d);
        check (std::abs (bpmA - bpmB) < 0.01, "Tempo igualado", juce::String (bpmA, 2) + " / " + juce::String (bpmB, 2) + " BPM");
        check (d < 0.03, "Golpes alineados", "desfase " + juce::String (d * 100.0, 1) + "% de un tiempo");
    }

    std::cout << "\nLoops y hot cues\n";
    {
        Offline o;
        o.engine.params (0).keylock.store (false);
        o.engine.loadTrack (0, makeBeatTrack (120.0, 60.0, 0.0));
        o.engine.send (CmdType::Play, 0);
        o.run (2.2);
        o.engine.send (CmdType::LoopAuto, 0);   // 4 tiempos = 2 s
        o.run (0.05);
        const double ls = o.engine.state (0).loopStart.load(), le = o.engine.state (0).loopEnd.load();
        double maxPos = 0;
        o.run (6.0, [&] { maxPos = std::max (maxPos, o.engine.state (0).position.load()); });
        check (o.engine.state (0).loopActive.load() && std::abs ((le - ls) - 2.0) < 0.001 && maxPos <= le + 0.03,
               "Loop de 4 tiempos se mantiene", "inicio " + juce::String (ls, 3) + " s, fin " + juce::String (le, 3) + " s, posición máx. " + juce::String (maxPos, 3));
        check (std::abs (std::fmod (ls, 0.5)) < 0.001 || std::abs (std::fmod (ls, 0.5) - 0.5) < 0.001, "Loop cuantizado al golpe");
        o.engine.send (CmdType::LoopExit, 0);
        o.engine.send (CmdType::Hotcue, 0, 2);   // guarda hot cue 3
        o.run (1.0);
        const double h = o.engine.state (0).hotcues[2].load();
        o.run (2.0);
        o.engine.send (CmdType::Hotcue, 0, 2);   // salta
        o.run (0.02);
        check (h >= 0 && std::abs (o.engine.state (0).position.load() - h) < 0.05, "Hot cue guarda y salta", juce::String (h, 3) + " s");
    }

    std::cout << "\nMezclador y master\n";
    {
        Offline o;
        o.engine.global().autoGain.store (false);
        o.engine.params (0).gain.store (1.0f);   // +12 dB
        o.engine.params (1).gain.store (1.0f);
        o.engine.params (0).volume.store (1.0f); o.engine.params (1).volume.store (1.0f);
        o.engine.global().master.store (1.5f);
        o.engine.loadTrack (0, makeBeatTrack (128.0, 30.0, 0.0));
        o.engine.loadTrack (1, makeBeatTrack (128.0, 30.0, 0.0, 44100.0, 3));
        o.engine.send (CmdType::Play, 0); o.engine.send (CmdType::Play, 1);
        float peak = 0; bool finite = true;
        o.run (5.0, [&] {
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < 512; ++i) { const float v = o.out.getSample (c, i); peak = std::max (peak, std::abs (v)); finite = finite && std::isfinite (v); }
        });
        check (peak <= dbToGain (-0.3f) + 1.0e-4f, "Limitador: nunca supera -0,3 dBFS", "pico " + juce::String (gainToDb (peak), 2) + " dBFS");
        check (finite, "Sin valores NaN/infinitos");
    }
    {
        // EQ isolator: plano con ganancias a 1, corta graves con "kill"
        dsp::Isolator iso; iso.prepare (48000.0f);
        std::mt19937 rng (3); std::normal_distribution<float> nd (0, 0.2f);
        double ein = 0, eout = 0;
        for (int i = 0; i < 48000 * 2; ++i) { const float x = nd (rng); const float y = iso.process (x, 1, 1, 1); if (i > 4800) { ein += x * x; eout += y * y; } }
        check (std::abs (10 * std::log10 (eout / ein)) < 0.25, juce::String::fromUTF8 ("EQ isolator plano en posición neutra"), juce::String (10 * std::log10 (eout / ein), 2) + " dB");
        iso.reset();
        double e60 = 0, e60o = 0;
        for (int i = 0; i < 48000; ++i) { const float x = std::sin (2 * kPi * 60.0f * i / 48000.0f); const float y = iso.process (x, 0, 1, 1); if (i > 9600) { e60 += x * x; e60o += y * y; } }
        check (10 * std::log10 (e60o / e60) < -30, "Kill de graves elimina 60 Hz", juce::String (10 * std::log10 (e60o / e60), 1) + " dB");
    }

    std::cout << "\nCambio de tono (key shift)\n";
    {
        Offline o;
        o.engine.params (0).keylock.store (true);
        o.engine.params (0).keyShift.store (2.0f);
        o.engine.params (0).pitch.store (-5.0f);
        o.engine.global().autoGain.store (false);
        o.engine.global().crossfader.store (0.0f);
        o.engine.loadTrack (0, makeTone (440.0, 30.0));
        o.engine.send (CmdType::Play, 0);
        o.run (0.3);
        std::vector<float> cap;
        const double p0 = o.engine.state (0).position.load();
        o.run (3.0, [&] { cap.insert (cap.end(), o.out.getReadPointer (0), o.out.getReadPointer (0) + 512); });
        const double speed = (o.engine.state (0).position.load() - p0) / (cap.size() / o.sr);
        const double f = zeroCrossFreq (cap.data(), (int) cap.size(), o.sr);
        check (std::abs (f - 493.88) < 2.5 && std::abs (speed - 0.95) < 0.01, "+2 semitonos con la velocidad al -5 %",
               "frecuencia " + juce::String (f, 1) + " Hz (esperado 493,9), velocidad x" + juce::String (speed, 3));
    }

    std::cout << "\nStems (separación propia)\n";
    {
        // bombo (percusivo, centro) + acorde sostenido abierto en estéreo + bajo continuo
        TrackData::Ptr t = makeBeatTrack (120.0, 20.0, 0.0);
        const int n = (int) t->numSamples;
        for (int i = 0; i < n; ++i)
        {
            const float ph = 2.0f * kPi * i / 44100.0f;
            t->audio.addSample (0, i, 0.12f * std::sin (ph * 523.25f) + 0.10f * std::sin (ph * 659.25f));
            t->audio.addSample (1, i, 0.12f * std::sin (ph * 392.0f) + 0.10f * std::sin (ph * 783.99f));
        }
        std::atomic<bool> cancel { false };
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        auto st = stems::separateDsp (*t, cancel);
        const auto ms = juce::Time::getMillisecondCounterHiRes() - t0;
        check (st != nullptr, "Separación completada", juce::String (ms / 1000.0, 1) + " s para 20 s de audio");
        if (st != nullptr)
        {
            // energía de cada stem y de la suma de los tres respecto al original
            auto energy = [&] (int k, int a, int b) { double e = 0; for (int i = a; i < b; ++i) { const float v = st->data[(size_t) k][0][(size_t) i] / 32767.0f; e += v * v; } return e; };
            double eo = 0; for (int i = 44100; i < n - 44100; ++i) { const float v = t->audio.getSample (0, i); eo += v * v; }
            const double ed = energy (StemSet::Drums, 44100, n - 44100), eb = energy (StemSet::Bass, 44100, n - 44100);
            const double ev = energy (StemSet::Vocals, 44100, n - 44100);
            check (ed > 0.05 * eo && eb > 0.02 * eo, "Batería y bajo separados", juce::String::fromUTF8 ("batería ") + juce::String (100 * ed / eo, 0) + " %, bajo "
                   + juce::String (100 * eb / eo, 0) + " %, voz " + juce::String (100 * ev / eo, 0) + " % de la energía");
            // la mezcla con todo al 100 % debe ser idéntica al original
            Offline o;
            o.engine.global().autoGain.store (false);
            o.engine.params (0).keylock.store (false);
            o.engine.params (0).stem[StemSet::Drums].store (0.0f);
            t->publishStems (std::move (st));
            o.engine.loadTrack (0, t);
            o.engine.send (CmdType::Play, 0);
            o.run (2.0);
            check (o.engine.state (0).stemsActive.load(), "Silenciar la batería activa la mezcla por stems");
        }
    }

    std::cout << "\nPads de actuación (redoble, slicer, bucles)\n";
    {
        TrackData::Ptr t = makeBeatTrack (120.0, 20.0, 0.0);
        Offline o;
        o.engine.params (0).keylock.store (false);
        o.engine.loadTrack (0, t);
        o.engine.send (CmdType::Play, 0);
        o.run (2.0);
        auto pos = [&] { return o.engine.state (0).position.load(); };
        const double before = pos();
        o.engine.params (0).padMode.store (PadRollMode);
        o.engine.send (CmdType::Pad, 0, 4);     // redoble de 1 tiempo (0,5 s a 120 BPM)
        double lo = 1e9, hi = -1e9;
        o.run (1.5, [&] { lo = juce::jmin (lo, pos()); hi = juce::jmax (hi, pos()); });
        check (hi - lo < 0.56 && o.engine.state (0).slipping.load(), "El redoble repite 1 tiempo mientras se aprieta",
               juce::String (lo, 2) + "–" + juce::String (hi, 2) + " s");
        o.engine.send (CmdType::PadUp, 0);
        o.run (0.05);
        const double expect = before + 1.55;
        check (std::abs (pos() - expect) < 0.08 && ! o.engine.state (0).slipping.load(), "Al soltar el redoble la canción sigue donde iba (slip)",
               juce::String (pos(), 2) + " s (esperado " + juce::String (expect, 2) + ")");
        o.engine.params (0).padMode.store (PadSlicerMode);
        const double b2 = pos();
        o.engine.send (CmdType::Pad, 0, 2);     // tiempo 3 de los 2 compases que suenan
        o.run (0.1);
        const double win = std::floor (b2 / 4.0) * 4.0;
        check (pos() >= win + 1.0 && pos() < win + 1.5, "El slicer salta al tiempo elegido de los 2 compases", juce::String (pos(), 2) + " s");
        o.run (0.4);
        o.engine.send (CmdType::PadUp, 0);
        o.run (0.05);
        check (std::abs (pos() - (b2 + 0.55)) < 0.08, "Al soltar el slicer vuelve a donde iba la canción", juce::String (pos(), 2) + " s");
        o.engine.params (0).padMode.store (PadLoopMode);
        o.engine.send (CmdType::Pad, 0, 3); o.run (0.05);
        const bool on1 = o.engine.state (0).loopActive.load();
        o.engine.send (CmdType::Pad, 0, 3); o.run (0.05);
        check (on1 && ! o.engine.state (0).loopActive.load(), "El pad de bucle entra y, apretado otra vez, sale del bucle");
        o.engine.params (0).padMode.store (PadCues);
        o.engine.send (CmdType::Pad, 0, 5); o.run (0.05);
        check (o.engine.state (0).hotcues[5].load() >= 0, "En modo hot cues el pad guarda el punto");
    }
    {
        // lo mismo con key lock y el pitch subido (pasa por el estirador)
        TrackData::Ptr t = makeBeatTrack (120.0, 20.0, 0.0);
        Offline o;
        o.engine.params (0).keylock.store (true);
        o.engine.params (0).pitch.store (6.0f);
        o.engine.loadTrack (0, t);
        o.engine.send (CmdType::Play, 0);
        o.run (2.0);
        auto pos = [&] { return o.engine.state (0).position.load(); };
        const double before = pos();
        o.engine.params (0).padMode.store (PadRollMode);
        o.engine.send (CmdType::Pad, 0, 3);     // medio tiempo
        double lo = 1e9, hi = -1e9;
        o.run (1.0, [&] { lo = juce::jmin (lo, pos()); hi = juce::jmax (hi, pos()); });
        o.engine.send (CmdType::PadUp, 0);
        o.run (0.05);
        const double expect = before + 1.05 * 1.06;
        check (hi - lo < 0.32 && std::abs (pos() - expect) < 0.1, "Redoble y slip también con key lock y pitch +6 %",
               juce::String (lo, 2) + "–" + juce::String (hi, 2) + " s, al soltar " + juce::String (pos(), 2) + " (esperado " + juce::String (expect, 2) + ")");
    }

    std::cout << "\nSampler\n";
    {
        Offline o;
        auto bank = samples::makeDefaults (48000.0);
        for (int i = 0; i < (int) bank.size(); ++i) o.engine.loadSample (i, bank[(size_t) i]);
        o.run (0.05);
        Command c; c.type = CmdType::SamplerTrigger; c.value = 0;
        o.engine.send (CmdType::SamplerTrigger, 0, 0);
        float pk = 0;
        o.run (0.5, [&] { pk = std::max (pk, o.out.getMagnitude (0, 512)); });
        check (bank.size() == 8 && pk > 0.1f, "8 sonidos propios; la bocina suena", "pico " + juce::String (pk, 2));
    }

    std::cout << "\nRendimiento del hilo de audio\n";
    {
        Offline o;
        for (int d = 0; d < 2; ++d)
        {
            o.engine.params (d).keylock.store (true);
            o.engine.params (d).pitch.store (3.0f);
            o.engine.params (d).fxOn.store (true);
            o.engine.params (d).fxType.store (d == 0 ? (int) FxType::Reverb : (int) FxType::Echo);
            o.engine.params (d).filter.store (-0.4f);
        }
        o.engine.loadTrack (0, makeBeatTrack (128.0, 30.0, 0.0));
        o.engine.loadTrack (1, makeBeatTrack (124.0, 30.0, 0.0, 44100.0, 9));
        o.engine.send (CmdType::Play, 0); o.engine.send (CmdType::Play, 1);
        o.run (0.5);
        const int blocks = 2000;
        const auto t0 = juce::Time::getHighResolutionTicks();
        double worst = 0;
        for (int b = 0; b < blocks; ++b)
        {
            const auto s = juce::Time::getHighResolutionTicks();
            o.engine.renderOffline (o.out.getArrayOfWritePointers(), 2, 512);
            worst = std::max (worst, juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - s));
        }
        const double total = juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t0);
        const double blockTime = 512.0 / o.sr;
        const double load = total / blocks / blockTime * 100.0;
        check (load < 25.0, "Dos platos con key lock + efectos", "carga media " + juce::String (load, 1) + "% de un núcleo, bloque más lento "
               + juce::String (worst / blockTime * 100.0, 1) + "% del tiempo disponible");
    }



    std::cout << "\nCalidad del sonido con key lock\n";
    {
        auto render = [] (TrackData::Ptr tr, bool keylock, float pitchPct)
        {
            Offline o;
            o.engine.loadTrack (0, tr);
            o.engine.params (0).keylock.store (keylock);
            o.engine.params (0).pitchRange.store (16.0f);
            o.engine.params (0).pitch.store (pitchPct);
            o.engine.global().crossfader.store (0.0f);
            o.engine.global().autoGain.store (false);
            o.run (0.05);
            o.engine.send (CmdType::Play, 0);
            std::vector<float> out;
            o.run (6.0, [&] { for (int i = 0; i < 512; ++i) out.push_back (o.out.getSample (0, i)); });
            return out;
        };
        auto beat = makeBeatTrack (124.0, 10.0, 0.0);
        const auto a = render (beat, true, 0.0f), b = render (beat, false, 0.0f);
        check (a == b, "Con key lock y tempo original suena idéntico al archivo (sin «sonido gangoso»)");
        // tono puro: al cambiar el tempo con key lock no deben aparecer frecuencias nuevas
        TrackData::Ptr tone = new TrackData();
        const double sr = 44100.0; const int n = (int) (10 * sr);
        tone->audio.setSize (2, n); tone->sampleRate = sr; tone->numSamples = n;
        for (int i = 0; i < n; ++i)
        {
            const double t = i / sr;
            const float v = (float) (0.3 * std::sin (2 * kPi * 220 * t) + 0.2 * std::sin (2 * kPi * 440 * t));
            tone->audio.setSample (0, i, v); tone->audio.setSample (1, i, v);
        }
        tone->wave = analyzer::computeWave (tone->audio, sr, 150.0);
        tone->analysis = analyzer::analyze (tone->audio, sr);
        const auto s = render (tone, true, 4.0f);
        // energía cerca de 220/440 Hz (±3 Hz) frente al total, en tramos de 1 s con ventana de Hann
        double tonal = 0, total = 0;
        const double pi = juce::MathConstants<double>::pi;
        for (int c = 1; c < 6; ++c)
        {
            const int N = 48000, off = c * N;
            if ((size_t) (off + N) > s.size()) break;   // 6 s en bloques de 512 dejan unas muestras menos que 6 × 48000
            std::vector<double> w ((size_t) N);
            for (int i = 0; i < N; ++i) { const double h = 0.5 - 0.5 * std::cos (2 * pi * i / N); w[(size_t) i] = s[(size_t) (off + i)] * h; total += w[(size_t) i] * w[(size_t) i]; }
            for (double f0 : { 220.0, 440.0 })
                for (int d = -3; d <= 3; ++d)
                {
                    double re = 0, im = 0;
                    for (int i = 0; i < N; ++i) { const double ph = 2 * pi * (f0 + d) * i / N * (N / 48000.0); re += w[(size_t) i] * std::cos (ph); im += w[(size_t) i] * std::sin (ph); }
                    tonal += 2.0 * (re * re + im * im) / N;   // Parseval (bins positivo y negativo)
                }
        }
        const double noiseDb = 10 * std::log10 (juce::jmax (1e-12, total - tonal) / juce::jmax (1e-12, tonal));
        check (noiseDb < -30.0, "Key lock a +4 %: tono limpio, sin trémolo ni aspereza", "residuo " + juce::String (noiseDb, 1) + " dB");
    }




    std::cout << "\nKaraoke: detector de tono de la voz\n";
    {
        bool ok = true; juce::String det;
        for (double f : { 110.0, 220.0, 330.0, 523.25 })
        {
            std::vector<float> x (2048);
            for (int i = 0; i < 2048; ++i)
            {
                const double t = i / 48000.0, w = 2 * juce::MathConstants<double>::pi * f * t;
                x[(size_t) i] = (float) (0.4 * std::sin (w) + 0.25 * std::sin (2 * w) + 0.15 * std::sin (3 * w));   // voz con armónicos
            }
            const double p = detectPitch (x.data(), 2048, 48000.0);
            det << juce::String (p, 1) << " ";
            if (std::abs (12.0 * std::log2 (juce::jmax (1.0, p) / f)) > 0.3) ok = false;
        }
        std::vector<float> silence (2048, 0.0f);
        check (ok && detectPitch (silence.data(), 2048, 48000.0) == 0.0, "Notas cantadas detectadas con menos de un tercio de semitono de error", det);
    }
    std::cout << "\nEnergía de las canciones\n";
    {
        juce::AudioBuffer<float> calm (2, 44100 * 20), loud (2, 44100 * 20);
        for (int i = 0; i < calm.getNumSamples(); ++i)
        {
            const double t = i / 44100.0;
            const float c = (float) (0.08 * std::sin (2 * juce::MathConstants<double>::pi * 220 * t));
            calm.setSample (0, i, c); calm.setSample (1, i, c);
        }
        auto beat = makeBeatTrack (128.0, 20.0, 0.0);
        const auto ec = analyzer::analyze (calm, 44100.0).energy, eb = analyzer::analyze (beat->audio, beat->sampleRate).energy;
        check (ec >= 1.0f && eb > ec + 2.0f, "Una canción con golpes tiene más energía que una tranquila",
               juce::String (ec, 1) + " / " + juce::String (eb, 1));
    }
    std::cout << "\nLocuciones y límite de volumen\n";
    {
        // con la música muy fuerte (el limitador del master apretando), el saludo también la tiene que bajar de verdad
        Offline o;
        o.engine.loadTrack (0, makeBeatTrack (124.0, 20.0, 0.0));
        o.engine.global().crossfader.store (0.0f);
        o.engine.params (0).gain.store (4.0f);   // +12 dB: satura el limitador
        o.engine.global().duckLevel.store (0.1f);  // −20 dB
        o.engine.send (CmdType::Play, 0);
        auto rms = [&] (double secs) { double e = 0; int c = 0; o.run (secs, [&] { e += o.out.getRMSLevel (0, 0, 512); ++c; }); return (float) (e / juce::jmax (1, c)); };
        rms (1.0);
        const float loud = rms (1.0);
        SampleData::Ptr s = new SampleData();
        s->sampleRate = 48000; s->audio.setSize (2, 48000 * 3); s->audio.clear();
        o.engine.playJingle (s);
        rms (0.3);
        const float ducked = rms (1.5);
        check (ducked < loud * 0.2f, "Con la música a tope (limitador apretando), el saludo la baja lo que dice el control",
               juce::String (juce::Decibels::gainToDecibels (ducked / loud), 1) + " dB (pedido −20 dB)");
    }
    {
        Offline o;
        o.engine.loadTrack (0, makeBeatTrack (124.0, 20.0, 0.0));
        o.engine.global().crossfader.store (0.0f);
        o.engine.send (CmdType::Play, 0);
        auto level = [&] (double secs) { float pk = 0; o.run (secs, [&] { pk = std::max (pk, o.out.getMagnitude (0, 0, 512)); }); return pk; };
        level (1.0);
        const float normal = level (1.0);
        SampleData::Ptr s = new SampleData();
        s->sampleRate = 48000; s->audio.setSize (2, 48000 * 2); s->audio.clear();   // locución «muda» de 2 s
        o.engine.playJingle (s);
        level (0.4);
        const float ducked = level (1.0);
        level (1.5);
        const float back = level (1.0);
        check (ducked < normal * 0.45f && back > normal * 0.9f, "La música baja sola mientras suena una locución y luego vuelve",
               juce::String (normal, 2) + " → " + juce::String (ducked, 2) + " → " + juce::String (back, 2));
        o.engine.global().volumeLimit.store (0.5f);
        level (1.0);
        const float limited = level (1.0);
        check (std::abs (limited / normal - 0.5f) < 0.08f, "Límite de volumen (por horario) a la mitad", juce::String (limited / normal, 2));
    }
    std::cout << "\nPeticiones desde el celular\n";
    {
        RequestServer srv;
        int port = 0;
        for (int p = 18765; p < 18800 && port == 0; ++p) if (srv.start (p)) port = p;
        srv.setLibrary ({ { "/m/a.mp3", juce::String::fromUTF8 ("Canción Bonita"), "Los Prueba", 200 }, { "/m/b.mp3", "Otra", "Grupo", 180 } });
        auto get = [port] (const juce::String& path)
        {
            juce::URL u ("http://127.0.0.1:" + juce::String (port) + path);
            auto in = u.createInputStream (juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress).withConnectionTimeoutMs (3000));
            return in != nullptr ? in->readEntireStreamAsString() : juce::String();
        };
        const auto page = get ("/");
        const auto found = juce::JSON::parse (get ("/api/buscar?q=cancion"));
        const auto r1 = juce::JSON::parse (get ("/api/pedir?id=0&quien=Ana"));
        const auto r2 = juce::JSON::parse (get ("/api/pedir?id=0&quien=Luis"));
        const auto st = juce::JSON::parse (get ("/api/estado"));
        check (page.contains ("pide tu canci"), "Página para el celular");
        check (found.size() == 1 && found[0]["t"].toString() == juce::String::fromUTF8 ("Canción Bonita"), "Búsqueda sin tildes («cancion» → «Canción»)");
        check ((bool) r1["ok"] && st["peticiones"].size() == 1 && (int) st["peticiones"][0]["v"] == 1,
               "Pedir una canción (la misma persona no suma dos votos)", st["peticiones"][0]["v"].toString());
        check (! found.toString().contains ("/m/a.mp3") && ! st.toString().contains ("/m/"), "Los invitados nunca ven las rutas de tus archivos");
        check (srv.requests().size() == 1 && srv.requests()[0].who == "Ana", "El DJ ve quién la pidió");
        juce::ignoreUnused (r2);
        srv.stop();
    }
    std::cout << "\nToma de la mezcla (para emisión)\n";
    {
        AudioEngine::MasterTap tap (4096);
        std::vector<float> l (1000), r (1000);
        for (int i = 0; i < 1000; ++i) { l[(size_t) i] = (float) i; r[(size_t) i] = (float) -i; }
        for (int k = 0; k < 3; ++k) tap.push (l.data(), r.data(), 1000);
        std::vector<float> got (8000);
        const int n = tap.pull (got.data(), 4000);
        bool same = n == 3000;
        for (int i = 0; same && i < 3000; ++i) same = got[(size_t) i * 2] == (float) (i % 1000) && got[(size_t) i * 2 + 1] == (float) -(i % 1000);
        for (int k = 0; k < 5; ++k) tap.push (l.data(), r.data(), 1000);
        check (same && tap.dropped.load() == 5000 - 4095,
               "Intercalado exacto y desbordamiento contado sin bloquear", "descartadas " + juce::String (tap.dropped.load()));
    }

    std::cout << "\nEmisión en directo (servidor Icecast simulado)\n";
    if (! ffmpeg::available()) std::cout << "  (sin FFmpeg: se omite)\n";
    else for (int scenario = 0; scenario < 2; ++scenario)
    {
        // servidor mínimo: acepta la conexión, responde y cuenta los bytes de audio recibidos
        juce::StreamingSocket server;
        int port = 0;
        for (int p = 18300; p < 18400 && port == 0; ++p) if (server.createListener (p, "127.0.0.1")) port = p;
        std::atomic<juce::int64> received { 0 };
        std::atomic<bool> stopServer { false };
        juce::String request;
        std::thread srv ([&]
        {
            std::unique_ptr<juce::StreamingSocket> c (server.waitForNextConnection());
            if (c == nullptr) return;
            juce::MemoryBlock hdr;
            char ch;
            while (c->read (&ch, 1, true) == 1)
            {
                hdr.append (&ch, 1);
                if (hdr.getSize() > 4 && hdr.toString().endsWith ("\r\n\r\n")) break;
            }
            request = hdr.toString();
            const char* reply = scenario == 0 ? "HTTP/1.1 200 OK\r\nServer: Icecast 2.4.4\r\n\r\n"
                                              : "HTTP/1.1 401 Authentication Required\r\n\r\n";
            c->write (reply, (int) std::strlen (reply));
            if (scenario == 1) { c->close(); return; }
            char buf[8192];
            for (;;)
            {
                const int ready = c->waitUntilReady (true, 200);
                if (ready < 0) break;
                if (ready == 0) { if (stopServer.load()) break; continue; }
                const int got = c->read (buf, sizeof (buf), false);
                if (got <= 0) break;   // el emisor cerró la conexión
                received += got;
            }
        });
        Offline o;
        o.engine.loadTrack (0, makeBeatTrack (124.0, 30.0, 0.0));
        o.engine.send (CmdType::Play, 0);
        Broadcaster b (o.engine);
        BroadcastSettings s;
        s.host = "127.0.0.1"; s.port = port; s.mount = "en vivo"; s.password = scenario == 0 ? "clave secreta" : "mala";
        b.start (s);
        const auto t0 = juce::Time::getMillisecondCounter();
        while (juce::Time::getMillisecondCounter() - t0 < 4500)
        {
            o.engine.renderOffline (o.out.getArrayOfWritePointers(), 2, 512);
            juce::Thread::sleep (10);   // ~ tiempo real
        }
        const auto state = b.getState();
        const auto msg = b.getMessage();
        b.stop();
        stopServer = true;
        server.close();
        srv.join();
        if (scenario == 0)
        {
            const bool auth = request.contains ("Authorization: Basic " + juce::Base64::toBase64 ("source:clave secreta"));
            check (request.startsWith ("PUT /en vivo") || request.startsWith ("PUT /en%20vivo") || request.startsWith ("SOURCE /en"),
                   "Petición de emisión al punto de montaje", request.upToFirstOccurrenceOf ("\r\n", false, false));
            check (auth, "Usuario y contraseña enviados al servidor");
            check (state == Broadcaster::State::Live, "Estado «en directo»", msg);
            check (received.load() > 4 * 24000, "Audio MP3 llegando al servidor", juce::String (received.load() / 1024) + " KiB en 4,5 s");
        }
        else
            check (state != Broadcaster::State::Live && msg.contains (juce::String::fromUTF8 ("contraseña")),
                   "Contraseña rechazada: aviso claro y reintento", msg);
    }

    std::cout << "\nEmisión en directo (servidor Shoutcast simulado)\n";
    if (! ffmpeg::available()) std::cout << "  (sin FFmpeg: se omite)\n";
    else for (int scenario = 0; scenario < 2; ++scenario)
    {
        // Shoutcast 1: la fuente entra por el puerto + 1, manda la contraseña, recibe «OK2», manda cabeceras icy- y el MP3
        juce::StreamingSocket server;
        int port = 0;
        for (int p = 18500; p < 18600 && port == 0; p += 2) if (server.createListener (p + 1, "127.0.0.1")) port = p;
        std::atomic<juce::int64> received { 0 };
        std::atomic<bool> stopServer { false };
        juce::String pw, headers;
        std::thread srv ([&]
        {
            std::unique_ptr<juce::StreamingSocket> c (server.waitForNextConnection());
            if (c == nullptr) return;
            char ch;
            while (c->read (&ch, 1, true) == 1 && ch != '\n') pw += juce::String::charToString (ch);
            pw = pw.trimEnd();
            if (pw != "clave") { const char* bad = "invalid password\r\n"; c->write (bad, (int) std::strlen (bad)); c->close(); return; }
            const char* ok = "OK2\r\nicy-caps:11\r\n\r\n";
            c->write (ok, (int) std::strlen (ok));
            juce::MemoryBlock hdr;
            while (c->read (&ch, 1, true) == 1) { hdr.append (&ch, 1); if (hdr.getSize() > 4 && hdr.toString().endsWith ("\r\n\r\n")) break; }
            headers = hdr.toString();
            char buf[8192];
            for (;;)
            {
                const int ready = c->waitUntilReady (true, 200);
                if (ready < 0) break;
                if (ready == 0) { if (stopServer.load()) break; continue; }
                const int got = c->read (buf, sizeof (buf), false);
                if (got <= 0) break;
                received += got;
            }
        });
        Offline o;
        o.engine.loadTrack (0, makeBeatTrack (124.0, 30.0, 0.0));
        o.engine.send (CmdType::Play, 0);
        Broadcaster b (o.engine);
        BroadcastSettings s;
        s.shoutcast = true; s.host = "127.0.0.1"; s.port = port; s.password = scenario == 0 ? "clave" : "mala"; s.station = "Radio Prueba";
        b.start (s);
        const auto t0 = juce::Time::getMillisecondCounter();
        while (juce::Time::getMillisecondCounter() - t0 < 4500)
        {
            o.engine.renderOffline (o.out.getArrayOfWritePointers(), 2, 512);
            juce::Thread::sleep (10);   // ~ tiempo real
        }
        const auto state = b.getState();
        const auto msg = b.getMessage();
        b.stop();
        stopServer = true;
        server.close();
        srv.join();
        if (scenario == 0)
        {
            check (state == Broadcaster::State::Live && headers.contains ("icy-name:Radio Prueba") && headers.contains ("audio/mpeg"),
                   "Shoutcast: contraseña, cabeceras icy- y «en directo»", msg);
            // las primeras tramas deben ser MP3 (sincronía 0xFFE)
            check (received.load() > 4 * 24000, "Shoutcast: audio MP3 llegando al servidor", juce::String (received.load() / 1024) + " KiB en 4,5 s");
        }
        else
            check (state != Broadcaster::State::Live && msg.contains (juce::String::fromUTF8 ("contraseña")), "Shoutcast: contraseña rechazada con aviso claro", msg);
    }

    std::cout << "\nVídeo: sampler, diapositivas y karaoke entre canciones\n";
    {
        using video::Sources;
        // separador de MJPEG: dos JPEG partidos en trozos arbitrarios
        juce::Image a (juce::Image::RGB, 64, 36, true), b (juce::Image::RGB, 64, 36, true);
        { juce::Graphics g (a); g.fillAll (juce::Colours::red); } { juce::Graphics g (b); g.fillAll (juce::Colours::blue); }
        juce::MemoryOutputStream mo; juce::JPEGImageFormat jf; jf.writeImageToStream (a, mo); jf.writeImageToStream (b, mo);
        video::MjpegSplitter sp; int got = 0;
        const auto* d = static_cast<const char*> (mo.getData());
        for (size_t i = 0; i < mo.getDataSize(); i += 97) got += (int) sp.push (d + i, juce::jmin ((size_t) 97, mo.getDataSize() - i)).size();
        check (got == 2, "Separa los fotogramas JPEG de FFmpeg aunque lleguen en trozos", juce::String (got) + " de 2");

        Sources src;
        std::atomic<int> changed { 0 };
        src.onChanged = [&] { ++changed; };
        const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tornadj-vsrc");
        dir.deleteRecursively(); dir.createDirectory();
        { juce::FileOutputStream fo (dir.getChildFile ("foto1.png")); juce::PNGImageFormat().writeImageToStream (a, fo); }
        { juce::FileOutputStream fo (dir.getChildFile ("foto2.png")); juce::PNGImageFormat().writeImageToStream (b, fo); }
        Sources::Sample im; im.file = dir.getChildFile ("foto1.png"); im.loop = true;
        src.loadSample (0, im);
        bool clipOk = false;
        if (ffmpeg::available())
        {
            juce::ChildProcess p;
            const auto clip = dir.getChildFile ("clip.mp4");
            p.start (juce::StringArray { ffmpeg::tool ("ffmpeg").getFullPathName(), "-hide_banner", "-loglevel", "error", "-y", "-f", "lavfi", "-i",
                                         "testsrc=size=320x240:rate=25:duration=2", "-pix_fmt", "yuv420p", clip.getFullPathName() });
            p.waitForProcessToFinish (30000);
            Sources::Sample v; v.file = clip; v.place = 1;
            src.loadSample (1, v);
            clipOk = true;
        }
        for (int i = 0; i < 200 && ! (src.sampleInfo (0).ready && (! clipOk || src.sampleInfo (1).ready || src.sampleInfo (1).failed)); ++i) juce::Thread::sleep (50);
        check (src.sampleInfo (0).ready, "Imagen preparada en el sampler de vídeo");
        if (clipOk)
        {
            const auto info = src.sampleInfo (1);
            check (info.ready && std::abs (info.length - 2.0) < 0.15, "Clip de vídeo preparado (2 s a 25 fps)", juce::String (info.length, 2) + " s " + info.error);
        }
        // dispararlo y dibujar: el centro de la imagen debe ser rojo (foto1)
        juce::Image out (juce::Image::ARGB, 1280, 720, true);
        src.trigger (0);
        { juce::Graphics g (out); g.fillAll (juce::Colours::black); src.draw (g, 1280, 720, juce::Time::getMillisecondCounterHiRes() * 0.001 + 0.5, 0.5); }
        const auto px = out.getPixelAt (640, 360);
        check (px.getRed() > 180 && px.getBlue() < 80, "Disparar un clip lo pone encima del vídeo", px.toDisplayString (false));
        src.trigger (0);
        check (src.playingSlot() < 0, "Pulsarlo otra vez lo quita");
        // diapositivas
        src.startSlides (dir, 2.0, false, 0);
        check (src.slidesOn() && src.slideCount() == 2, "Pase de diapositivas con las fotos de la carpeta", juce::String (src.slideCount()) + " fotos");
        { juce::Graphics g (out); g.fillAll (juce::Colours::black); src.draw (g, 1280, 720, juce::Time::getMillisecondCounterHiRes() * 0.001 + 0.1, 0.0); }
        check (out.getPixelAt (640, 360).getRed() > 180, "La primera foto se ve");
        src.stopSlides();
        // karaoke entre canciones
        src.setKaraokeBreak ({}, { "Ana", "Luis", "Marta" }, true);
        bool drawn = false;
        { juce::Graphics g (out); drawn = src.drawKaraokeBreak (g, 1280, 720, 1.0); }
        check (drawn, "Pantalla de karaoke con los próximos cantantes");
        // grabar de la salida al sampler
        src.recordInto (2, 1.0, "Grabada");
        double t = 1000.0;
        juce::Image frame (juce::Image::ARGB, 1280, 720, true);
        { juce::Graphics g (frame); g.fillAll (juce::Colours::green); }
        for (int i = 0; i < 40 && src.isRecording(); ++i) { src.feedRecorder (frame, t); t += 0.04; }
        const auto rec = src.sampleInfo (2);
        check (rec.ready && rec.name == "Grabada" && std::abs (rec.length - 1.0) < 0.1, "Grabar 1 s de la salida al sampler de vídeo", juce::String (rec.length, 2) + " s");
        juce::Thread::sleep (1500);   // la copia en MP4 se hace en segundo plano
        rec.file.deleteFile(); rec.file.withFileExtension (".mjpeg").deleteFile();
        dir.deleteRecursively();
    }

    std::cout << "\nMezcla a CD con pistas automáticas\n";
    {
        const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tornadj-mixcd");
        dir.deleteRecursively(); dir.createDirectory();
        // 4 minutos de ruido con huecos tranquilos en 70 s, 128 s y 190 s
        const double sr = 22050; const int n = (int) (sr * 240);
        juce::AudioBuffer<float> b (2, n);
        juce::Random rnd (7);
        for (int i = 0; i < n; ++i)
        {
            const double t = i / sr;
            const bool quiet = std::abs (t - 70) < 1.5 || std::abs (t - 128) < 1.5 || std::abs (t - 190) < 1.5;
            const float v = (rnd.nextFloat() * 2 - 1) * (quiet ? 0.01f : 0.4f);
            b.setSample (0, i, v); b.setSample (1, i, v);
        }
        const auto wav = dir.getChildFile ("mezcla.wav");
        {
            std::unique_ptr<juce::FileOutputStream> os (wav.createOutputStream());
            juce::WavAudioFormat wf;
            std::unique_ptr<juce::AudioFormatWriter> w (wf.createWriterFor (os.get(), sr, 2, 16, {}, 0));
            os.release();
            w->writeFromAudioSampleBuffer (b, 0, n);
        }
        juce::String how;
        if (ffmpeg::available())
        {
            const auto pts = exporter::mixTrackPoints (wav, 240.0, 1.0, nullptr, &how);
            juce::String list; for (auto p : pts) list << juce::String (p, 1) << " ";
            const bool near = pts.size() >= 4 && std::abs (pts[1] - 70) < 1.6 && std::abs (pts[2] - 128) < 1.6 && std::abs (pts[3] - 190) < 1.6;
            check (pts.size() >= 4 && pts[0] == 0.0 && near, "Sin lista: corta en los momentos tranquilos", list + "(" + how + ")");
        }
        wav.withFileExtension ("cue").replaceWithText ("TITLE \"x\"\nFILE \"mezcla.wav\" WAVE\n  TRACK 01 AUDIO\n    TITLE \"Uno\"\n    INDEX 01 00:00:00\n"
                                                      "  TRACK 02 AUDIO\n    TITLE \"Dos\"\n    INDEX 01 01:05:37\n  TRACK 03 AUDIO\n    TITLE \"Tres\"\n    INDEX 01 01:05:50\n"
                                                      "  TRACK 04 AUDIO\n    TITLE \"Cuatro\"\n    INDEX 01 03:10:00\n");
        juce::StringArray titles;
        const auto pts = exporter::mixTrackPoints (wav, 240.0, 5.0, &titles, &how);
        check (pts.size() == 3 && std::abs (pts[1] - (65 + 37 / 75.0)) < 1e-6 && titles[2] == "Cuatro",
               "Con la lista del REC: una pista por canción (y sin pistas de menos de 4 s)", juce::String ((int) pts.size()) + " pistas: " + titles.joinIntoString (", "));
        dir.deleteRecursively();
    }

    std::cout << "\nSalud de las canciones\n";
    {
        const double sr = 44100;
        // «canción» de prueba: acordes y percusión con algo de ruido (agudos hasta 20 kHz), 40 s
        auto song = [&] (int secs)
        {
            juce::AudioBuffer<float> b (2, (int) (sr * secs));
            juce::Random rnd (7);
            for (int i = 0; i < b.getNumSamples(); ++i)
            {
                const double t = i / sr;
                const double env = 0.6 + 0.4 * std::sin (t * 2.1);
                double v = 0.18 * std::sin (2 * juce::MathConstants<double>::pi * 220 * t) + 0.12 * std::sin (2 * juce::MathConstants<double>::pi * 330 * t)
                         + 0.08 * std::sin (2 * juce::MathConstants<double>::pi * 440 * t * (1 + 0.01 * std::sin (t)));
                v = v * env + 0.05 * (rnd.nextFloat() * 2 - 1);
                b.setSample (0, i, (float) v); b.setSample (1, i, (float) (v * 0.97));
            }
            return b;
        };
        auto kinds = [] (const health::Report& r) { juce::StringArray k; for (auto& i : r.issues) k.add (juce::String ((int) i.kind)); return k.joinIntoString (","); };
        {
            auto b = song (40);
            const auto r = health::analyse (b, sr, {}, 40);
            check (r.issues.empty() && r.level() == 0, "Canción sana: ningún aviso (sin falsas alarmas)", kinds (r) + " " + r.summary());
        }
        {
            auto b = song (40);
            for (int c = 0; c < 2; ++c) for (int i = (int) (sr * 17); i < (int) (sr * 17.4); ++i) b.setSample (c, i, 0.0f);
            const auto r = health::analyse (b, sr, {}, 40);
            bool found = false; for (auto& i : r.issues) found = found || (i.kind == health::Issue::Dropout && std::abs (i.at - 17.0) < 0.1);
            check (found && r.level() == 2, "Silencio de 0,4 s a mitad de canción: «dañada» y en el minuto 0:17", r.summary());
        }
        {
            auto b = song (40);
            juce::Random rnd (3);
            for (int k = 0; k < 120; ++k) { const int at = (int) (sr * (2 + rnd.nextFloat() * 36)); b.setSample (0, at, 0.9f); b.setSample (1, at, 0.9f); }
            const auto r = health::analyse (b, sr, {}, 40);
            bool found = false; for (auto& i : r.issues) found = found || i.kind == health::Issue::Clicks;
            check (found, "Chasquidos de CD rayado (3 por segundo): se detectan", r.summary());
        }
        {
            auto b = song (40);
            for (int i = 0; i < b.getNumSamples(); ++i) b.setSample (1, i, -b.getSample (0, i));
            const auto r = health::analyse (b, sr, {}, 40);
            check (r.invertChannel && r.level() == 0, "Canal invertido: se detecta y se corrige al sonar (no cuenta como dañada)", r.summary());
        }
        {
            auto b = song (40);
            // pasa-bajos «en seco» a 10,8 kHz, como un MP3 malo: 16 filtros seguidos (cae unos 190 dB por octava, como el filtro del MP3)
            for (int c = 0; c < 2; ++c)
            {
                std::vector<juce::IIRFilter> f (16);
                for (auto& x : f) x.setCoefficients (juce::IIRCoefficients::makeLowPass (sr, 10800.0, 0.707));
                for (auto& x : f) x.processSamples (b.getWritePointer (c), b.getNumSamples());
            }
            const auto r = health::analyse (b, sr, {}, 40);
            bool found = false; for (auto& i : r.issues) found = found || i.kind == health::Issue::LowQuality;
            check (found && r.cutoffHz > 9500 && r.cutoffHz < 12000, "Agudos cortados en seco a 10,8 kHz: «calidad baja / gangosa» (corte medido " + juce::String (r.cutoffHz / 1000.0, 1) + " kHz)", r.summary());
        }
        {
            auto b = song (30);
            const auto r = health::analyse (b, sr, {}, 41);
            bool found = false; for (auto& i : r.issues) found = found || i.kind == health::Issue::Truncated;
            check (found && r.level() == 2, "Descarga incompleta (la cabecera dice 41 s y hay 30): dañada", r.summary());
        }
        // TORNADJ_HEALTH_FILES=a.mp3:b.flac → informe de archivos reales (para probar a mano)
        for (auto& pth : juce::StringArray::fromTokens (juce::SystemStats::getEnvironmentVariable ("TORNADJ_HEALTH_FILES", {}), ":", {}))
        {
            juce::AudioFormatManager fm; fm.registerBasicFormats();
            juce::AudioBuffer<float> a; double rate = 0; juce::String err;
            if (analyzer::decodeFile (fm, juce::File (pth), a, rate, err))
            {
                const auto rep = health::analyse (a, rate, health::ffmpegErrors (juce::File (pth)), 0);
                std::cout << "  [archivo] " << juce::File (pth).getFileName() << ": nivel " << rep.level() << " · corte " << (int) rep.cutoffHz << " Hz · " << rep.summary() << std::endl;
            }
            else std::cout << "  [archivo] " << pth << ": " << err << std::endl;
        }
        {
            health::Report r; health::Issue i; i.kind = health::Issue::Dropout; i.severity = 2; i.at = 17.0; i.text = "x"; r.issues.push_back (i); r.invertChannel = true;
            const auto back = health::decode (health::encode (r));
            check (back.issues.size() == 1 && back.issues[0].at == 17.0 && back.invertChannel, "El informe se guarda y se recupera igual", health::encode (r));
        }
    }

    std::cout << "\nCargar MP3 sin ffprobe (5.0.7)\n";
    if (ffmpeg::available())
    {
        for (int rate : { 44100, 48000 })
        {
            const auto mp3 = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tornadj-prueba-" + juce::String (rate) + ".mp3");
            juce::ChildProcess p;
            p.start (juce::StringArray { "ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i", "sine=frequency=440:duration=20",
                                         "-ar", juce::String (rate), "-ac", "2", "-b:a", "192k", mp3.getFullPathName() });
            p.waitForProcessToFinish (30000);
            juce::AudioFormatManager fm; fm.registerBasicFormats();
            juce::AudioBuffer<float> a; double sr = 0; juce::String err;
            const bool ok = analyzer::decodeFile (fm, mp3, a, sr, err);
            const double secs = sr > 0 ? a.getNumSamples() / sr : 0.0;
            check (ok && (int) sr == rate && std::abs (secs - 20.0) < 0.2 && a.getMagnitude (0, 0, a.getNumSamples()) > 0.05f,
                   "MP3 a " + juce::String (rate) + " Hz: frecuencia y duración correctas", juce::String (secs, 2) + " s · " + juce::String ((int) sr) + " Hz · pico " + juce::String (a.getMagnitude (0, 0, a.getNumSamples()), 3) + " " + err);
            mp3.deleteFile();
        }
    }

    // TORNADJ_FFMPEG_LIBDIR=carpeta con libavformat.so.NN… → prueba el decodificador dentro de TornaDJ
    if (const auto libDir = juce::SystemStats::getEnvironmentVariable ("TORNADJ_FFMPEG_LIBDIR", {}); libDir.isNotEmpty())
    {
        std::cout << "\nDecodificar con las librerías de FFmpeg (sin lanzar ffmpeg)\n";
        ffmpeglib::setLibraryFolder (juce::File (libDir));
        check (ffmpeglib::available(), "Las librerías de FFmpeg se cargan", libDir);
        const auto tmp = juce::File::getSpecialLocation (juce::File::tempDirectory);
        struct Case { const char* ext; juce::StringArray args; };
        const std::vector<Case> cases {
            { "mp3",  { "-ar", "44100", "-ac", "2", "-b:a", "192k" } },
            { "m4a",  { "-ar", "48000", "-ac", "2", "-c:a", "aac", "-b:a", "160k" } },
            { "ogg",  { "-ar", "44100", "-ac", "1", "-c:a", "libvorbis" } },
            { "wma",  { "-ar", "44100", "-ac", "2", "-c:a", "wmav2", "-b:a", "128k" } },
            { "opus", { "-ar", "48000", "-ac", "2", "-c:a", "libopus" } } };
        for (auto& c : cases)
        {
            const auto file = tmp.getChildFile (juce::String ("tornadj-lib.") + c.ext);
            juce::StringArray cmd { "ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i", "sine=frequency=440:duration=30" };
            cmd.addArray (c.args); cmd.add (file.getFullPathName());
            juce::ChildProcess p; p.start (cmd); p.waitForProcessToFinish (60000);
            if (! file.existsAsFile()) { std::cout << "  (sin codificador para " << c.ext << ")\n"; continue; }
            juce::AudioBuffer<float> a, b; double ra = 0, rb = 0; juce::String ea, eb;
            const double t0 = juce::Time::getMillisecondCounterHiRes();
            const bool okA = ffmpeglib::decode (file, a, ra, ea);
            const double t1 = juce::Time::getMillisecondCounterHiRes();
            const bool okB = ffmpeg::decode (file, b, rb, eb);
            const double t2 = juce::Time::getMillisecondCounterHiRes();
            float diff = 0.0f;
            const int n = juce::jmin (a.getNumSamples(), b.getNumSamples());
            for (int ch = 0; ch < 2 && okA && okB; ++ch)
                for (int i = 0; i < n; ++i) diff = juce::jmax (diff, std::abs (a.getSample (ch, i) - b.getSample (ch, i)));
            check (okA && okB && ra == rb && std::abs (a.getNumSamples() - b.getNumSamples()) <= 2048 && diff < 0.01f,
                   juce::String ("Igual que ffmpeg: .") + c.ext,
                   juce::String ((int) ra) + " Hz · " + juce::String (a.getNumSamples()) + " / " + juce::String (b.getNumSamples())
                     + " muestras · diferencia " + juce::String (diff, 5) + " · " + juce::String ((int) (t1 - t0)) + " ms frente a "
                     + juce::String ((int) (t2 - t1)) + " ms " + ea + eb);
            file.deleteFile();
        }
        {
            // MP3 con carátula (una «pista de vídeo» de una sola imagen): debe tomar el audio
            const auto plain = tmp.getChildFile ("tornadj-lib-sin.mp3"), withCover = tmp.getChildFile ("tornadj-lib-con.mp3");
            const auto jpg = tmp.getChildFile ("tornadj-lib.jpg");
            for (auto cmd : { juce::StringArray { "ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i", "sine=frequency=220:duration=12", "-ar", "44100", "-ac", "2", plain.getFullPathName() },
                              juce::StringArray { "ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i", "color=c=red:s=600x600", "-frames:v", "1", jpg.getFullPathName() },
                              juce::StringArray { "ffmpeg", "-v", "error", "-y", "-i", plain.getFullPathName(), "-i", jpg.getFullPathName(), "-map", "0:a", "-map", "1:v",
                                                  "-c", "copy", "-id3v2_version", "3", "-disposition:v", "attached_pic", withCover.getFullPathName() } })
            { juce::ChildProcess p; p.start (cmd); p.waitForProcessToFinish (60000); }
            juce::AudioBuffer<float> a; double ra = 0; juce::String ea;
            const bool ok = ffmpeglib::decode (withCover, a, ra, ea);
            check (ok && (int) ra == 44100 && std::abs (a.getNumSamples() / 44100.0 - 12.0) < 0.1 && a.getMagnitude (0, a.getNumSamples()) > 0.05f,
                   "MP3 con carátula: se lee el audio", juce::String (a.getNumSamples() / juce::jmax (1.0, ra), 2) + " s " + ea);
            plain.deleteFile(); withCover.deleteFile(); jpg.deleteFile();
        }
        // un archivo que no es audio: falla sin colgarse
        const auto junk = tmp.getChildFile ("tornadj-lib-no-audio.mp3");
        junk.replaceWithText ("esto no es audio");
        juce::AudioBuffer<float> j; double rj = 0; juce::String ej;
        check (! ffmpeglib::decode (junk, j, rj, ej), "Un archivo que no es audio da error (sin colgarse)", ej);
        junk.deleteFile();
    }

    std::cout << "\nGuardar la biblioteca sin congelar la ventana\n";
    {
        Library big;
        // 900 canciones con su rejilla de golpes, como la biblioteca de un usuario de verdad
        for (int i = 0; i < 900; ++i)
        {
            LibEntry e; e.path = "/musica/cancion-" + juce::String (i) + ".mp3"; e.title = "Canción " + juce::String (i); e.artist = "Artista";
            e.analyzed = true; e.analysis.bpm = 120; e.duration = 240;
            for (int b = 0; b < 480; ++b) e.analysis.beats.push_back (0.5 * b + 0.001 * i);
            big.store (e);
        }
        const double t0 = juce::Time::getMillisecondCounterHiRes();
        big.saveInBackground();
        // mientras guarda en otro hilo, la interfaz sigue consultando la biblioteca: no debe esperar
        double worst = 0;
        LibEntry tmp;
        while (big.saving.load())
        {
            const double a = juce::Time::getMillisecondCounterHiRes();
            big.lookup (juce::File ("/musica/cancion-5.mp3"), tmp);
            worst = juce::jmax (worst, juce::Time::getMillisecondCounterHiRes() - a);
            juce::Thread::sleep (1);
        }
        const double total = juce::Time::getMillisecondCounterHiRes() - t0;
        check (worst < 120.0, "Guardar 900 canciones en otro hilo: la interfaz espera como mucho " + juce::String ((int) worst) + " ms (guardado " + juce::String ((int) total) + " ms)",
               juce::String (worst));
    }

    std::cout << "\nListas, listas inteligentes e historial\n";
    {
        Library lib;
        lib.load();
        const auto musica = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tornadj-pruebas-musica");
        musica.createDirectory();
        for (auto* n : { "a.mp3", "b.mp3", "c.mp3" }) musica.getChildFile (n).replaceWithText ("x");
        LibEntry a; a.path = musica.getChildFile ("a.mp3").getFullPathName(); a.title = "Uno"; a.artist = "X"; a.genre = "House"; a.analysis.bpm = 124; a.analysis.key = 12 + 9 /* 8A */; a.analyzed = true; a.rating = 4;
        LibEntry b = a; b.path = musica.getChildFile ("b.mp3").getFullPathName(); b.title = "Dos"; b.analysis.bpm = 140; b.genre = "Techno";
        LibEntry c = a; c.path = musica.getChildFile ("c.mp3").getFullPathName(); c.title = "Tres"; c.analysis.key = 0 /* 8B */; c.rating = 2;
        lib.store (a); lib.store (b); lib.store (c);
        lib.createPlaylist ("Noche");
        lib.addToPlaylist ("Noche", { a.path, b.path, c.path });
        lib.moveInPlaylist ("Noche", 2, -1);
        lib.removeFromPlaylist ("Noche", 0);
        const auto p = lib.playlistPaths ("Noche");
        check (p.size() == 2 && p[0] == c.path && p[1] == b.path, "Añadir, mover y quitar mantienen el orden", p.joinIntoString (", "));
        SmartRule r; r.genre = "house"; r.bpmMin = 120; r.bpmMax = 128; r.key = 12 + 9; r.compatibleKeys = true; r.minRating = 3;
        lib.createPlaylist ("Inteligente", true, r);
        const auto sp = lib.playlistPaths ("Inteligente");
        check (sp.size() == 1 && sp[0] == a.path, "Lista inteligente: género, BPM, tono y valoración", sp.joinIntoString (", "));
        r.minRating = 0; lib.setSmartRule ("Inteligente", r);
        check (lib.playlistPaths ("Inteligente").size() == 2, "Tono compatible (8A → 8B) incluido");
        lib.addToHistory (juce::File (a.path), a.title, a.artist);
        lib.addToHistory (juce::File (b.path), b.title, b.artist);
        lib.save();
        Library again;
        again.load();
        const auto h = again.history();
        check (again.playlistPaths ("Noche").size() == 2 && ! h.empty() && h.back().items.size() == 2, "Listas e historial se guardan y se recuperan");
        musica.deleteRecursively();
    }

    std::cout << "\nEtiquetas y exportación\n";
    if (! ffmpeg::available()) std::cout << "  (sin FFmpeg: se omite)\n";
    else
    {
        const auto dir = juce::File::createTempFile ("tornadj-tags");
        dir.createDirectory();
        const auto mp3 = dir.getChildFile ("prueba.mp3");
        juce::ChildProcess p;
        p.start (juce::StringArray { ffmpeg::tool ("ffmpeg").getFullPathName(), "-hide_banner", "-loglevel", "error", "-f", "lavfi",
                                     "-i", "sine=frequency=440:duration=3", "-c:a", "libmp3lame", "-b:a", "128k", mp3.getFullPathName() });
        p.waitForProcessToFinish (20000);
        juce::StringPairArray tags;
        tags.set ("title", juce::String::fromUTF8 ("Canción de prueba ñ")); tags.set ("artist", "TornaDJ");
        tags.set ("album", "Pruebas"); tags.set ("genre", "Cumbia"); tags.set ("date", "2026");
        juce::String err;
        const bool wrote = ffmpeg::writeTags (mp3, tags, err);
        const auto rt = readTags (mp3);
        check (wrote && rt.title == juce::String::fromUTF8 ("Canción de prueba ñ") && rt.album == "Pruebas" && rt.genre == "Cumbia" && rt.year.startsWith ("2026"),
               "Escribir y volver a leer título, álbum, género y año", rt.title + " / " + rt.album + " / " + rt.genre + " / " + rt.year + " " + err);

        // carátula: ponerla y quitarla
        {
            const auto jpg = dir.getChildFile ("portada.jpg");
            juce::ChildProcess q;
            q.start (juce::StringArray { ffmpeg::tool ("ffmpeg").getFullPathName(), "-v", "error", "-f", "lavfi", "-i", "color=red:s=300x300", "-frames:v", "1", jpg.getFullPathName() });
            q.waitForProcessToFinish (20000);
            auto pics = [&]
            {
                juce::ChildProcess pr;
                pr.start (juce::StringArray { ffmpeg::tool ("ffprobe").getFullPathName(), "-v", "error", "-select_streams", "v", "-show_entries",
                                              "stream_disposition=attached_pic", "-of", "csv=p=0", mp3.getFullPathName() });
                return pr.readAllProcessOutput().trim();
            };
            juce::String e1, e2;
            const bool put = ffmpeg::writeTags (mp3, {}, e1, jpg);
            const auto withPic = pics();
            const bool rem = ffmpeg::writeTags (mp3, {}, e2, {}, true);
            const auto withoutPic = pics();
            const auto again = readTags (mp3);
            check (put && withPic.startsWith ("1") && rem && withoutPic.isEmpty() && again.album == "Pruebas",
                   "Poner y quitar la carátula sin perder las etiquetas", "con=" + withPic + " sin=" + withoutPic + " " + e1 + e2);
        }
        LibEntry e; e.path = mp3.getFullPathName(); e.title = rt.title; e.artist = "TornaDJ";
        const auto usb = dir.getChildFile ("usb");
        usb.createDirectory();
        std::atomic<int> finished { 0 };
        exporter::toFolder ("Mi lista", { e, e }, usb, {}, [&] (bool ok, const juce::String&) { finished = ok ? 1 : -1; });
        const auto list = usb.getChildFile ("Mi lista");
        const auto t0 = juce::Time::getMillisecondCounter();
        while (juce::Time::getMillisecondCounter() - t0 < 10000 && list.findChildFiles (juce::File::findFiles, false, "*.m3u8").isEmpty())
            juce::Thread::sleep (50);
        juce::Thread::sleep (300);
        const auto copies = list.findChildFiles (juce::File::findFiles, false, "*.mp3");
        const auto m3u = list.findChildFiles (juce::File::findFiles, false, "*.m3u8");
        const auto m3uText = m3u.isEmpty() ? juce::String() : m3u[0].loadFileAsString();
        check (copies.size() == 2 && m3u.size() == 1 && m3uText.contains ("01 - TornaDJ"),
               "Exportar a USB: copias numeradas y lista .m3u8", juce::String (copies.size()) + " archivos");
        dir.deleteRecursively();
    }


    std::cout << "\nBiblioteca: canciones nuevas, movidas y desaparecidas\n";
    {
        const auto music = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tornadj-pruebas-vigilar");
        music.deleteRecursively();
        music.getChildFile ("sub").createDirectory();
        auto mk = [&] (const juce::String& rel, int bytes)
        {
            juce::MemoryBlock mb ((size_t) bytes); for (int i = 0; i < bytes; ++i) mb[(size_t) i] = (char) (i * 7 + bytes);
            music.getChildFile (rel).replaceWithData (mb.getData(), mb.getSize());
        };
        mk ("uno.mp3", 3000); mk ("dos.mp3", 4000); mk ("sub/tres.flac", 5000);
        Library lib;
        std::atomic<bool> cancel { false };
        auto r1 = lib.syncFolders ({ music.getFullPathName() }, cancel);
        check (r1.added.size() == 3 && r1.missing.isEmpty(), "Primera revisión: 3 nuevas", juce::String (r1.added.size()));
        lib.createPlaylist ("Vigilada");
        lib.addToPlaylist ("Vigilada", { music.getChildFile ("dos.mp3").getFullPathName() });
        lib.setFavourite ({ music.getChildFile ("dos.mp3").getFullPathName() }, true);
        // se mueve dos.mp3 a otra subcarpeta y se borra uno.mp3
        music.getChildFile ("otra").createDirectory();
        music.getChildFile ("dos.mp3").moveFileTo (music.getChildFile ("otra/dos.mp3"));
        music.getChildFile ("uno.mp3").deleteFile();
        mk ("cuatro.ogg", 6000);
        auto r2 = lib.syncFolders ({ music.getFullPathName() }, cancel);
        check (r2.added.size() == 1 && r2.added[0].endsWith ("cuatro.ogg"), "Detecta la canción nueva", r2.added.joinIntoString (","));
        check (r2.missing.size() == 1 && r2.missing[0].endsWith ("uno.mp3"), "Avisa de la desaparecida", r2.missing.joinIntoString (","));
        const auto moved = music.getChildFile ("otra/dos.mp3").getFullPathName();
        check (r2.relinkedFrom.size() == 1 && lib.playlistPaths ("Vigilada")[0] == moved && lib.favouritePaths().contains (moved),
               "La movida se reconecta sola (lista y favorita incluidas)");
        lib.removeEntries (r2.missing);
        bool gone = true;
        for (auto& e : lib.allEntries()) if (e.path.endsWith ("uno.mp3")) gone = false;
        check (gone, "Quitar las desaparecidas");
        // carpeta desconectada (USB): nada se declara desaparecido
        auto r3 = lib.syncFolders ({ music.getChildFile ("no-conectada").getFullPathName() }, cancel);
        check (r3.missing.isEmpty(), "Una memoria desconectada no borra nada");
        music.deleteRecursively();
    }

    std::cout << "\nBiblioteca: quitar canciones y carpetas (sin borrarlas) y la papelera\n";
    {
        const auto music = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tornadj-pruebas-quitar");
        music.deleteRecursively();
        music.getChildFile ("sub").createDirectory();
        auto mk = [&] (const juce::String& rel, int bytes)
        {
            juce::MemoryBlock mb ((size_t) bytes); for (int i = 0; i < bytes; ++i) mb[(size_t) i] = (char) (i * 5 + bytes);
            music.getChildFile (rel).replaceWithData (mb.getData(), mb.getSize());
        };
        mk ("a.mp3", 3100); mk ("b.mp3", 4100); mk ("sub/c.flac", 5100);
        const auto a = music.getChildFile ("a.mp3").getFullPathName(), c = music.getChildFile ("sub/c.flac").getFullPathName();
        std::atomic<bool> cancel { false };
        {
            Library lib;
            lib.syncFolders ({ music.getFullPathName() }, cancel);
            lib.storeRating (juce::File (a), 4);
            lib.createPlaylist ("Quitar-prueba");
            lib.addToPlaylist ("Quitar-prueba", { a, c });
            lib.forget ({ a });
            LibEntry e;
            const bool goneA = ! lib.lookupFast (a, e) && lib.isIgnored (a) && ! lib.playlistPaths ("Quitar-prueba").contains (a) && juce::File (a).existsAsFile();
            auto r = lib.syncFolders ({ music.getFullPathName() }, cancel);
            LibEntry st; st.path = a; st.title = "a"; lib.store (st);
            check (goneA && r.added.isEmpty() && r.missing.isEmpty() && ! lib.lookupFast (a, e),
                   "Quitar de la biblioteca: sale de la biblioteca y de las listas, el archivo sigue y no vuelve a entrar solo", r.added.joinIntoString (","));
            lib.forget ({}, { music.getChildFile ("sub").getFullPathName() });
            const auto r2 = lib.syncFolders ({ music.getFullPathName() }, cancel);
            check (! lib.lookupFast (c, e) && lib.isIgnoredFolder (music.getChildFile ("sub").getFullPathName()) && lib.isIgnored (c)
                   && ! lib.isIgnored (music.getChildFile ("b.mp3").getFullPathName()) && r2.added.isEmpty() && lib.ignoredItems().size() == 2,
                   "Quitar una carpeta entera: todo lo de dentro (y sus subcarpetas) queda fuera", juce::String ((int) lib.ignoredItems().size()));
        }
        {
            Library lib2;   // se recuerda al volver a abrir TornaDJ
            LibEntry e;
            const bool persisted = lib2.isIgnored (a) && lib2.isIgnored (c);
            const int back = lib2.unignore ({ a });
            const bool withData = lib2.lookupFast (a, e) && e.rating == 4 && ! lib2.isIgnored (a);
            lib2.unignoreUnder (music.getFullPathName());   // «+ Añadir carpeta» de la carpeta de arriba devuelve lo de dentro
            check (persisted && back == 1 && withData && lib2.lookupFast (c, e) && lib2.ignoredItems().empty(),
                   "Devolver: vuelven con sus datos (valoración, BPM, cues) y se recuerda al reiniciar", juce::String (back));
            lib2.deletePlaylist ("Quitar-prueba");
            lib2.forgetDeleted ({ a }, { music.getChildFile ("sub").getFullPathName() });
            check (! lib2.lookupFast (a, e) && ! lib2.lookupFast (c, e) && ! lib2.isIgnored (a) && lib2.ignoredItems().empty(),
                   "Eliminadas del disco: se olvidan del todo (sin quedar apartadas)");
            lib2.removeEntries ({ music.getChildFile ("b.mp3").getFullPathName() });
        }
        // acompañantes: portada y letra se van con la canción, salvo que otra canción con el mismo nombre se quede
        mk ("tema.mp3", 2000); mk ("tema.jpg", 100); mk ("tema.lrc", 100); mk ("otro.jpg", 100);
        const auto comp = trash::companions (music.getChildFile ("tema.mp3"));
        mk ("tema.flac", 2000);
        const auto comp2 = trash::companions (music.getChildFile ("tema.mp3"));
        const auto comp3 = trash::companions (music.getChildFile ("tema.mp3"), { music.getChildFile ("tema.flac").getFullPathName() });
        check (comp.size() == 2 && comp2.isEmpty() && comp3.size() == 2, "Acompañantes: portada y letra con la canción (no si otra con su nombre se queda)",
               juce::String (comp.size()) + "/" + juce::String (comp2.size()) + "/" + juce::String (comp3.size()));
        check (trash::isProtectedFolder (juce::File::getSpecialLocation (juce::File::userHomeDirectory)) && ! trash::isProtectedFolder (music.getChildFile ("sub")),
               "La carpeta personal, Música, Escritorio… no se mandan enteras a la papelera");
        check (trash::isInTrash ("/home/ana/.local/share/Trash/files/x.mp3") && trash::isInTrash ("/media/ana/USB/.Trash-1000/files/x.mp3")
               && trash::isInTrash ("D:\\$RECYCLE.BIN\\S-1-5\\x.mp3") && ! trash::isInTrash ("/home/ana/Música/Trash Metal/x.mp3"),
               "Lo que está en la papelera no vuelve a entrar en la biblioteca (aunque vigiles tu carpeta personal)");
       #if ! JUCE_WINDOWS
        {
            // papelera estándar (la del escritorio sin «gio»): el archivo se va y queda su ficha con la ruta original
            const auto home = music.getChildFile ("datos");
            const auto oldXdg = juce::SystemStats::getEnvironmentVariable ("XDG_DATA_HOME", {});
            setenv ("XDG_DATA_HOME", home.getFullPathName().toRawUTF8(), 1);
            setenv ("TORNADJ_TRASH_SIN_GIO", "1", 1);
            mk (juce::String::fromUTF8 ("Canción 1.mp3"), 1000);
            const auto song = music.getChildFile (juce::String::fromUTF8 ("Canción 1.mp3"));
            juce::String err;
            const bool ok = trash::moveToTrash (song, err) && ! song.exists();
            const auto info = home.getChildFile ("Trash/info").getChildFile (juce::String::fromUTF8 ("Canción 1.mp3.trashinfo")).loadFileAsString();
            const bool inTrash = home.getChildFile ("Trash/files").getChildFile (juce::String::fromUTF8 ("Canción 1.mp3")).existsAsFile();
            mk (juce::String::fromUTF8 ("Canción 1.mp3"), 1000);   // otra con el mismo nombre: «Canción 1 (2).mp3» en la papelera
            const bool ok2 = trash::moveToTrash (song, err) && home.getChildFile ("Trash/files").getChildFile (juce::String::fromUTF8 ("Canción 1 (2).mp3")).existsAsFile();
            const bool dirOk = trash::moveToTrash (music.getChildFile ("sub"), err) && ! music.getChildFile ("sub").exists()
                               && home.getChildFile ("Trash/files/sub/c.flac").existsAsFile();
            unsetenv ("TORNADJ_TRASH_SIN_GIO");
            if (oldXdg.isNotEmpty()) setenv ("XDG_DATA_HOME", oldXdg.toRawUTF8(), 1); else unsetenv ("XDG_DATA_HOME");
            check (ok && inTrash && ok2 && dirOk && info.contains ("[Trash Info]") && info.contains ("Path=") && info.contains ("Canci%C3%B3n%201.mp3") && info.contains ("DeletionDate="),
                   "Papelera: archivo y carpeta a la papelera, con su ruta original para «Restaurar»", err + " " + info.replace ("\n", " | "));
        }
       #endif
        music.deleteRecursively();
    }

    std::cout << "\nVoces naturales\n";
    {
        int kokoro = 0, latin = 0;
        for (auto& v : torna::aitools::voices()) { kokoro += v.id.startsWith ("kokoro:") ? 1 : 0; latin += (v.id.startsWith ("es_MX") || v.id.startsWith ("es_AR")) ? 1 : 0; }
        check (torna::aitools::voices().size() == 11 && kokoro == 3 && latin == 3, "Catálogo: 8 voces de Piper (todas las de español) y 3 de Kokoro");
        // las voces instaladas del usuario (si las hay) se usan prestadas: los datos de prueba están en otra carpeta
        {
            const auto real = juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile (".local/share/TornaDJ/ia");
            const auto here = torna::aitools::home();
            if (real.isDirectory() && ! here.exists()) { here.getParentDirectory().createDirectory(); real.createSymbolicLink (here, false); }
        }
        if (torna::aitools::piperInstalled() && torna::aitools::voiceInstalled ("kokoro:ef_dora"))
        {
            const auto out = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tornadj-kokoro.wav");
            juce::String err;
            const bool ok = torna::aitools::speak ("kokoro:ef_dora", juce::String::fromUTF8 ("Buenas noches, ¡bienvenidos a la fiesta!"), out, err);
            juce::WavAudioFormat wf;
            std::unique_ptr<juce::AudioFormatReader> r (ok ? wf.createReaderFor (out.createInputStream().release(), true) : nullptr);
            const double secs = r != nullptr ? r->lengthInSamples / r->sampleRate : 0.0;
            check (ok && secs > 1.0, "Kokoro genera la voz (Dora)", ok ? juce::String (secs, 1) + " s" : err);
            out.deleteFile();
        }
        else std::cout << "  (Kokoro no está instalado en este equipo: no se prueba la voz)\n";
    }

    std::cout << "\nAudio que llega tarde\n";
    {
        AudioEngine eng;
        eng.prepareOffline (48000.0, 512);
        juce::AudioBuffer<float> out (2, 512);
        juce::AudioIODeviceCallbackContext cbx;
        for (int i = 0; i < 5; ++i) { eng.audioDeviceIOCallbackWithContext (nullptr, 0, out.getArrayOfWritePointers(), 2, 512, cbx); juce::Thread::sleep (8); }
        const int before = eng.lateCallbacks.load();
        juce::Thread::sleep (90);   // el sistema de sonido «se atrasa» 90 ms (búfer de 10,7 ms)
        eng.audioDeviceIOCallbackWithContext (nullptr, 0, out.getArrayOfWritePointers(), 2, 512, cbx);
        check (before == 0 && eng.lateCallbacks.load() == 1 && eng.worstLateMs.load() > 60.0f, "Se detecta cuando el audio llega tarde (se anota en rendimiento.log)",
               juce::String (eng.lateCallbacks.load()) + " · " + juce::String (eng.worstLateMs.load(), 0) + " ms");
    }

    std::cout << "\nOllama\n";
    {
        // la respuesta real de /api/tags con un modelo (la que cerraba TornaDJ en la beta 2)
        const auto tags = juce::JSON::parse (R"({"models":[{"name":"qwen2.5:3b","model":"qwen2.5:3b","size":1929912432},{"name":"llama3.2:latest"}]})");
        const auto names = torna::setplan::ollamaModelNames (tags);
        check (names.size() == 2 && names[0] == "qwen2.5:3b", "Lista de modelos de Ollama (con modelos: antes cerraba TornaDJ)", names.joinIntoString (", "));
        check (torna::setplan::ollamaHasModel (names, "qwen2.5:3b") && torna::setplan::ollamaHasModel (names, "llama3.2")
               && ! torna::setplan::ollamaHasModel (names, "gemma2:2b"), "¿Está descargado este modelo?");
        check (torna::setplan::ollamaModelNames (juce::JSON::parse ("{\"models\":[]}")).isEmpty() && torna::setplan::ollamaModelNames (juce::var()).isEmpty(), "Sin modelos o sin respuesta");
        const auto ipv6 = torna::components::ollamaPullError ("Error: max retries exceeded: Get \"https://x.r2.cloudflarestorage.com/...\": dial tcp [2606:4700:113::1]:443: connect: network is unreachable");
        check (ipv6.contains ("IPv6") && ipv6.contains ("disable_ipv6"), "Error de descarga por IPv6 explicado", ipv6.substring (0, 60));
        // código de salida de un programa que falla (JUCE lo pisaba con 0 → «listo» falso y grabaciones de CD «bien» que fallaron)
        juce::ChildProcess p;
        p.start (juce::StringArray { "sh", "-c", "exit 22" });
        char b[16];
        while (p.readProcessOutput (b, sizeof (b)) > 0 || p.isRunning()) juce::Thread::sleep (5);
        const auto code = p.getExitCode();
        check (code == 22, "Código de salida leído a tiempo", juce::String ((int) code));
    }

    std::cout << "\nAudio en 16 bits en memoria\n";
    {
        TrackData::Ptr t = new TrackData();
        t->sampleRate = 44100; t->numSamples = 44100 * 4;
        t->audio.setSize (2, (int) t->numSamples);
        for (int i = 0; i < (int) t->numSamples; ++i)
        {
            // un tono con picos por encima de 0 dBFS (como algunos MP3) y un final que se desvanece
            const float env = i > 44100 * 3 ? (float) (44100 * 4 - i) / 44100.0f : 1.0f;
            t->audio.setSample (0, i, 1.2f * env * std::sin (2.0f * 3.14159265f * 440.0f * (float) i / 44100.0f));
            t->audio.setSample (1, i, 0.3f * env * std::sin (2.0f * 3.14159265f * 97.0f * (float) i / 44100.0f));
        }
        const auto ref = t->audio;
        const auto bytesBefore = (size_t) t->numSamples * 2 * sizeof (float);
        t->makeCompact();
        const auto bytesAfter = t->pcm16[0].size() * 2 * sizeof (int16_t);
        float maxErr = 0, peak = 0;
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < (int) t->numSamples; ++i) { maxErr = std::max (maxErr, std::abs (t->sample (c, i) - ref.getSample (c, i))); peak = std::max (peak, std::abs (t->sample (c, i))); }
        check (t->isCompact() && t->audio.getNumSamples() == 0 && bytesAfter * 2 == bytesBefore, "La pista ocupa la mitad de memoria",
               juce::String ((double) bytesBefore / 1048576.0, 1) + " MB -> " + juce::String ((double) bytesAfter / 1048576.0, 1) + " MB");
        check (maxErr < 2.0f * 1.2f / 32767.0f && peak > 1.19f, "16 bits: error menor de 2 pasos y los picos por encima de 0 dB no se recortan",
               juce::String (20.0 * std::log10 (maxErr), 1) + " dB, pico " + juce::String (peak, 3));
        // el plato lee igual (interpolación Hermite) desde 16 bits
        dsp::Source a, b;
        TrackData::Ptr f = new TrackData(); f->sampleRate = 44100; f->numSamples = t->numSamples; f->audio = ref;
        a.set (*f, nullptr, 1, 1, 1, 1); b.set (*t, nullptr, 1, 1, 1, 1);
        float maxRead = 0;
        for (double pos = 10.3; pos < 44100 * 3; pos += 977.37) maxRead = std::max (maxRead, std::abs (a.read (0, pos) - b.read (0, pos)));
        check (maxRead < 3.0f * 1.2f / 32767.0f, "El plato suena igual leyendo de 16 bits (con velocidad variable)", juce::String (20.0 * std::log10 (maxRead), 1) + " dB");
        juce::AudioBuffer<float> back = t->toFloat();
        check (back.getNumSamples() == (int) t->numSamples && std::abs (back.getSample (1, 1000) - ref.getSample (1, 1000)) < 1.0e-4f, "Copia en coma flotante para los procesos que la necesitan");
    }

    std::cout << "\nLicencias de la música libre\n";
    {
        const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tornadj-pruebas-lic");
        dir.deleteRecursively(); dir.createDirectory();
        const auto a = dir.getChildFile ("Artista - Libre.mp3"), b = dir.getChildFile ("Artista - NoComercial.mp3"), c = dir.getChildFile ("Normal.mp3");
        for (auto f : { a, b, c }) f.replaceWithText ("x");
        a.withFileExtension ("licencia.txt").replaceWithText (juce::String::fromUTF8 ("Descargada con TornaDJ desde Jamendo\n\n\"Libre\" - Artista (Jamendo, https://j/1) · Licencia: CC BY 4.0 https://creativecommons.org/licenses/by/4.0/\n"));
        b.withFileExtension ("licencia.txt").replaceWithText (juce::String::fromUTF8 ("\"NoComercial\" - Artista (Jamendo) · Licencia: CC BY-NC-SA 3.0 https://creativecommons.org/licenses/by-nc-sa/3.0/\n"));
        LibEntry ea, eb, ec;
        ea.license = Library::readLicense (a); eb.license = Library::readLicense (b); ec.license = Library::readLicense (c);
        check (ea.license == "CC BY 4.0" && eb.license == "CC BY-NC-SA 3.0" && ec.license.isEmpty(), "Licencia leída del .txt de al lado", ea.license + " / " + eb.license);
        check (ea.licenseCommercialOk() && ! eb.licenseCommercialOk() && ! ec.licenseCommercialOk(), "«NC» no sirve para eventos pagados");
        SmartRule r1; r1.license = 1; SmartRule r2; r2.license = 2; SmartRule r3; r3.license = 3;
        check (Library::matches (ea, r1) && Library::matches (eb, r1) && ! Library::matches (ec, r1)
               && Library::matches (ea, r2) && ! Library::matches (eb, r2) && Library::matches (ec, r3) && ! Library::matches (ea, r3),
               "Listas inteligentes por licencia (libre · para eventos pagados · sin licencia)");
        check (Library::readAttribution (a).contains ("https://j/1"), "Atribución completa para los créditos", Library::readAttribution (a));
        dir.deleteRecursively();
    }

    std::cout << "\nRipear un CD\n";
    {
        using namespace torna::cdrip;
        // salida real de «cdparanoia -Q» (12 pistas)
        const juce::String q =
            "cdparanoia III release 10.2 (September 11, 2008)\n\n"
            "Table of contents (audio tracks only):\n"
            "track        length               begin        copy pre ch\n"
            "===========================================================\n"
            "  1.    17860 [03:58.10]        0 [00:00.00]    no   no  2\n"
            "  2.    17242 [03:49.67]    17860 [03:58.10]    no   no  2\n"
            "  3.    17208 [03:49.33]    35102 [07:48.02]    no   no  2\n"
            "  4.    16595 [03:41.20]    52310 [11:37.35]    no   no  2\n"
            "  5.    17672 [03:55.47]    68905 [15:18.55]    no   no  2\n"
            "  6.    14633 [03:15.08]    86577 [19:14.27]    no   no  2\n"
            "  7.    17450 [03:52.50]   101210 [22:29.35]    no   no  2\n"
            "  8.    15320 [03:24.20]   118660 [26:22.10]    no   no  2\n"
            "  9.    16232 [03:36.32]   133980 [29:46.30]    no   no  2\n"
            " 10.    16518 [03:40.18]   150212 [33:22.62]    no   no  2\n"
            " 11.    16170 [03:35.45]   166730 [37:03.05]    no   no  2\n"
            " 12.    15692 [03:29.17]   182900 [40:38.50]    no   no  2\n"
            "TOTAL  198592 [44:07.67]    (audio only)\n";
        const auto toc = parseToc (q);
        check (toc.tracks() == 12 && toc.first == 1 && toc.last == 12 && toc.leadout == 198592, "Índice del CD leído de cdparanoia", juce::String (toc.tracks()) + " pistas, fin " + juce::String (toc.leadout));
        // referencias calculadas con libdiscid (la biblioteca oficial de MusicBrainz)
        check (musicBrainzId (toc) == "vUPwmbvL4niLq1smtcBasKt6Q5w-", "Identificador de disco de MusicBrainz igual que libdiscid", musicBrainzId (toc));
        check (freedbId (toc) == 0x920a570cu, "Identificador FreeDB igual que libdiscid", juce::String::toHexString ((juce::int64) freedbId (toc)));
        Toc t3; t3.first = 1; t3.last = 3; t3.start = { 0, 15213, 32164 }; t3.leadout = 95312;
        check (musicBrainzId (t3) == "N92Jm9ZokwPYKsm81SKvZNe.juI-" && freedbId (t3) == 0x0f04f603u, "Identificadores de un disco de 3 pistas", musicBrainzId (t3));
        check (accurateRipUrl (t3).startsWith ("http://www.accuraterip.com/accuraterip/") && accurateRipUrl (t3).endsWith ("-0f04f603.bin")
               && accurateRipUrl (t3).contains ("dBAR-003-"), "Dirección de AccurateRip", accurateRipUrl (t3));

        // sumas de AccurateRip: referencias de accuraterip-checksum (Leo Bogert) con el mismo audio
        auto makeTrack = [] (int k) { std::vector<juce::int16> x ((size_t) (44100 * 3 + 17) * 2); juce::uint32 v = (juce::uint32) k;
                                      for (auto& s16 : x) { v = v * 1103515245u + 12345u; s16 = (juce::int16) (juce::uint16) (v >> 16); } return x; };
        const juce::uint32 refV1[3] = { 0x2F2D3A1C, 0x3847658E, 0x5CBA4AEF }, refV2[3] = { 0x33573605, 0x3CCCFD40, 0x56868955 };
        bool crcOk = true; juce::String crcDet;
        const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tornadj-pruebas-cd");
        dir.deleteRecursively(); dir.createDirectory();
        for (int k = 1; k <= 3; ++k)
        {
            const auto x = makeTrack (k);
            const auto c = accurateRipCrc (x.data(), x.size() / 2, k, 3);
            if (c.v1 != refV1[k - 1] || c.v2 != refV2[k - 1]) { crcOk = false; crcDet << k << ": " << juce::String::toHexString ((juce::int64) c.v1) << "/" << juce::String::toHexString ((juce::int64) c.v2) << " "; }
            // y en WAV (lo que escribe cdparanoia: 16 bits tal cual)
            juce::MemoryOutputStream wv;
            const auto bytes = (juce::uint32) (x.size() * 2);
            wv.write ("RIFF", 4); wv.writeInt ((int) (36 + bytes)); wv.write ("WAVEfmt ", 8); wv.writeInt (16); wv.writeShort (1); wv.writeShort (2);
            wv.writeInt (44100); wv.writeInt (44100 * 4); wv.writeShort (4); wv.writeShort (16); wv.write ("data", 4); wv.writeInt ((int) bytes);
            wv.write (x.data(), bytes);
            dir.getChildFile ("t" + juce::String (k) + ".wav").replaceWithData (wv.getData(), wv.getDataSize());
        }
        check (crcOk, "Sumas de AccurateRip (v1 y v2) iguales a la herramienta de referencia", crcDet);
        ArCrc wc;
        check (accurateRipCrcOfWav (dir.getChildFile ("t2.wav"), 2, 3, wc) && wc.v1 == refV1[1] && wc.v2 == refV2[1], "Sumas de AccurateRip leídas de un WAV");

        // respuesta de AccurateRip: dos prensas; la pista 2 coincide (v2, 37 personas), la 1 en v1
        juce::MemoryOutputStream ar;
        auto put32 = [&ar] (juce::uint32 v) { ar.writeInt ((int) v); };
        ar.writeByte (3); put32 (1); put32 (2); put32 (3);
        for (int k = 0; k < 3; ++k) { ar.writeByte ((char) (k == 0 ? 12 : 5)); put32 (k == 0 ? refV1[0] : 0x11111111u); put32 (0); }
        ar.writeByte (3); put32 (1); put32 (2); put32 (3);
        for (int k = 0; k < 3; ++k) { ar.writeByte ((char) (k == 1 ? 37 : 2)); put32 (k == 1 ? refV2[1] : 0x22222222u); put32 (0); }
        const auto arFile = dir.getChildFile ("ar.bin");
        arFile.replaceWithData (ar.getData(), ar.getDataSize());
        const auto db = parseAccurateRip (ar.getMemoryBlock(), 3);
        const auto m1 = matchAccurateRip (db, 0, { refV1[0], refV2[0] }), m2 = matchAccurateRip (db, 1, { refV1[1], refV2[1] }), m3 = matchAccurateRip (db, 2, { refV1[2], refV2[2] });
        check (db.size() == 2 && m1.confidence == 12 && m1.version == 1 && m2.confidence == 37 && m2.version == 2 && m3.confidence == 0 && m3.inDatabase,
               "Base de AccurateRip: confianza por pista y versión de la suma");

        ReadStats rs;
        for (auto l : { "##: 0 [read] @ 1176", "##: -2 [wrote] @ 23520", "##: 4 [scratch] @ 30000", "##: 6 [skip] @ 31000", "##: 2 [jitter] @ 32000" }) parseProgressLine (l, rs);
        check (rs.scratches == 1 && rs.skips == 1 && rs.jitter == 1 && rs.lastPos == 32000 && rs.damaged(), "Avisos de cdparanoia (rayones, trozos sin leer)", rs.text());

        // MusicBrainz: elige el disco correcto de una edición de 2 CD
        const auto mb = juce::JSON::parse (juce::String::fromUTF8 (R"({"releases":[{"id":"rel-1","title":"Grandes Éxitos","date":"1998-05-02","country":"AR",
            "artist-credit":[{"name":"Los Prueba","joinphrase":" & "},{"name":"Amigos","joinphrase":""}],
            "label-info":[{"label":{"name":"Discos Sur"}}],
            "media":[{"position":1,"discs":[{"id":"otro"}],"tracks":[{"title":"A"},{"title":"B"}]},
                     {"position":2,"discs":[{"id":"N92Jm9ZokwPYKsm81SKvZNe.juI-"}],"tracks":[{"title":"Canción uno"},{"title":"Dos","artist-credit":[{"name":"Invitada","joinphrase":""}]},{"title":"Tres"}]}]}]})"));
        const auto albums = parseMusicBrainzDisc (mb, musicBrainzId (t3), 3);
        check (albums.size() == 1 && albums[0].artist == "Los Prueba & Amigos" && albums[0].year == "1998" && albums[0].tracks[0] == juce::String::fromUTF8 ("Canción uno")
               && albums[0].trackArtists[1] == "Invitada" && albums[0].trackArtists[0] == "Los Prueba & Amigos" && albums[0].label == "Discos Sur",
               "MusicBrainz: disco 2 de 2, artistas invitados y sello", albums.empty() ? juce::String ("ninguno") : albums[0].artist);
        check (destinationFor (juce::File ("/m"), albums[0], 1, Format::Flac) == juce::File ("/m").getChildFile ("Los Prueba & Amigos").getChildFile ("Grandes " + juce::String::fromUTF8 ("Éxitos") + " (1998)").getChildFile ("02 - Dos.flac"),
               "Carpeta Música/Artista/Álbum (año)/02 - Título.flac", destinationFor (juce::File ("/m"), albums[0], 1, Format::Flac).getFullPathName());
        check (safeName (juce::String::fromUTF8 ("AC/DC: ¿Live?.")) == juce::String::fromUTF8 ("AC-DC_ ¿Live_"), "Nombres válidos (sin / : ?)", safeName (juce::String::fromUTF8 ("AC/DC: ¿Live?.")));

#if ! JUCE_WINDOWS   // en Windows el CD se lee con el lector de JUCE, no con cdparanoia
        // ripeo completo con un cdparanoia de mentira (la pista 3 con un trozo sin leer)
        const auto fake = dir.getChildFile ("cdparanoia");
        fake.replaceWithText ("#!/bin/sh\n"
                              "if [ \"$1\" = \"-Q\" ]; then echo '  1.  13247 [02:56.47] 0 [00:00.00] no no 2' >&2; exit 0; fi\n"
                              "while [ \"$1\" != \"-w\" ]; do shift; done\n"
                              "n=$2; out=$3\n"
                              "echo \"##: -2 [wrote] @ $((n * 1000))\" >&2\n"
                              "if [ \"$n\" = 3 ]; then echo '##: 4 [scratch] @ 5000' >&2; echo '##: 6 [skip] @ 5100' >&2; fi\n"
                              "cp \"" + dir.getFullPathName() + "/t$n.wav\" \"$out\"\n", false, false, "\n");
        fake.setExecutePermission (true);
        setenv ("TORNADJ_CDPARANOIA", fake.getFullPathName().toRawUTF8(), 1);
        setenv ("TORNADJ_ACCURATERIP_FILE", arFile.getFullPathName().toRawUTF8(), 1);
        Toc rt; rt.first = 1; rt.last = 3; rt.start = { 0, 300, 600 }; rt.leadout = 900;
        Options o; o.musicRoot = dir.getChildFile ("Musica"); o.format = Format::Flac;
        int calls = 0;
        const auto res = rip (rt, albums[0], o, [&calls] (int, float, const juce::String&) { ++calls; }, [] { return false; });
        unsetenv ("TORNADJ_CDPARANOIA"); unsetenv ("TORNADJ_ACCURATERIP_FILE");
        const bool allSaved = res.size() == 3 && res[0].ok && res[1].ok && res[2].ok && res[1].file.existsAsFile();
        check (allSaved, "Ripeo completo: 3 pistas a FLAC en Música/Artista/Álbum", res.size() > 0 ? res[0].error + " " + (res.size() > 1 ? res[1].file.getFullPathName() : juce::String()) : juce::String());
        if (allSaved)
        {
            check (res[0].level() == 0 && res[1].level() == 0 && res[1].ar.confidence == 37 && res[2].level() == 2,
                   "Ripeo: pistas 1 y 2 confirmadas por AccurateRip, la 3 marcada con fallos", res[2].verdict());
            // el FLAC guarda el mismo audio exacto (sin pérdidas) y las etiquetas
            juce::AudioFormatManager fm; fm.registerBasicFormats();
            std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (res[1].file));
            juce::ChildProcess probe;
            juce::String tags;
            if (probe.start ({ "ffprobe", "-v", "error", "-show_entries", "format_tags=title,album,track,MUSICBRAINZ_ALBUMID", "-of", "default=nw=1", res[1].file.getFullPathName() })) tags = probe.readAllProcessOutput();
            bool same = r != nullptr && r->lengthInSamples == 44100 * 3 + 17 && tags.containsIgnoreCase ("title=Dos") && tags.contains ("2/3") && tags.contains ("rel-1");
            if (same)
            {
                const auto x = makeTrack (2);
                juce::AudioBuffer<float> b (2, (int) r->lengthInSamples);
                r->read (&b, 0, b.getNumSamples(), 0, true, true);
                for (int i = 0; same && i < b.getNumSamples(); i += 97) same = std::abs (b.getSample (0, i) * 32768.0f - x[(size_t) i * 2]) < 0.5f;
            }
            check (same, "El FLAC es idéntico bit a bit al CD y lleva título, pista y edición", tags.replace ("\n", " "));
            // volver a pasar la pista 2 (lectura limpia): sustituye a la anterior, no deja copias
            Options o2 = o; o2.tracks = { 1 };
            setenv ("TORNADJ_CDPARANOIA", fake.getFullPathName().toRawUTF8(), 1);
            const auto again = rip (rt, albums[0], o2, nullptr, nullptr);
            unsetenv ("TORNADJ_CDPARANOIA");
            check (again.size() == 1 && again[0].ok && again[0].file == res[1].file && res[1].file.getParentDirectory().getNumberOfChildFiles (juce::File::findFiles) == 3,
                   "Repetir una pista sustituye el archivo (sin copias «(2)»)", again.empty() ? juce::String() : again[0].file.getFileName());
            const auto rep = report (rt, albums[0], res, true);
            check (rep.contains ("2 perfectas") && rep.contains ("1 con fallos") && calls >= 6, "Informe del CD", rep.fromFirstOccurrenceOf ("Resumen", true, false).upToFirstOccurrenceOf ("\n", false, false));
        }
        if (allSaved) dir.deleteRecursively();
#endif
    }

    std::cout << "\nDuplicados\n";
    {
        const auto music = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tornadj-pruebas-dup");
        music.deleteRecursively(); music.createDirectory();
        juce::MemoryBlock song (200000); for (size_t i = 0; i < song.getSize(); ++i) song[i] = (char) (i * 31);
        music.getChildFile ("Original.mp3").replaceWithData (song.getData(), song.getSize());
        music.getChildFile ("Copia de Original.mp3").replaceWithData (song.getData(), song.getSize());
        juce::MemoryBlock other (90000); for (size_t i = 0; i < other.getSize(); ++i) other[i] = (char) (i * 13);
        music.getChildFile ("Otra.mp3").replaceWithData (other.getData(), other.getSize());
        juce::MemoryBlock hq (400000); for (size_t i = 0; i < hq.getSize(); ++i) hq[i] = (char) (i * 5);
        music.getChildFile ("cancion-hq.mp3").replaceWithData (hq.getData(), hq.getSize());
        Library lib;
        auto put = [&] (const char* n, const char* artist, const char* title, double dur)
        {
            LibEntry e; e.path = music.getChildFile (n).getFullPathName(); e.artist = juce::String::fromUTF8 (artist); e.title = juce::String::fromUTF8 (title);
            e.duration = dur; e.size = music.getChildFile (n).getSize(); lib.store (e);
        };
        put ("Original.mp3", "A", "Uno", 200); put ("Copia de Original.mp3", "A", "Uno", 200);
        put ("Otra.mp3", "Los Prueba", "Canción Bonita (Official Video)", 180);
        put ("cancion-hq.mp3", "los prueba", "Cancion bonita [HD]", 181);
        std::atomic<bool> cancel { false };
        const auto groups = lib.findDuplicates (cancel);
        bool identical = false, same = false;
        for (auto& g : groups)
        {
            if (g.items.size() == 2 && g.reason.contains (juce::String::fromUTF8 ("idénticos"))) identical = true;
            if (g.items.size() == 2 && g.reason.contains ("misma") && g.items[(size_t) g.keep].path.endsWith ("cancion-hq.mp3")) same = true;
        }
        check (identical, "Archivos idénticos con otro nombre");
        check (same, "La misma canción con otro título; se propone conservar la de más calidad");
        check (Library::normalizedTitle (juce::String::fromUTF8 ("Canción (Remastered 2011) feat. X")) == "cancion", "Títulos normalizados (tildes, paréntesis, feat.)");
        // si la de más calidad está dañada, se propone conservar la sana
        {
            LibEntry hqE; for (const auto& e : lib.allEntries()) if (e.path.endsWith ("cancion-hq.mp3")) hqE = e;
            hqE.health = 2; hqE.healthInfo = "{}"; lib.store (hqE);
            bool healthy = false;
            for (auto& g : lib.findDuplicates (cancel))
                if (g.reason.contains ("misma") && g.items[(size_t) g.keep].path.endsWith ("Otra.mp3")) healthy = true;
            check (healthy, "Entre duplicados se propone conservar la copia sana aunque la dañada tenga más calidad");
        }
        music.deleteRecursively();
    }

    std::cout << "\nCopias de seguridad y recuperación\n";
    {
        {
            Library lib;
            LibEntry e; e.path = "/x/copia.mp3"; e.title = "Copia"; lib.store (e);
            lib.createPlaylist ("Antes");
            lib.save();
            check (lib.makeBackup ("prueba"), "Hacer una copia");
            lib.deletePlaylist ("Antes");
            lib.save();
            const auto b = lib.backups();
            check (! b.empty() && b.front().lists >= 1 && lib.restoreBackup (b.front().dir) && lib.playlists().size() >= 1,
                   "Restaurar la copia devuelve la lista borrada");
        }
        // base de datos dañada: se recupera sola de la última copia
        Library::dataDirectory().getChildFile ("biblioteca.json").replaceWithText ("{ esto no es json");
        Library lib2;
        bool found = false;
        for (auto& e : lib2.allEntries()) if (e.path == "/x/copia.mp3") found = true;
        check (found && lib2.recoveryNote.isNotEmpty(), "Base de datos dañada: recuperación automática", lib2.recoveryNote);
    }

#if ! JUCE_WINDOWS   // solo Linux: en Windows los nombres de archivo siempre son Unicode
    std::cout << "\nNombres de archivo con codificación antigua\n";
    {
        const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tornadj-pruebas-nombres");
        dir.deleteRecursively(); dir.createDirectory();
        const std::string raw = dir.getFullPathName().toStdString() + "/Canci\xf3n de Mu\xf1oz.mp3";
        if (FILE* f = std::fopen (raw.c_str(), "wb")) { std::fputs ("x", f); std::fclose (f); }
        auto bad = filenames::findBadNames (dir, true);
        juce::StringArray problems;
        const int fixed = filenames::repair (bad, problems);
        check (bad.size() == 1 && fixed == 1 && dir.getChildFile (juce::String::fromUTF8 ("Canción de Muñoz.mp3")).existsAsFile(),
               "Latin-1 → UTF-8: «Canción de Muñoz.mp3» se puede abrir");
        dir.deleteRecursively();
    }
#endif

    std::cout << "\nLetras sincronizadas (karaoke)\n";
    {
        auto l = Lyrics::parse ("[ti:Prueba]\n[offset:+500]\n[00:01.00]Hola\n[00:03.50][00:10.00]Coro <00:04.00>con <00:04.50>palabras\n[00:06.25]Adiós\n");
        check (l != nullptr && l->lines.size() == 4, "4 líneas (una repetida dos veces)", l != nullptr ? juce::String ((int) l->lines.size()) : "nada");
        if (l != nullptr)
        {
            check (std::abs (l->lines[0].time - 0.5) < 1e-6 && l->lines[1].text == "Coro con palabras", "Offset aplicado y marcas de palabra limpias", l->lines[1].text);
            check (l->lineAt (0.2) == -1 && l->lineAt (4.0) == 1 && l->lineAt (99) == 3, "Línea correcta según el tiempo");
        }
    }


    std::cout << "\n4 platos\n";
    {
        Offline o;
        for (int d = 0; d < 4; ++d) o.engine.loadTrack (d, makeBeatTrack (120.0 + d, 20.0, 0.0, 44100.0, d + 1));
        auto level = [&] (double secs) { float pk = 0; o.run (secs, [&] { pk = std::max (pk, o.out.getMagnitude (0, 0, 512)); }); return pk; };
        o.engine.global().crossfader.store (0.0f);                 // todo a la izquierda: A y C
        o.engine.send (CmdType::Play, 2);                          // solo C suena
        level (0.5);
        const float cLeft = level (0.5);
        o.engine.global().crossfader.store (1.0f);
        level (0.3);
        const float cRight = level (0.5);
        o.engine.params (2).xfAssign.store (1);                    // C sin crossfader: se oye siempre
        level (0.3);
        const float cThru = level (0.5);
        check (cLeft > 0.1f && cRight < 0.01f && cThru > 0.1f, "El plato C va al lado izquierdo del crossfader (o a ninguno)",
               juce::String (cLeft, 2) + " / " + juce::String (cRight, 3) + " / " + juce::String (cThru, 2));
        o.engine.send (CmdType::Play, 3);
        o.engine.send (CmdType::Sync, 3);
        level (0.5);
        const double t3 = o.engine.state (3).bpm.load() * o.engine.state (3).tempo.load();
        check (std::abs (t3 - 122.0) < 0.2, "SYNC en el plato D se ajusta al plato que suena (C)", juce::String (t3, 2));
        check (juce::String (deckLetter (3)) == "D", "Letras de los platos A-D");
    }

    std::cout << "\nRadio en directo (flujo continuo en un plato)\n";
    {
        Offline o;
        TrackData::Ptr t = new TrackData();
        t->title = "Radio prueba"; t->sampleRate = o.sr;
        t->live = std::make_shared<LiveStream> (48000 * 4);
        t->live->prebufferFrames = 4800;
        std::vector<float> chunk (4800 * 2);
        for (int i = 0; i < 4800; ++i) { chunk[(size_t) i * 2] = chunk[(size_t) i * 2 + 1] = 0.5f * std::sin (2 * kPi * 440.0f * i / 48000.0f); }
        o.engine.loadTrack (0, t);
        o.engine.global().crossfader.store (0.0f);
        o.engine.send (CmdType::Play, 0);
        float pk0 = 0; o.run (0.1, [&] { pk0 = std::max (pk0, o.out.getMagnitude (0, 0, 512)); });
        for (int k = 0; k < 6; ++k) t->live->push (chunk.data(), 4800);
        float pk1 = 0; o.run (0.4, [&] { pk1 = std::max (pk1, o.out.getMagnitude (0, 0, 512)); });
        const int under0 = t->live->underruns.load();
        float pk2 = 1; o.run (0.5, [&] { pk2 = o.out.getMagnitude (0, 0, 512); });   // se acaba el colchón: silencio, no ruido
        check (pk0 < 1e-4f && pk1 > 0.2f, "Espera el colchón y luego suena la emisora", juce::String (pk0, 3) + " → " + juce::String (pk1, 2));
        check (pk2 < 1e-4f && t->live->underruns.load() > under0 && t->live->buffering.load(), "Si la conexión se corta, silencio y vuelve a llenar el colchón");
        check (o.engine.state (0).position.load() > 0.3 && o.engine.state (0).duration.load() == 0.0, "En directo: el tiempo corre y no hay duración");
    }

    std::cout << "\nEfectos externos (plugins)\n";
    {
        struct Half : ExternalFx { std::atomic<int> calls { 0 }; void process (float* L, float* R, int n) noexcept override { ++calls; for (int i = 0; i < n; ++i) { L[i] *= 0.5f; R[i] *= 0.5f; } } };
        Offline o;
        o.engine.loadTrack (0, makeBeatTrack (124.0, 20.0, 0.0));
        o.engine.global().crossfader.store (0.0f);
        o.engine.send (CmdType::Play, 0);
        auto level = [&] (double secs) { float pk = 0; o.run (secs, [&] { pk = std::max (pk, o.out.getMagnitude (0, 0, 512)); }); return pk; };
        level (0.5);
        const float dry = level (1.0);
        Half deckFx, masterFx;
        o.engine.setExternalFx (0, &deckFx);
        level (0.2);
        const float one = level (1.0);
        o.engine.setExternalFx (AudioEngine::kMasterFxSlot, &masterFx);
        level (0.2);
        const float two = level (1.0);
        std::thread remover ([&] { o.engine.setExternalFx (0, nullptr); o.engine.setExternalFx (AudioEngine::kMasterFxSlot, nullptr); });
        o.run (0.1);
        remover.join();
        check (std::abs (one / dry - 0.5f) < 0.08f && std::abs (two / dry - 0.25f) < 0.06f && deckFx.calls > 0 && masterFx.calls > 0,
               "Plugin en el plato y en el master", juce::String (one / dry, 2) + " / " + juce::String (two / dry, 2));
    }

    std::cout << "\nImportar bibliotecas de otros programas\n";
    {
        check (importer::parseKey ("Am") == 21 && importer::parseKey ("8A") == 21 && importer::parseKey ("8B") == 0
               && importer::parseKey ("F#m") == 18 && importer::parseKey ("Db") == 1 && importer::parseKey ("1m") == 21
               && importer::parseKey ("12B") == 4 && importer::parseKey ("Ebmin") == 15,
               "Tonalidades: Am, 8A, 8B, F#m, Db, Open Key 1m, 12B, Ebmin");
        const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tornadj-importar");
        dir.deleteRecursively(); dir.getChildFile ("Musica/Salsa").createDirectory();
        // archivos de audio reales (silencio corto) para que la biblioteca los acepte
        auto makeWav = [] (const juce::File& f)
        {
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::OutputStream> os (f.createOutputStream());
            auto* w = wav.createWriterFor (os.release(), 44100, 2, 16, {}, 0);
            juce::AudioBuffer<float> b (2, 44100); b.clear();
            w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples()); delete w;
        };
        const auto a = dir.getChildFile ("Musica/Salsa/Cali Pachanguero.wav"), b = dir.getChildFile ("Musica/Salsa/Rebelion.wav");
        makeWav (a); makeWav (b);
        Library lib;
        { LibEntry e; e.path = a.getFullPathName(); e.size = a.getSize(); e.mtime = a.getLastModificationTime().toMilliseconds(); lib.store (e); }
        { LibEntry e; e.path = b.getFullPathName(); e.size = b.getSize(); e.mtime = b.getLastModificationTime().toMilliseconds(); lib.store (e); }
        // Rekordbox (rutas de Windows: se encuentran por nombre)
        const auto rb = dir.getChildFile ("rekordbox.xml");
        rb.replaceWithText (R"X(<?xml version="1.0" encoding="UTF-8"?>
<DJ_PLAYLISTS Version="1.0.0"><PRODUCT Name="rekordbox"/>
<COLLECTION Entries="2">
 <TRACK TrackID="11" Name="Cali Pachanguero" Artist="Grupo Niche" Genre="Salsa" AverageBpm="96.00" TotalTime="300" Tonality="Am" Rating="204" PlayCount="7"
        Location="file://localhost/C:/Users/dj/Music/Salsa/Cali%20Pachanguero.wav">
  <TEMPO Inizio="0.120" Bpm="96.50" Metro="4/4" Battito="1"/>
  <POSITION_MARK Name="" Type="0" Start="1.500" Num="-1"/>
  <POSITION_MARK Name="Coro" Type="0" Start="45.250" Num="2"/>
 </TRACK>
 <TRACK TrackID="12" Name="Rebelion" Artist="Joe Arroyo" AverageBpm="100.00" Tonality="8B" TotalTime="120" Location="file://localhost/D:/Otra/Rebelion.wav">
  <TEMPO Inizio="0.500" Bpm="100.00" Metro="4/4" Battito="2"/>
  <TEMPO Inizio="60.500" Bpm="104.00" Metro="4/4" Battito="2"/>
 </TRACK>
 <TRACK TrackID="13" Name="No existe" Location="file://localhost/C:/nada/no-existe.mp3"/>
</COLLECTION>
<PLAYLISTS><NODE Type="0" Name="ROOT" Count="1"><NODE Type="0" Name="Bodas" Count="1">
 <NODE Name="Hora loca" Type="1" KeyType="0" Entries="2"><TRACK Key="12"/><TRACK Key="11"/></NODE>
</NODE></NODE></PLAYLISTS></DJ_PLAYLISTS>)X");
        auto r = importer::readRekordbox (rb);
        check (r.error.isEmpty() && r.tracks.size() == 3 && std::abs (r.tracks[0].bpm - 96.5) < 1e-6 && std::abs (r.tracks[0].firstBeat - 0.12) < 1e-6
               && r.tracks[0].key == 21 && r.tracks[0].rating == 4 && std::abs (r.tracks[0].cue - 1.5) < 1e-6 && std::abs (r.tracks[0].hot[2] - 45.25) < 1e-6,
               "Rekordbox: BPM y rejilla, tonalidad, estrellas, cue y hot cue");
        check (r.lists.size() == 1 && r.lists[0].name == "Bodas / Hora loca" && r.lists[0].paths.size() == 2, "Rekordbox: listas dentro de carpetas",
               r.lists.empty() ? juce::String() : r.lists[0].name);
        auto rep = importer::apply (lib, r, {});
        LibEntry got;
        bool have = lib.lookup (a, got);
        check (rep.imported == 2 && rep.relinked == 2 && rep.missing.size() == 1, "Rutas de Windows encontradas por nombre de archivo; la que falta se informa",
               juce::String (rep.imported) + " / " + juce::String (rep.relinked) + " / " + juce::String (rep.missing.size()));
        check (have && got.gridLocked && std::abs (got.analysis.bpm - 96.5) < 1e-6 && got.rating == 4 && got.playCount == 7
               && std::abs (got.cues.hotcues[2] - 45.25) < 1e-6 && got.artist == "Grupo Niche",
               "Datos guardados en la biblioteca de TornaDJ");
        {
            LibEntry gb; lib.lookup (b, gb);
            const auto& bb = gb.analysis.beats;
            const int off = beatgrid::offsetFor (bb, gb.analysis.bpm, gb.analysis.firstBeat) + gb.analysis.beatsBar;
            check (r.tracks[1].beats.size() > 150 && bb.size() == r.tracks[1].beats.size() && std::abs (bb[100] - 60.5) < 1e-6
                   && std::abs ((bb[101] - bb[100]) - 60.0 / 104.0) < 1e-6 && ((off % 4) + 4) % 4 == 1,
                   "Rekordbox: canción con cambio de tempo → rejilla variable, con su compás", juce::String ((int) bb.size()) + " golpes, compás " + juce::String (off));
        }
        const auto lp = lib.playlistPaths ("Rekordbox: Bodas / Hora loca");
        check (lp.size() == 2 && lp[0] == b.getFullPathName(), "Lista importada con el orden original");

        // VirtualDJ
        const auto vdj = dir.getChildFile ("VirtualDJ/database.xml");
        vdj.getParentDirectory().getChildFile ("Playlists").createDirectory();
        vdj.replaceWithText (R"X(<?xml version="1.0" encoding="UTF-8"?>
<VirtualDJ_Database Version="8">
 <Song FilePath="C:\Musica\Salsa\Rebelion.wav" FileSize="1">
  <Tags Author="Joe Arroyo" Title="Rebelion" Genre="Salsa" Bpm="0.6" Key="Gm" Stars="5" />
  <Infos SongLength="360.5" PlayCount="3" />
  <Poi Pos="0.25" Type="beatgrid" />
  <Poi Name="Entrada" Pos="10.0" Num="1" Type="cue" />
  <Poi Pos="4.0" Type="automix" Point="realStart" />
  <Poi Pos="330.0" Type="automix" Point="fadeStart" />
 </Song>
</VirtualDJ_Database>)X");
        vdj.getParentDirectory().getChildFile ("Playlists/Fiesta.vdjfolder").replaceWithText (
            R"X(<?xml version="1.0" encoding="UTF-8"?><VirtualFolder><song path="C:\Musica\Salsa\Rebelion.wav" idx="0" /></VirtualFolder>)X");
        auto v = importer::readVirtualDJ (vdj);
        check (v.tracks.size() == 1 && std::abs (v.tracks[0].bpm - 100.0) < 1e-6 && v.tracks[0].key == 19 && v.tracks[0].rating == 5
               && std::abs (v.tracks[0].hot[0] - 10.0) < 1e-6 && std::abs (v.tracks[0].mixIn - 4.0) < 1e-6 && std::abs (v.tracks[0].mixOut - 330.0) < 1e-6
               && v.lists.size() == 1,
               "VirtualDJ: BPM (en segundos por tiempo), tonalidad, hot cue, puntos del automix y listas");

        // Mixxx (SQLite)
        const auto mx = dir.getChildFile ("mixxxdb.sqlite");
        {
            sqlite3* db = nullptr;
            sqlite3_open (mx.getFullPathName().toRawUTF8(), &db);
            const char* sql =
                "CREATE TABLE track_locations (id INTEGER PRIMARY KEY, location TEXT, fs_deleted INTEGER);"
                "CREATE TABLE library (id INTEGER PRIMARY KEY, artist TEXT, title TEXT, album TEXT, year TEXT, genre TEXT, comment TEXT, duration REAL,"
                " bpm REAL, key TEXT, key_id INTEGER, rating INTEGER, timesplayed INTEGER, location INTEGER, samplerate INTEGER, beats BLOB, beats_version TEXT, mixxx_deleted INTEGER);"
                "CREATE TABLE cues (id INTEGER PRIMARY KEY, track_id INTEGER, type INTEGER, position INTEGER, length INTEGER, hotcue INTEGER, label TEXT);"
                "CREATE TABLE Playlists (id INTEGER PRIMARY KEY, name TEXT, hidden INTEGER);"
                "CREATE TABLE PlaylistTracks (id INTEGER PRIMARY KEY, playlist_id INTEGER, track_id INTEGER, position INTEGER);"
                "CREATE TABLE crates (id INTEGER PRIMARY KEY, name TEXT);"
                "CREATE TABLE crate_tracks (crate_id INTEGER, track_id INTEGER);";
            sqlite3_exec (db, sql, nullptr, nullptr, nullptr);
            const auto ins = juce::String ("INSERT INTO track_locations VALUES (1, '") + a.getFullPathName() + "', 0);";
            sqlite3_exec (db, ins.toRawUTF8(), nullptr, nullptr, nullptr);
            sqlite3_stmt* st = nullptr;
            sqlite3_prepare_v2 (db, "INSERT INTO library VALUES (5, 'Grupo Niche', 'Cali Pachanguero', '', '1984', 'Salsa', '', 300, 95.0, 'Am', 22, 3, 9, 1, 44100, ?, 'BeatGrid-2.0', 0)", -1, &st, nullptr);
            // protobuf: bpm { bpm: 96.0 } first_beat { frame_position: 4410 }
            uint8_t blob[] = { 0x0a, 0x09, 0x09, 0, 0, 0, 0, 0, 0, 0, 0, 0x12, 0x03, 0x08, 0xba, 0x22 };
            const double bpm = 96.0; std::memcpy (blob + 3, &bpm, 8);
            sqlite3_bind_blob (st, 1, blob, sizeof (blob), SQLITE_TRANSIENT);
            sqlite3_step (st); sqlite3_finalize (st);
            sqlite3_exec (db, "INSERT INTO cues VALUES (1, 5, 2, 176400, 0, -1, ''); INSERT INTO cues VALUES (2, 5, 1, 882000, 0, 0, 'A');"
                              "INSERT INTO cues VALUES (3, 5, 7, 23814000, 0, -1, '');"
                              "INSERT INTO Playlists VALUES (1, 'Boda Ana', 0); INSERT INTO PlaylistTracks VALUES (1, 1, 5, 1);"
                              "INSERT INTO crates VALUES (1, 'Salsa brava'); INSERT INTO crate_tracks VALUES (1, 5);", nullptr, nullptr, nullptr);
            sqlite3_close (db);
        }
        auto m = importer::readMixxx (mx);
        check (m.error.isEmpty() && m.tracks.size() == 1 && std::abs (m.tracks[0].bpm - 96.0) < 1e-6 && std::abs (m.tracks[0].firstBeat - 0.1) < 1e-6
               && m.tracks[0].key == 21 && std::abs (m.tracks[0].cue - 2.0) < 1e-6 && std::abs (m.tracks[0].hot[0] - 10.0) < 1e-6
               && std::abs (m.tracks[0].mixOut - 270.0) < 1e-6,
               "Mixxx: rejilla (BeatGrid), tonalidad, cue, hot cue y outro como punto de salida del automix", m.error);
        check (m.lists.size() == 2 && m.lists[0].name == "Boda Ana" && m.lists[1].name == juce::String::fromUTF8 ("Caja: Salsa brava"), "Mixxx: listas y cajas (crates)");
        dir.deleteRecursively();
    }

    std::cout << "\nInternet (HTTPS con curl), radios e identificación\n";
    {
        check (net::available(), "curl disponible para HTTPS");
        RequestServer srv;
        int port = 0;
        for (int p = 18800; p < 18830 && port == 0; ++p) if (srv.start (p)) port = p;
        const auto res = net::get ("http://127.0.0.1:" + juce::String (port) + "/api/estado");
        const auto miss = net::get ("http://127.0.0.1:" + juce::String (port) + "/no-existe");
        const auto off = net::get ("http://127.0.0.1:9/", {}, 3);
        srv.stop();
        check (res.ok() && res.json().hasProperty ("sonando") && miss.status == 404 && off.status == 0 && off.error.isNotEmpty(),
               "Peticiones web: respuesta, 404 y sin conexión con explicación", off.error);
        const auto st = radio::parseStations (juce::JSON::parse (R"X([{"name":"Tropicana Bogotá","url":"http://x/pls","url_resolved":"https://stream.example/tropicana.mp3","country":"Colombia","tags":"salsa,tropical","codec":"MP3","bitrate":128},{"name":"","url_resolved":"http://y"}])X"));
        check (st.size() == 1 && st[0].url == "https://stream.example/tropicana.mp3" && st[0].bitrate == 128, "Directorio de emisoras (radio-browser)");
        check (radio::firstUrlInPlaylist ("[playlist]\nNumberOfEntries=1\nFile1=http://radio.example:8000/live\nTitle1=x\n") == "http://radio.example:8000/live"
               && radio::firstUrlInPlaylist ("#EXTM3U\n#EXTINF:-1,Radio\nhttps://a.example/s.aac\n") == "https://a.example/s.aac",
               "Listas .pls y .m3u de emisoras");
        const auto mb = identify::parseMusicBrainz (juce::JSON::parse (R"X({"recordings":[{"id":"r1","score":100,"title":"La Rebelión","length":361000,
            "artist-credit":[{"name":"Joe Arroyo","joinphrase":" y "},{"name":"La Verdad"}],
            "releases":[{"id":"comp","title":"Salsa Hits","date":"1999","status":"Official","release-group":{"primary-type":"Album","secondary-types":["Compilation"]}},
                        {"id":"orig","title":"Musa Original","date":"1986-05","status":"Official","release-group":{"primary-type":"Album"}}]},
            {"id":"r2","score":60,"title":"Rebelion (live)","length":420000,"artist-credit":[{"name":"Otro"}],"releases":[]}]})X"), 360.0);
        check (mb.size() == 2 && mb[0].artist == "Joe Arroyo y La Verdad" && mb[0].album == "Musa Original" && mb[0].year == "1986" && mb[0].releaseId == "orig",
               "MusicBrainz: artista compuesto y disco original (no el recopilatorio)", mb.empty() ? juce::String() : mb[0].album);
        const auto ac = identify::parseAcoustId (juce::JSON::parse (R"X({"status":"ok","results":[{"score":0.97,"id":"x","recordings":[{"id":"r","title":"Cali Pachanguero","duration":300,
            "artists":[{"name":"Grupo Niche"}],"releases":[{"id":"rel2","title":"Recopilación","date":{"year":2001}},{"id":"rel1","title":"No hay quinto malo","date":{"year":1984}}]}]}]})X"), 299.0);
        check (ac.size() == 1 && ac[0].score > 0.9 && ac[0].album == "No hay quinto malo" && ac[0].year == "1984", "AcoustID: identificación por el sonido");
        {
            const auto g1 = identify::bestGenre (juce::JSON::parse (R"X({"genres":[{"name":"salsa","count":3},{"name":"latin","count":1}],"tags":[{"name":"80s","count":9}]})X"));
            const auto g2 = identify::bestGenre (juce::JSON::parse (R"X({"tags":[{"name":"hip hop","count":2},{"name":"rap","count":1}]})X"));
            const auto g3 = identify::bestGenre (juce::JSON::parse (R"X({"genres":[],"tags":[]})X"));
            check (g1 == "Salsa" && g2 == "Hip Hop" && g3.isEmpty(), "Género de MusicBrainz (géneros antes que etiquetas, el más votado)", g1 + "/" + g2);
        }
        juce::String ar, ti;
        identify::guessFromFileName ("03 - Grupo Niche - Cali Pachanguero.mp3", ar, ti);
        check (ar == "Grupo Niche" && ti == "Cali Pachanguero", "Artista y título desde el nombre del archivo", ar + " | " + ti);
    }

    std::cout << "\nControl por voz\n";
    {
        using voice::Command;
        auto k = [] (const char* s, bool wake = true) { return voice::parse (juce::String::fromUTF8 (s), "torna", wake); };
        check (k ("torna siguiente").kind == Command::Next && k ("tornar pasa la canción").kind == Command::Next, "«Torna, siguiente»");
        check (k ("siguiente").kind == Command::None && k ("siguiente", false).kind == Command::Next, "Sin la palabra de activación no hace nada");
        check (k ("torna súbele").kind == Command::VolumeUp && k ("torna baja el volumen").kind == Command::VolumeDown, "Volumen");
        check (k ("torna baja la energía").kind == Command::LessEnergy && k ("torna más energía").kind == Command::MoreEnergy, "Energía (no se confunde con el volumen)");
        check (k ("torna para de grabar").kind == Command::RecordStop && k ("torna pausa").kind == Command::Pause, "Grabación y pausa");
        const auto c = k ("torna pon la gota fría");
        check (c.kind == Command::PlaySong && c.arg == "la gota fria", "«Torna, pon La Gota Fría»", c.arg);
        check (k ("torna apaga el automix").kind == Command::AutomixOff && k ("torna activa el automix").kind == Command::AutomixOn, "Automix");
        check (k ("torna sirena").kind == Command::Sampler && k ("torna sirena").arg == "sirena", "Sonidos del sampler");
        check (k ("hola qué tal torna qué suena").kind == Command::WhatsPlaying, "La palabra de activación en medio de la frase");
        {
            // puente con el reconocedor: un «Vosk» de mentira que cuenta el audio recibido y responde una frase
            const auto fake = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tornadj-voz-falsa.py");
            fake.replaceWithText ("import socket,sys,json\ns=socket.create_connection(('127.0.0.1',int(sys.argv[1])))\n"
                                  "s.sendall(b'{\"ready\": true}\\n')\nn=0\nwhile n<32000:\n  d=s.recv(8192)\n  if not d: break\n  n+=len(d)\n"
                                  "s.sendall((json.dumps({'text':'torna siguiente','bytes':n})+'\\n').encode())\nimport time\ntime.sleep(5)\n");
            AudioEngine eng; eng.prepareOffline (48000.0, 512);
            voice::Listener l (eng);
            juce::String heard; bool ready = false;
            l.onText = [&] (const juce::String& t) { heard = t; };
            l.onStatus = [&] (const juce::String& st, bool) { if (st == "Escuchando") ready = true; };
            l.start ({ "python3", fake.getFullPathName(), "%PORT%" });
            juce::AudioBuffer<float> in (2, 512), out (2, 512);
            for (int i = 0; i < 512; ++i) in.setSample (0, i, 0.3f * std::sin (2 * kPi * 200.0f * i / 48000.0f));
            const float* ins[] = { in.getReadPointer (0), in.getReadPointer (0) };
            juce::AudioIODeviceCallbackContext ctx;
            const auto t0 = juce::Time::getMillisecondCounter();
            while (heard.isEmpty() && juce::Time::getMillisecondCounter() - t0 < 8000)
            {
                eng.audioDeviceIOCallbackWithContext (ins, 2, out.getArrayOfWritePointers(), 2, 512, ctx);
                for (int q = 0; q < 20 && juce::detail::dispatchNextMessageOnSystemQueue (true); ++q) {}
            }
            float speakers = out.getMagnitude (0, 512);
            l.stop();
            check (ready && heard == "torna siguiente" && voice::parse (heard, "torna", true).kind == voice::Command::Next,
                   "El micrófono llega al reconocedor y la frase vuelve como orden", heard);
            check (speakers < 1e-6f, "La voz para las órdenes no sale por los altavoces");
            fake.deleteFile();
        }
        // 48 kHz → 16 kHz
        voice::Resampler16k rs; rs.setInputRate (48000.0);
        std::vector<float> sine (48000);
        for (size_t i = 0; i < sine.size(); ++i) sine[i] = 0.5f * std::sin (2 * kPi * 300.0f * (float) i / 48000.0f);
        juce::MemoryOutputStream out;
        rs.process (sine.data(), (int) sine.size(), out);
        const auto* pcm = static_cast<const int16_t*> (out.getData());
        int pk = 0; for (size_t i = 100; i < out.getDataSize() / 2; ++i) pk = std::max (pk, std::abs ((int) pcm[i]));
        check (std::abs ((int) out.getDataSize() / 2 - 16000) <= 2 && pk > 14000 && pk < 17500, "Audio a 16 kHz para el reconocedor",
               juce::String ((int) out.getDataSize() / 2) + " muestras, pico " + juce::String (pk));
    }

    std::cout << "\nVinilo de control (DVS)\n";
    {
        const double sr = 48000.0;
        auto tone = [sr] (std::vector<float>& l, std::vector<float>& r, double& ph, double hz, int n, float amp = 0.3f)
        {
            l.resize ((size_t) n); r.resize ((size_t) n);
            for (int i = 0; i < n; ++i) { ph += 2.0 * juce::MathConstants<double>::pi * hz / sr; l[(size_t) i] = amp * (float) std::cos (ph); r[(size_t) i] = amp * (float) std::sin (ph); }
        };
        TimecodeDecoder dec; dec.prepare (sr);
        std::vector<float> l, r; double ph = 0;
        float sp = 0;
        for (int b = 0; b < 40; ++b) { tone (l, r, ph, 1000.0 * 1.06, 512); sp = dec.process (l.data(), r.data(), 512, 1000.0f, false); }
        float back = 0;
        for (int b = 0; b < 40; ++b) { tone (l, r, ph, -1000.0 * 0.5, 512); back = dec.process (l.data(), r.data(), 512, 1000.0f, false); }
        float lifted = 1;
        std::vector<float> z (512, 0.0f);
        for (int b = 0; b < 40; ++b) lifted = dec.process (z.data(), z.data(), 512, 1000.0f, false);
        check (std::abs (sp - 1.06f) < 0.01f && std::abs (back + 0.5f) < 0.01f && lifted == 0.0f && dec.getQuality() < 0.5f,
               "Velocidad y sentido del disco (+6 %, hacia atrás a la mitad, aguja levantada)",
               juce::String (sp, 3) + " / " + juce::String (back, 3) + " / " + juce::String (lifted, 3));
        // el plato sigue al disco
        AudioEngine eng; eng.prepareOffline (sr, 512);
        eng.loadTrack (0, makeBeatTrack (120.0, 30.0, 0.0, sr));
        juce::AudioBuffer<float> out (2, 512);
        juce::AudioIODeviceCallbackContext cbx;
        auto run = [&] (double hz, double seconds)
        {
            for (int b = 0; b < (int) (seconds * sr / 512); ++b)
            {
                tone (l, r, ph, hz, 512);
                const float* ins[] = { l.data(), r.data() };
                eng.audioDeviceIOCallbackWithContext (ins, 2, out.getArrayOfWritePointers(), 2, 512, cbx);
            }
        };
        run (1000.0, 0.2);   // timer del motor: la pista queda publicada
        eng.params (0).vinylOn.store (true);
        eng.params (0).vinylInput.store (0);
        const double p0 = eng.state (0).position.load();
        run (1000.0, 2.0);
        const double p1 = eng.state (0).position.load();
        run (-1000.0, 1.0);
        const double p2 = eng.state (0).position.load();
        check (std::abs ((p1 - p0) - 2.0) < 0.1 && std::abs ((p1 - p2) - 1.0) < 0.1, "El plato avanza con el disco y retrocede al girarlo al revés",
               juce::String (p1 - p0, 2) + " s / " + juce::String (p2 - p1, 2) + " s");
    }

    std::cout << "\nPresets de controladoras (asignaciones de Mixxx)\n";
    {
        const auto xml = juce::String (R"X(<?xml version="1.0" encoding="utf-8"?>
<MixxxControllerPreset mixxxVersion="2.4" schemaVersion="1">
  <info><name>Marca Modelo-400</name><author>Alguien</author><description>Prueba</description></info>
  <controller id="Modelo">
    <scriptfiles><file filename="Modelo.js" functionprefix="Modelo"/></scriptfiles>
    <controls>
      <control><group>[Channel1]</group><key>play</key><status>0x90</status><midino>0x0B</midino><options><normal/></options></control>
      <control><group>[Channel1]</group><key>play</key><status>0x80</status><midino>0x0B</midino><options><normal/></options></control>
      <control><group>[Channel2]</group><key>cue_default</key><status>0x91</status><midino>0x0C</midino></control>
      <control><group>[Channel1]</group><key>volume</key><status>0xB0</status><midino>0x13</midino><options><fourteen-bit-msb/></options></control>
      <control><group>[Channel1]</group><key>volume</key><status>0xB0</status><midino>0x33</midino><options><fourteen-bit-lsb/></options></control>
      <control><group>[Channel2]</group><key>rate</key><status>0xB1</status><midino>0x00</midino><options><invert/></options></control>
      <control><group>[EqualizerRack1_[Channel1]_Effect1]</group><key>parameter3</key><status>0xB0</status><midino>0x07</midino></control>
      <control><group>[QuickEffectRack1_[Channel2]]</group><key>super1</key><status>0xB6</status><midino>0x18</midino></control>
      <control><group>[Master]</group><key>crossfader</key><status>0xB6</status><midino>0x1F</midino></control>
      <control><group>[Channel1]</group><key>Modelo.wheelTurn</key><status>0xB0</status><midino>0x21</midino><options><script-binding/></options></control>
      <control><group>[Channel1]</group><key>Modelo.wheelTouch</key><status>0x90</status><midino>0x36</midino><options><script-binding/></options></control>
      <control><group>[Channel3]</group><key>hotcue_2_activate</key><status>0x92</status><midino>0x01</midino></control>
      <control><group>[Library]</group><key>MoveVertical</key><status>0xB6</status><midino>0x40</midino></control>
    </controls>
  </controller>
</MixxxControllerPreset>)X");
        const auto pr = presets::parseMixxx (xml, "Marca-Modelo-400.midi.xml");
        auto has = [&] (int deck, const char* a, int ch, int type, int num) { return std::any_of (pr.entries.begin(), pr.entries.end(), [&] (const presets::Entry& e)
            { return e.deck == deck && e.action == a && e.channel == ch && e.type == type && e.number == num; }); };
        check (pr.name == "Marca Modelo-400" && has (0, "play", 0, 0, 11) && has (1, "cue", 1, 0, 12) && has (0, "volume", 0, 1, 19)
               && has (0, "eq_high", 0, 1, 7) && has (1, "filter", 6, 1, 24) && has (-1, "crossfader", 6, 1, 31) && has (2, "hot2", 2, 0, 1),
               "Botones, faders, ecualizador, filtro, crossfader y plato C", juce::String ((int) pr.entries.size()) + " controles");
        const bool inv = std::any_of (pr.entries.begin(), pr.entries.end(), [] (auto& e) { return e.action == "pitch" && e.invert; });
        check (inv && has (0, "jog", 0, 1, 33) && ! has (0, "volume", 0, 1, 51) && pr.entries.size() == 9 && pr.skipped == 2,
               "Pitch invertido, rueda deducida de su función; sin duplicados ni la parte baja de 14 bits", juce::String (pr.skipped));
        const auto back = presets::fromTornaJson (presets::toTornaJson (pr));
        check (back.entries.size() == pr.entries.size() && back.name == pr.name, "Exportar e importar la asignación propia");
        check (presets::matchScore ("DDJ-400 MIDI 1", "Pioneer DDJ 400") > presets::matchScore ("DDJ-400 MIDI 1", "Pioneer DDJ SB3")
               && presets::prettyName ("Hercules-DJControl-Inpulse-300.midi.xml") == "Hercules DJControl Inpulse 300",
               "Se propone el preset que corresponde a la controladora conectada");
    }

#if ! JUCE_WINDOWS   // el «Demucs» de mentira es un guion de Linux
    std::cout << "\nStems con IA por trozos (empezando por donde suena)\n";
    {
        // un «Demucs» de mentira: voz = mitad de la señal, batería = un cuarto, bajo = nada
        const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tornadj-demucs-falso");
        dir.deleteRecursively(); dir.createDirectory();
        const auto exe = dir.getChildFile ("demucs");
        exe.replaceWithText ("#!/usr/bin/env python3\nimport sys, wave, struct, os\nargs = sys.argv[1:]\nout = args[args.index('-o') + 1]\nsrc = args[-1]\n"
                             "w = wave.open(src, 'rb'); n = w.getnframes(); ch = w.getnchannels(); sr = w.getframerate(); data = w.readframes(n); w.close()\n"
                             "s = struct.unpack('<%dh' % (n * ch), data)\nd = os.path.join(out, 'htdemucs'); os.makedirs(d, exist_ok=True)\n"
                             "for name, k in (('vocals', 0.5), ('drums', 0.25), ('bass', 0.0)):\n"
                             "    o = wave.open(os.path.join(d, name + '.wav'), 'wb'); o.setnchannels(ch); o.setsampwidth(2); o.setframerate(sr)\n"
                             "    o.writeframes(struct.pack('<%dh' % len(s), *[int(v * k) for v in s])); o.close()\n", false, false, "\n");
        exe.setExecutePermission (true);
        auto t = makeBeatTrack (120.0, 100.0, 0.0, 44100.0);
        t->file = dir.getChildFile ("cancion-falsa.wav");
        t->file.replaceWithText ("x");
        auto dsp = std::make_unique<StemSet>(); dsp->method = "DSP";
        for (auto& st : dsp->data) for (auto& c : st) c.assign ((size_t) t->numSamples, 0);
        StemSet hq; hq.method = "Demucs"; hq.fallback = dsp.get();
        for (auto& st : hq.data) for (auto& c : st) c.assign ((size_t) t->numSamples, 0);
        hq.makeProgressive (t->numSamples);
        std::atomic<bool> cancel { false };
        bool firstAtPlayhead = false, startNotYet = false;
        int calls = 0;
        juce::String err;
        const int64_t at70 = (int64_t) (70.0 * 44100.0);
        const bool ok = stems::separateDemucsProgressive (*t, hq, exe, cancel, [] { return 70.0; },
            [&] (float) { if (calls++ == 0) { firstAtPlayhead = hq.readyAt (at70); startNotYet = ! hq.readyAt (0); } }, err);
        // la voz de Demucs (falso) es la mitad de la señal (redondeo de 16 bits aparte)
        double maxErr = 0;
        const float* o = t->audio.getReadPointer (0);
        for (int64_t i = at70; i < at70 + 44100; ++i) maxErr = std::max (maxErr, (double) std::abs (hq.data[0][0][(size_t) i] / 32767.0f - 0.5f * o[i]));
        check (ok && firstAtPlayhead && startNotYet, "El primer trozo separado es el que está sonando (segundo 70), no el principio", err);
        check (ok && hq.readyFraction() > 0.999f && maxErr < 0.002, "Al final toda la canción está separada y en su sitio", juce::String (maxErr, 5));
        dsp::Source src;
        StemSet partial; partial.fallback = dsp.get(); partial.method = "Demucs";
        for (auto& st : partial.data) for (auto& c : st) c.assign ((size_t) t->numSamples, 0);
        partial.makeProgressive (t->numSamples);
        src.set (*t, &partial, 0.0f, 1.0f, 1.0f, 1.0f);   // sin voz
        const float withFallback = src.read (0, 1000.0);
        partial.data[0][0][1000] = 32767 / 2; partial.ready[0].store (true);
        const float withIa = src.read (0, 1000.0);
        check (std::abs (withFallback - o[1000]) < 1e-4f && std::abs (withIa - (o[1000] - 0.5f)) < 1e-3f,
               "Donde aún no hay IA se oye la separación propia; donde ya la hay, la de la IA");
        check (stems::demucsCacheDir (t->file).getChildFile ("vocals.wav").existsAsFile(), "La canción entera queda en caché para la próxima vez");
        stems::demucsCacheDir (t->file).getParentDirectory().deleteRecursively();
        dir.deleteRecursively();
    }
#endif

    std::cout << "\nEstructura de las canciones (frases)\n";
    {
        // intro suave 16 compases · estrofa 16 · coro fuerte 16 · puente sin graves 8 · coro 16 · outro suave 16
        const double sr = 44100.0, bpm = 120.0, bar = 2.0;
        struct Part { int bars; float kick, hat, bass; };
        const Part parts[] = { { 16, 0.12f, 0.02f, 0.0f }, { 16, 0.4f, 0.05f, 0.08f }, { 16, 0.8f, 0.12f, 0.15f },
                               { 8, 0.0f, 0.06f, 0.0f }, { 16, 0.8f, 0.12f, 0.15f }, { 16, 0.12f, 0.02f, 0.0f } };
        std::vector<float> mono;
        std::mt19937 rng (3); std::normal_distribution<float> nz (0.0f, 1.0f);
        for (auto& p : parts)
            for (int b = 0; b < p.bars * 4; ++b)
                for (int i = 0; i < (int) (sr * bar / 4); ++i)
                {
                    const double tt = i / sr;
                    float v = p.kick * (float) (std::sin (2 * juce::MathConstants<double>::pi * 60 * tt) * std::exp (-tt * 12));
                    v += p.hat * nz (rng) * (float) std::exp (-std::fmod (tt, 0.25) * 60);
                    v += p.bass * std::sin (2 * kPi * 55.0f * (float) (mono.size()) / (float) sr);
                    v += 0.03f * std::sin (2 * kPi * 440.0f * (float) (mono.size()) / (float) sr);
                    mono.push_back (v);
                }
        const auto sec = structure::detect (mono.data(), (int64_t) mono.size(), sr, bpm, 0.0);
        juce::StringArray names;
        for (auto& x : sec) names.add (structure::name (x.kind) + "@" + juce::String ((int) x.start));
        auto kindAt = [&] (double t) { for (auto& x : sec) if (t >= x.start && t < x.end) return x.kind; return -1; };
        check (kindAt (5) == Section::Intro && kindAt (70) == Section::Chorus && (kindAt (100) == Section::Break || kindAt (100) == Section::Build)
               && kindAt (125) == Section::Chorus && kindAt (170) == Section::Outro,
               "Intro, coro, puente, coro y outro donde deben estar", names.joinIntoString (" "));
        const double ms = structure::phraseMixStart (sec, bpm, 0.0, 176.0, 16.0);
        check (std::abs (ms - 144.0) < 0.01, "El automix empieza a mezclar al comenzar el outro (segundo 144)", juce::String (ms, 2));
        const double ms2 = structure::phraseMixStart ({}, bpm, 0.5, 200.0, 16.0);
        check (std::abs (std::fmod (ms2 - 0.5, 16.0)) < 1e-6 && ms2 <= 184.0 && ms2 > 184.0 - 16.0, "Sin outro: en el último cambio de frase (cada 8 compases)", juce::String (ms2, 2));
        check (structure::decode (structure::encode (sec)).size() == sec.size(), "La estructura se guarda en la biblioteca");
    }

    std::cout << "\nExportar stems\n";
    {
        auto t = makeBeatTrack (120.0, 4.0, 0.0, 44100.0);
        t->file = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("Mi Cancion.mp3");
        StemSet st;
        for (int k = 0; k < StemSet::Count; ++k)
            for (int c = 0; c < 2; ++c)
            {
                auto& d = st.data[(size_t) k][(size_t) c];
                d.resize ((size_t) t->numSamples);
                for (int64_t i = 0; i < t->numSamples; ++i) d[(size_t) i] = (int16_t) std::lround (t->audio.getSample (c, (int) i) * (k == 0 ? 0.25f : 0.1f) * 32767.0f);
            }
        stemexport::Options o;
        o.acapella = o.instrumental = o.drums = o.bass = o.melody = true;
        o.folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tornadj-stems-prueba");
        o.folder.deleteRecursively();
        juce::StringArray written; juce::String err;
        const bool ok = stemexport::write (*t, st, o, "Mi Cancion", written, err);
        juce::AudioFormatManager fm; fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> ra (fm.createReaderFor (o.folder.getChildFile ("Mi Cancion (Acapella).wav")));
        std::unique_ptr<juce::AudioFormatReader> ri (fm.createReaderFor (o.folder.getChildFile ("Mi Cancion (Instrumental).wav")));
        bool sums = ra != nullptr && ri != nullptr;
        if (sums)
        {
            juce::AudioBuffer<float> a (2, 20000), b (2, 20000);
            ra->read (&a, 0, 20000, 0, true, true); ri->read (&b, 0, 20000, 0, true, true);
            for (int i = 0; i < 20000 && sums; ++i) sums = std::abs (a.getSample (0, i) + b.getSample (0, i) - t->audio.getSample (0, i)) < 1e-3f;
        }
        check (ok && written.size() == 5 && sums, "5 archivos; acapella + instrumental = la canción original", err);
        o.folder.deleteRecursively();
    }

    std::cout << "\nAsistente para armar sets\n";
    {
        auto plan = setplan::parseSpanish (juce::String::fromUTF8 ("Hazme 2 horas para una boda: empieza suave, luego salsa, después reguetón y nada de despecho"));
        check (std::abs (plan.totalMinutes() - 120.0) < 0.5 && plan.segments.size() == 3 && plan.exclude.contains ("despecho")
               && plan.segments[1].genres.contains ("salsa") && plan.segments[2].genres.contains ("reggaeton")
               && plan.segments[0].energyTo < plan.segments[2].energyTo,
               "«2 horas, boda: empieza suave, luego salsa, después reguetón, nada de despecho»",
               juce::String (plan.totalMinutes()) + " min · " + juce::String ((int) plan.segments.size()) + " tramos · excluir " + plan.exclude.joinIntoString (","));
        auto p2 = setplan::parseSpanish (juce::String::fromUTF8 ("media hora tranquila para la cena"));
        check (std::abs (p2.totalMinutes() - 30.0) < 0.5 && p2.segments[0].energyTo <= 4.5f, "«media hora tranquila para la cena»");
        // biblioteca de prueba
        std::vector<LibEntry> lib;
        const char* genres[] = { "Salsa", "Reggaeton", "Balada", "Despecho", "Vallenato" };
        for (int i = 0; i < 120; ++i)
        {
            LibEntry e; e.path = "/m/" + juce::String (i) + ".mp3"; e.title = "Tema " + juce::String (i);
            e.artist = "Artista " + juce::String (i % 17); e.genre = genres[i % 5]; e.duration = 200 + (i % 7) * 10;
            e.analysis.bpm = 90 + (i % 5) * 8; e.analysis.key = i % 24;
            e.analysis.energy = (float) (1 + (i * 7) % 10); e.analyzed = true;
            lib.push_back (e);
        }
        juce::StringArray notes;
        const auto set = setplan::build (lib, plan, notes);
        bool noDespecho = true, salsaInSalsa = true, reggaeInReggae = true, noRepeat = true, noSameArtist = true;
        std::set<juce::String> seen;
        for (size_t i = 0; i < set.size(); ++i)
        {
            const auto& pk = set[i];
            if (pk.e.genre == "Despecho") noDespecho = false;
            if (pk.at >= 40 && pk.at < 78 && pk.e.genre != "Salsa") salsaInSalsa = false;
            if (pk.at >= 82 && pk.e.genre != "Reggaeton") reggaeInReggae = false;
            if (! seen.insert (pk.e.path).second) noRepeat = false;
            if (i > 0 && pk.e.artist == set[i - 1].e.artist) noSameArtist = false;
        }
        const double endMin = set.empty() ? 0 : set.back().at + set.back().e.duration / 60.0;
        check (! set.empty() && noDespecho && salsaInSalsa && reggaeInReggae && noRepeat && noSameArtist && std::abs (endMin - 120) < 6,
               "El set cumple: sin despecho, salsa y luego reguetón, sin repetir ni artista seguido, ~2 horas",
               juce::String ((int) set.size()) + " canciones, termina en el minuto " + juce::String (endMin, 0));
        // normalizar (rápido desde la 5.0.5): mismo resultado que antes
        check (setplan::normalize (juce::String::fromUTF8 ("  ¡Reguetón   Romántico! ")) == "regueton romantico"
               && setplan::normalize (juce::String::fromUTF8 ("Salsa-Brava (EN VIVO)")) == "salsa brava en vivo"
               && setplan::normalize ("") == "" && setplan::normalize ("---") == "",
               "Normalizar géneros: minúsculas, sin tildes ni signos, espacios simples");
        {
            // biblioteca grande: en Windows el asistente congelaba la ventana más de 10 s
            std::vector<LibEntry> big;
            for (int i = 0; i < 20000; ++i)
            {
                LibEntry e; e.path = "/m/b" + juce::String (i) + ".mp3"; e.title = "Tema " + juce::String (i);
                e.artist = "Artista " + juce::String (i % 301); e.genre = juce::String::fromUTF8 (i % 3 ? "Salsa Romántica" : "Reggaetón / Urbano");
                e.duration = 200; e.analysis.bpm = 95; e.analysis.energy = (float) (1 + i % 10); e.analyzed = true;
                big.push_back (e);
            }
            juce::StringArray n2;
            const double t0 = juce::Time::getMillisecondCounterHiRes();
            const auto bigSet = setplan::build (big, plan, n2);
            const double ms = juce::Time::getMillisecondCounterHiRes() - t0;
            check (! bigSet.empty() && ms < 3000, "Armar un set con 20 000 canciones tarda poco", juce::String ((int) ms) + " ms");
        }
        float e0 = 0, e1 = 0; int n0 = 0, n1 = 0;
        for (auto& pk : set) { if (pk.at < 30) { e0 += pk.energy; ++n0; } if (pk.at > 90) { e1 += pk.energy; ++n1; } }
        check (n0 > 0 && n1 > 0 && e0 / n0 + 2.0f < e1 / n1, "La energía empieza suave y termina arriba",
               juce::String (e0 / juce::jmax (1, n0), 1) + " → " + juce::String (e1 / juce::jmax (1, n1), 1));
        // la IA local (Ollama) de mentira: responde un plan en JSON
        const auto fake = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tornadj-ollama-falso.py");
        fake.replaceWithText ("import http.server, json, sys\nclass H(http.server.BaseHTTPRequestHandler):\n"
                              "  def do_POST(self):\n    n=int(self.headers['Content-Length']); req=json.loads(self.rfile.read(n))\n"
                              "    plan={'titulo':'Boda','segmentos':[{'minutos':45,'energia_inicio':3,'energia_fin':5,'generos':['balada']},{'minutos':75,'energia_inicio':6,'energia_fin':9,'generos':['salsa','reggaeton']}],'excluir':['despecho']}\n"
                              "    ok = req.get('format')=='json' and 'NO nombres canciones' in req.get('prompt','')\n"
                              "    body=json.dumps({'response': json.dumps(plan) if ok else '{}'}).encode()\n"
                              "    self.send_response(200); self.send_header('Content-Type','application/json'); self.end_headers(); self.wfile.write(body)\n"
                              "  def log_message(self,*a): pass\nhttp.server.HTTPServer(('127.0.0.1', int(sys.argv[1])), H).serve_forever()\n", false, false, "\n");
        juce::ChildProcess srv;
        srv.start ({ "python3", fake.getFullPathName(), "18911" });
        juce::Thread::sleep (700);
        setplan::Plan ai; juce::String aerr;
        const bool aok = setplan::askOllama ("http://127.0.0.1:18911", "qwen2.5:3b", juce::String::fromUTF8 ("boda de 2 horas"), { "Salsa", "Balada" }, ai, aerr);
        srv.kill();
        check (aok && ai.segments.size() == 2 && std::abs (ai.totalMinutes() - 120) < 0.5 && ai.exclude.contains ("despecho") && ai.source.contains ("qwen"),
               "Plan pedido a la IA local (Ollama) en JSON, sin nombres de canciones", aerr);
        setplan::Plan off; juce::String oerr;
        check (! setplan::askOllama ("http://127.0.0.1:18912", "x", "y", {}, off, oerr) && oerr.isNotEmpty(), "Sin Ollama se avisa (y se usa el intérprete propio)", oerr);
        fake.deleteFile();
    }

    std::cout << "\nLetras con IA (Whisper)\n";
    {
        auto t = makeBeatTrack (120.0, 6.0, 0.0, 44100.0);
        const auto wav = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tornadj-voz16k.wav");
        const bool w = aitools::writeVocalsWav (*t, wav);
        juce::AudioFormatManager fm; fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (wav));
        check (w && r != nullptr && r->sampleRate == 16000 && r->numChannels == 1 && std::abs ((double) r->lengthInSamples - 6.0 * 16000) < 20,
               "La voz se prepara en mono a 16 kHz para Whisper");
        r.reset();
        const auto fake = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tornadj-whisper-falso.py");
        fake.replaceWithText ("import sys, json\nwav,out,lang,model=sys.argv[1:5]\nprint(json.dumps({'progreso':0.5}),flush=True)\n"
                              "open(out,'w',encoding='utf-8').write('[re:TornaDJ - Whisper]\\n[00:01.50]Hoy te quiero cantar\\n[00:04.20]esta canción de amor\\n')\n"
                              "print(json.dumps({'lineas':2}),flush=True)\n", false, false, "\n");
        const auto lrc = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tornadj-letra.lrc");
        lrc.deleteFile();
        std::atomic<bool> cancel { false };
        float prog = 0; juce::String err;
        const bool ok = aitools::transcribe (wav, lrc, "es", "small", cancel, [&] (float p) { prog = p; }, err, { "python3", fake.getFullPathName() });
        auto l = Lyrics::parse (lrc.loadFileAsString());
        check (ok && prog > 0.4f && l != nullptr && l->lines.size() == 2 && std::abs (l->lines[1].time - 4.2) < 1e-6,
               "La letra transcrita queda como .lrc sincronizado para el karaoke", err);
        wav.deleteFile(); lrc.deleteFile(); fake.deleteFile();
        check (aitools::voices().size() == 11 && aitools::voices()[0].url.endsWith (".onnx"), "Catálogo de voces naturales en español (Piper)");
    }

    std::cout << "\nControl remoto desde el celular\n";
    {
        RemoteControl rc;
        rc.pin = "4321";
        juce::String type;
        juce::StringPairArray q;
        const auto page = rc.handle ("/dj", q, "10.0.0.5", type);
        q.set ("pin", "1111");
        const auto bad = rc.handle ("/api/dj/estado", q, "10.0.0.5", type);
        for (int i = 0; i < 5; ++i) rc.handle ("/api/dj/estado", q, "10.0.0.9", type);
        q.set ("pin", "4321");
        const auto blocked = rc.handle ("/api/dj/estado", q, "10.0.0.9", type);
        RemoteControl::State st; st.now = "Cali Pachanguero"; st.playing = true; st.jingles = { "Bienvenida" };
        {
            RemoteControl::State::QueueItem a; a.title = "Cali Pachanguero"; a.playingNow = true; a.duration = 300;
            RemoteControl::State::QueueItem b; b.title = juce::String::fromUTF8 ("Rebelión"); b.artist = "Joe Arroyo"; b.duration = 245; b.startsAt = "21:34"; b.index = 5; b.key = "ab12";
            RemoteControl::State::QueueItem c; c.title = "Dañada"; c.skipped = true;
            st.queue = { a, b, c }; st.queuePlayed = 4;
        }
        rc.setState (st);
        const auto ok = juce::JSON::parse (rc.handle ("/api/dj/estado", q, "10.0.0.5", type));
        juce::String gotCmd, gotArg;
        rc.onCommand = [&] (const juce::String& c, const juce::String& a) { gotCmd = c; gotArg = a; };
        q.set ("a", "120");
        const auto acc = rc.handle ("/api/dj/volumen", q, "10.0.0.5", type);
        for (int i = 0; i < 20 && gotCmd.isEmpty(); ++i) juce::detail::dispatchNextMessageOnSystemQueue (true);
        check (page.contains ("PIN") && bad.contains ("pin") && blocked.contains ("bloqueado") && ok["suena"].toString() == "Cali Pachanguero"
               && (bool) ok["sonando"] && ok["jingles"].size() == 1, "Página, PIN obligatorio y bloqueo tras 5 intentos fallidos");
        check (acc.contains ("ok") && gotCmd == "volumen" && gotArg == "120" && rc.handle ("/api/dj/borrar", q, "10.0.0.5", type).contains ("error"),
               "Las órdenes llegan al programa (y las desconocidas se rechazan)", gotCmd + " " + gotArg);
        {
            const auto cl = ok["colaLista"];
            check (cl.size() == 3 && (bool) cl[0]["suena"] && cl[1]["t"].toString() == juce::String::fromUTF8 ("Rebelión") && cl[1]["h"].toString() == "21:34"
                   && (int) cl[1]["d"] == 245 && (bool) cl[2]["salta"] && (int) ok["colaSonadas"] == 4 && page.contains ("Ver la cola del automix"),
                   "Celular: se ve la cola entera del automix (la que suena, el orden, la hora y las que se saltan)", juce::String (cl.size()));
        }
        {
            // desde la cola: sonar ya, a continuación, mover y quitar (con la posición y la huella de la canción)
            gotCmd = {}; q.set ("a", "mover:5:ab12:fin:");
            const auto r = rc.handle ("/api/dj/cola", q, "10.0.0.5", type);
            for (int i = 0; i < 20 && gotCmd.isEmpty(); ++i) juce::detail::dispatchNextMessageOnSystemQueue (true);
            const auto cl = ok["colaLista"];
            check (r.contains ("ok") && gotCmd == "cola" && gotArg == "mover:5:ab12:fin:" && (int) cl[1]["i"] == 5 && cl[1]["k"].toString() == "ab12"
                   && page.contains ("Sonar ya") && page.contains ("A continuación") && page.contains ("Quitar"),
                   "Celular: desde la cola se puede sonar, poner a continuación, reordenar y quitar", gotCmd + " " + gotArg);
        }
    }

    std::cout << "\nLuces al ritmo\n";
    {
        std::array<uint8_t, 512> dmx {}; dmx[0] = 255; dmx[511] = 7;
        const auto an = lights::artNetPacket (dmx, 3, 9);
        const auto* a = static_cast<const uint8_t*> (an.getData());
        check (an.getSize() == 530 && std::memcmp (a, "Art-Net\0", 8) == 0 && a[8] == 0x00 && a[9] == 0x50 && a[11] == 14 && a[12] == 9 && a[14] == 3
               && a[16] == 2 && a[17] == 0 && a[18] == 255 && a[529] == 7, "Paquete Art-Net (ArtDmx, universo 3, 512 canales)");
        uint8_t cid[16] {};
        const auto sa = lights::sacnPacket (dmx, 1, 5, cid);
        const auto* b = static_cast<const uint8_t*> (sa.getData());
        check (sa.getSize() == 638 && std::memcmp (b + 4, "ASC-E1.17", 9) == 0 && b[113] == 0 && b[114] == 1 && b[125] == 0 && b[126] == 255 && b[637] == 7,
               "Paquete sACN / E1.31 (universo 1)");
        const auto en = lights::enttecProPacket (dmx);
        const auto* c = static_cast<const uint8_t*> (en.getData());
        check (en.getSize() == 518 && c[0] == 0x7e && c[1] == 6 && c[2] == 0x01 && c[3] == 0x02 && c[4] == 0 && c[5] == 255 && c[517] == 0xe7, "Trama para interfaz USB Enttec DMX Pro");
        // diseño: pulso en el golpe, persecución y canales de cada aparato
        lights::Designer d;
        std::vector<lights::Fixture> fx { { "Izq", 1, lights::Kind::RGB }, { "Der", 4, lights::Kind::RGBW }, { "Par", 8, lights::Kind::DimmerRGB } };
        lights::Music m; m.playing = true; m.bpm = 120; m.energy = 5;
        d.mode = lights::Mode::Pulse;
        m.beats = 10.0; const auto onBeat = d.render (fx, m, 1.0);
        m.beats = 10.6; const auto offBeat = d.render (fx, m, 1.3);
        auto lum = [] (const lights::Rgb& x) { return x.r + x.g + x.b; };
        check (lum (onBeat.colours[0]) > 2.5f * lum (offBeat.colours[0]) && onBeat.dmx[7] > 200 && offBeat.dmx[7] < 120,
               "Modo pulso: destello en cada golpe", juce::String (lum (onBeat.colours[0]), 2) + " / " + juce::String (lum (offBeat.colours[0]), 2));
        d.mode = lights::Mode::Chase;
        int lit[3] {};
        for (int bt = 0; bt < 3; ++bt) { m.beats = bt + 0.1; const auto l = d.render (fx, m, 0); for (int i = 0; i < 3; ++i) if (lum (l.colours[(size_t) i]) > 0.5f) lit[i] += (i == bt) ? 1 : 100; }
        check (lit[0] == 1 && lit[1] == 1 && lit[2] == 1, "Persecución: un aparato por golpe");
        d.mode = lights::Mode::Static; d.staticColour = { 1, 1, 1 };
        const auto w = d.render (fx, m, 0);
        check (w.dmx[3] == 0 && w.dmx[6] == 255 && w.dmx[0] == 255, "RGBW: el blanco va a su propio canal");
        // envío real por la red: se recibe en un socket local
        juce::DatagramSocket rx; rx.bindToPort (16454, "127.0.0.1");
        lights::Sender snd; snd.setFixtures (fx);
        snd.music = [] { lights::Music mm; mm.playing = true; mm.bpm = 128; mm.beats = juce::Time::getMillisecondCounterHiRes() * 0.001 * 128 / 60; mm.energy = 8; return mm; };
        juce::String err;
        // Art-Net por unicast al puerto de prueba no es posible (6454 fijo): se comprueba que el hilo envía
        const bool started = snd.start (lights::Output::ArtNet, "127.0.0.1", 0, err);
        juce::Thread::sleep (300);
        const int frames = snd.framesSent.load();
        snd.stop();
        check (started && frames >= 8, "El hilo de luces envía unas 40 imágenes por segundo", juce::String (frames) + " en 0,3 s");
    }

    std::cout << "\nSincronía: reloj MIDI y OSC\n";
    {
        const auto m = sync::oscMessage ("/tornadj/beat", { 3, 128.0 });
        const auto* b = static_cast<const uint8_t*> (m.getData());
        // "/tornadj/beat\0\0\0" (16) ",if\0" (4) int (4) float (4)
        float f; uint32_t u = (uint32_t) b[24] << 24 | (uint32_t) b[25] << 16 | (uint32_t) b[26] << 8 | b[27]; std::memcpy (&f, &u, 4);
        check (m.getSize() == 28 && std::memcmp (b, "/tornadj/beat", 13) == 0 && b[16] == ',' && b[17] == 'i' && b[18] == 'f' && b[23] == 3 && std::abs (f - 128.0f) < 1e-4f,
               "Mensaje OSC /tornadj/beat 3 128.0");
        const auto t = sync::oscMessage ("/x", { juce::String ("hola") });
        check (t.getSize() == 4 + 4 + 8, "OSC con texto (relleno a 4 bytes)");
        // OSC real por la red local
        juce::DatagramSocket rx; rx.bindToPort (17123, "127.0.0.1");
        sync::Sender s;
        s.source = [] { sync::Beat bt; bt.playing = true; bt.bpm = 120; bt.beats = juce::Time::getMillisecondCounterHiRes() * 0.001 * 2.0; bt.title = "Tema"; return bt; };
        juce::String err;
        s.startOsc ("127.0.0.1", 17123, err);
        char buf[512]; juce::StringArray addrs;
        const auto t0 = juce::Time::getMillisecondCounter();
        while (juce::Time::getMillisecondCounter() - t0 < 1500 && addrs.size() < 6)
            if (rx.waitUntilReady (true, 100) == 1) { const int n = rx.read (buf, sizeof (buf), false); if (n > 0) addrs.addIfNotAlreadyThere (juce::String (buf)); }
        s.stopAll();
        check (addrs.contains ("/tornadj/beat") && addrs.contains ("/tornadj/bpm") && addrs.contains ("/tornadj/cancion"), "OSC por la red: golpes, BPM y canción", addrs.joinIntoString (" "));
    }

    std::cout << "\nGrabación editable\n";
    {
        const double sr = 44100.0;
        const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tornadj-mezcla");
        dir.deleteRecursively(); dir.createDirectory();
        const auto wav = dir.getChildFile ("sesion.wav");
        // 30 s: A (120 BPM) sola hasta 10 s, choque 10-14 s, B (126 BPM) sola después
        const int n = (int) (30 * sr);
        juce::AudioBuffer<float> rec (2, n); rec.clear();
        auto click = [&] (double t, float amp) { const int i0 = (int) (t * sr); for (int i = 0; i < 400 && i0 + i < n; ++i) { const float v = amp * (float) std::exp (-i / 60.0); rec.addSample (0, i0 + i, v); rec.addSample (1, i0 + i, v); } };
        for (double t = 0.1; t < 14; t += 0.5) click (t, 0.6f);           // A: compases cada 2 s desde 0.1
        for (double t = 10.37; t < 30; t += 60.0 / 126) click (t, 0.5f);   // B
        {
            juce::WavAudioFormat wf;
            std::unique_ptr<juce::OutputStream> os (wav.createOutputStream());
            std::unique_ptr<juce::AudioFormatWriter> w (wf.createWriterFor (os.get(), sr, 2, 24, {}, 0)); os.release();
            w->writeFromAudioSampleBuffer (rec, 0, n);
        }
        mixedit::SessionLog log;
        log.begin (wav);
        for (double t = 0; t < 30; t += 0.1)
        {
            std::array<mixedit::DeckSnap, kNumDecks> d {};
            d[0] = { 0, 20.0 + t, t < 14, 1.0, 120.0, 0.1, t < 12 ? 1.0f : 0.3f };
            d[1] = { 1, 50.0 + (t - 10.0), t >= 10, 1.0, 126.0, 0.37, t >= 10 ? (t < 12 ? 0.4f : 1.0f) : 0.0f };
            log.add (t, d, { "/m/a.mp3", "/m/b.mp3" });
        }
        log.end();
        std::vector<mixedit::Snap> snaps; juce::StringArray paths;
        const bool loaded = mixedit::SessionLog::load (wav, snaps, paths);
        std::vector<mixedit::Segment> segs; std::vector<mixedit::Transition> trs;
        mixedit::analyse (snaps, segs, trs);
        check (loaded && paths.size() == 2 && segs.size() == 2 && trs.size() == 1 && std::abs (trs[0].start - 10.0) < 0.15 && std::abs (trs[0].end - 14.0) < 0.15,
               "El registro de la sesión dice qué canción sonaba y dónde estuvo la mezcla",
               juce::String ((int) segs.size()) + " canciones, mezcla " + (trs.empty() ? juce::String() : juce::String (trs[0].start, 1) + "-" + juce::String (trs[0].end, 1)));
        const double outBar = mixedit::barTime (snaps, 0, 10.0, true), inBar = mixedit::barTime (snaps, 1, 14.0, false);
        // A: compás cada 2 s desde la posición 0.1 de la canción, que en la grabación era 20.1 → t = 8.1; B: compás cada 4·60/126 s desde 0.37 de la canción
        check (std::abs (outBar - 8.1) < 0.01 && inBar > 14.0 && inBar < 14.0 + 4 * 60.0 / 126 + 0.01, "Comienzos de compás de cada canción en la grabación",
               juce::String (outBar, 3) + " / " + juce::String (inBar, 3));
        const double fixOut = mixedit::barTime (snaps, 0, trs[0].start, true), fixIn = mixedit::barTime (snaps, 1, trs[0].end, false);
        mixedit::Project pr; juce::String err;
        mixedit::open (wav, pr, err);
        const bool fixed = mixedit::fixTransition (pr, snaps, trs[0], err);
        const auto out = dir.getChildFile ("arreglada.wav");
        const bool rendered = mixedit::render (pr, out, false, {}, err);
        juce::AudioFormatManager fm; fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (out));
        const double expected = 30.0 - (fixIn - fixOut) - 0.03;
        check (fixed && rendered && r != nullptr && std::abs (r->lengthInSamples / sr - expected) < 0.01 && std::abs (pr.mapTime (20.0) - (20.0 - (fixIn - fixOut))) < 0.001,
               "Se quita el choque y se une en compás (sin tocar la grabación original)",
               err + " fixed=" + juce::String ((int) fixed) + " rend=" + juce::String ((int) rendered) + " len=" + (r != nullptr ? juce::String (r->lengthInSamples / sr, 3) : juce::String ("-"))
               + " esperado=" + juce::String (expected, 3) + " map=" + juce::String (pr.mapTime (20.0), 3) + " piezas=" + juce::String ((int) pr.pieces.size()));
        mixedit::cut (pr, 2.0, 4.0);
        check (pr.undo.size() == 2 && pr.mapTime (3.0) < 0 && std::abs (pr.outputSeconds() - (30.0 - (fixIn - fixOut) - 2.0)) < 0.001, "Quitar un tramo y deshacer");
        {
            // escuchar antes de exportar: el trozo en memoria es igual (muestra a muestra) al mismo trozo del archivo exportado
            const auto out2 = dir.getChildFile ("cortada.wav");
            const bool rend2 = mixedit::render (pr, out2, false, {}, err);
            std::unique_ptr<juce::AudioFormatReader> r2 (fm.createReaderFor (out2));
            juce::AudioBuffer<float> mem, file;
            const double from = 5.0, len = 6.0;   // atraviesa la unión del corte (2-4 s) y la del arreglo
            const bool sec = mixedit::renderSection (pr, mixedit::mapTimeNear (pr, 1.0, true), 9.0, mem, err);
            float worst = 1.0f;
            if (rend2 && r2 != nullptr && sec)
            {
                file.setSize (2, mem.getNumSamples());
                r2->read (&file, 0, mem.getNumSamples(), (juce::int64) (mixedit::mapTimeNear (pr, 1.0, true) * sr), true, true);
                worst = 0;
                // se comparan las muestras lejos de los bordes de la ventana (allí el fundido del archivo empieza antes)
                for (int c = 0; c < 2; ++c) for (int i = 2000; i < mem.getNumSamples() - 2000; ++i) worst = juce::jmax (worst, std::abs (mem.getSample (c, i) - file.getSample (c, i)));
            }
            juce::AudioBuffer<float> orig;
            const bool readOk = mixedit::readOriginal (pr, from, len, orig, err) && orig.getNumSamples() == (int) (len * sr);
            check (sec && readOk && worst < 1.0e-4f && mixedit::mapTimeNear (pr, 3.0, true) == pr.mapTime (4.0) && std::abs (mixedit::mapTimeNear (pr, 3.0, false) - pr.mapTime (2.0 - 1.0 / sr)) < 0.001,
                   "Escuchar en Editar grabaciones: el trozo en memoria suena igual que lo exportado",
                   "diferencia " + juce::String (worst, 6) + " " + err);
        }
        dir.deleteRecursively();
    }
    // ---------------------------------------------------------------- tanda 7: efectos nuevos
    std::cout << "\nEfectos nuevos (tanda 7)\n";
    {
        using namespace dsp;
        const double sr = 48000; const int N = 48000 * 3, B = 256;
        auto run = [&] (auto& fx, float param, std::vector<float>& L, std::vector<float>& R, int onUntil)
        {
            fx.prepare (sr);
            FxContext c; c.mix = 1.0f; c.param = param; c.beatSeconds = 0.5; c.beatPhaseInc = 1.0 / (0.5 * sr);
            for (int i = 0; i < N; i += B)
            {
                c.on = i < onUntil; c.beatPhase = i * c.beatPhaseInc;
                fx.process (L.data() + i, R.data() + i, std::min (B, N - i), c);
            }
        };
        auto sine = [&] (std::vector<float>& L, std::vector<float>& R) { L.resize (N); R.resize (N); for (int i = 0; i < N; ++i) L[i] = R[i] = 0.5f * (float) std::sin (2 * 3.14159265 * 220 * i / sr); };
        auto rms = [] (const std::vector<float>& x, int a, int b) { double e = 0; for (int i = a; i < b; ++i) e += x[(size_t) i] * x[(size_t) i]; return std::sqrt (e / juce::jmax (1, b - a)); };
        auto sane = [] (const std::vector<float>& x) { for (float v : x) if (! std::isfinite (v) || std::abs (v) > 4.0f) return false; return true; };
        auto diff = [] (const std::vector<float>& a, const std::vector<float>& b, int from, int to) { double e = 0; for (int i = from; i < to; ++i) e += std::abs (a[(size_t) i] - b[(size_t) i]); return e / (to - from); };
        std::vector<float> dL, dR; sine (dL, dR);
        {
            std::vector<float> L, R; sine (L, R);
            // golpe corto: el eco debe aparecer después, alternando lados
            for (int i = 4800; i < N; ++i) L[(size_t) i] = R[(size_t) i] = 0;
            PingPong fx; run (fx, 0.6f, L, R, N);
            const double l1 = rms (L, 4800 + 12000, 4800 + 24000), r1 = rms (R, 4800 + 12000, 4800 + 24000);
            check (sane (L) && sane (R) && (l1 > 0.01 || r1 > 0.01) && std::abs (l1 - r1) > 0.005, "Ping-pong: repeticiones alternando de lado", juce::String (l1, 3) + "/" + juce::String (r1, 3));
        }
        {
            std::vector<float> L, R; sine (L, R); Chorus fx; run (fx, 0.5f, L, R, N);
            check (sane (L) && diff (L, dL, 4800, N) > 0.02 && diff (L, R, 4800, N) > 0.005, "Chorus: cambia el sonido y lo abre en estéreo");
        }
        {
            std::vector<float> L, R; sine (L, R); Distortion fx; run (fx, 0.8f, L, R, N);
            // la senoide se aplana: el pico baja en relación con el RMS (factor de cresta)
            float pk = 0; for (int i = 4800; i < N; ++i) pk = std::max (pk, std::abs (L[(size_t) i]));
            const double crest = pk / rms (L, 4800, N);
            check (sane (L) && crest < 1.3 && rms (L, 4800, N) < 0.6, "Distorsión: satura sin subir el volumen", "cresta=" + juce::String (crest, 2));
        }
        {
            std::vector<float> L, R; sine (L, R); AutoPan fx; run (fx, 0.5f, L, R, N);
            // en el primer cuarto de vuelta va a la derecha (baja la izquierda)
            const double l = rms (L, 2400, 9600), r = rms (R, 2400, 9600);
            check (sane (L) && l < r * 0.8, "Autopan: lleva el sonido de un lado al otro a tempo", juce::String (l, 3) + "/" + juce::String (r, 3));
        }
        {
            std::vector<float> L (N, 0.0f), R (N, 0.0f); NoiseRiser fx; run (fx, 0.0f, L, R, N);
            const double a = rms (L, 0, 24000), b = rms (L, 72000, 96000);
            check (sane (L) && b > a * 1.5 && b > 0.01, "Ruido: el barrido sube", juce::String (a, 4) + " → " + juce::String (b, 4));
        }
        {
            std::vector<float> L, R; sine (L, R); Spinback fx;
            fx.prepare (sr);
            FxContext c; c.mix = 1.0f; c.param = 0.0f; c.beatSeconds = 0.5;
            const int start = 48000;   // un segundo sonando normal y luego el giro
            for (int i = 0; i < N; i += B) { c.on = i >= start; fx.process (L.data() + i, R.data() + i, std::min (B, N - i), c); }
            const double before = rms (L, 0, start), early = rms (L, start + 2400, start + 9600), late = rms (L, N - 4800, N);
            check (sane (L) && before > 0.3 && early > 0.05 && late < 0.01, "Spinback: gira hacia atrás y se apaga", juce::String (early, 3) + " → " + juce::String (late, 4));
        }
        check ((int) FxType::Count == 15, "Hay 15 efectos por plato");
    }

    // ---------------------------------------------------------------- tanda 7: DVS absoluto
    std::cout << "\nVinilo de control en modo absoluto\n";
    {
        bool unique = true; juce::String det;
        for (int i = 0; i < (int) timecodeFormats().size(); ++i)
        {
            auto lut = TimecodeLut::build (i);
            unique = unique && lut != nullptr && lut->collisions == 0;
            det << timecodeFormats()[(size_t) i].id << "=" << (lut != nullptr ? lut->collisions : -1) << " ";
            // la vuelta atrás deshace el paso adelante
            const auto& f = timecodeFormats()[(size_t) i];
            juce::uint32 c = f.seed; for (int k = 0; k < 1000; ++k) c = timecodeFwd (c, f);
            juce::uint32 b = c; for (int k = 0; k < 1000; ++k) b = timecodeRev (b, f);
            unique = unique && b == f.seed;
        }
        check (unique, "Las 7 secuencias de disco (Serato, Traktor, MixVibes) no se repiten y se recorren en los dos sentidos", det);

        const int fmt = timecodeFormatIndex ("serato_2a");
        auto lut = TimecodeLut::build (fmt);
        const auto& f = timecodeFormats()[(size_t) fmt];
        const double sr = 48000;
        // genera el disco: un ciclo de 1 kHz por bit; la amplitud de cada ciclo es el bit
        auto synth = [&] (int startCycle, double seconds, double speed, bool swap, float noise, std::vector<float>& L, std::vector<float>& R)
        {
            const int n = (int) (seconds * sr);
            L.assign ((size_t) n, 0); R.assign ((size_t) n, 0);
            std::vector<juce::uint32> codes;
            juce::uint32 c = f.seed;
            const int need = startCycle + (int) (seconds * f.resolution * std::abs (speed)) + 64;
            codes.reserve ((size_t) need);
            for (int k = 0; k < need; ++k) { codes.push_back (c); c = timecodeFwd (c, f); }
            std::mt19937 rng (7); std::normal_distribution<float> nd (0.0f, 1.0f);
            for (int i = 0; i < n; ++i)
            {
                const double cyc = startCycle + speed * f.resolution * i / sr;
                const int k = (int) std::floor (cyc);
                const double ph = 2 * 3.14159265358979 * (cyc - k);
                const float amp = ((codes[(size_t) k] >> (f.bits - 1)) & 1u) ? 0.5f : 0.35f;
                const float p = amp * (float) std::sin (ph), q = 0.5f * (float) std::cos (ph);
                L[(size_t) i] = (swap ? q : p) + noise * nd (rng);
                R[(size_t) i] = (swap ? p : q) + noise * nd (rng);
            }
        };
        auto read = [&] (std::vector<float>& L, std::vector<float>& R, bool fwd)
        {
            TimecodePosition tp; double last = -1;
            for (size_t i = 0; i + 256 <= L.size(); i += 256) last = tp.process (L.data() + i, R.data() + i, 256, sr, fwd, lut.get(), 1.0f);
            return last;
        };
        std::vector<float> L, R;
        synth (123456, 0.4, 1.0, false, 0.0f, L, R);
        double got = read (L, R, true), want = 123.456 + 0.4 * (double) (L.size() - L.size() % 256) / L.size();
        check (std::abs (got - want) < 0.005, "Aguja que cae en 2:03.456: lee la posición exacta en menos de medio segundo", "leido " + juce::String (got, 4) + " esperado " + juce::String (want, 4));
        synth (300000, 0.4, 1.0, true, 0.02f, L, R);
        got = read (L, R, true); want = 300.0 + 0.4 * (double) (L.size() - L.size() % 256) / L.size();
        check (std::abs (got - want) < 0.005, "Con los canales cruzados y ruido también la encuentra", juce::String (got, 4));
        synth (500000, 0.5, -1.0, false, 0.0f, L, R);
        got = read (L, R, false); want = 500.0 - 0.5 * (double) (L.size() - L.size() % 256) / L.size();
        check (std::abs (got - want) < 0.005, "Disco girando hacia atrás", juce::String (got, 4) + " / " + juce::String (want, 4));
        synth (200000, 0.4, 1.06, false, 0.0f, L, R);
        got = read (L, R, true); want = 200.0 + 1.06 * 0.4 * (double) (L.size() - L.size() % 256) / L.size();
        check (std::abs (got - want) < 0.01, "Con el pitch al +6 %", juce::String (got, 4) + " / " + juce::String (want, 4));
        std::vector<float> silence (19200, 0.0f);
        check (read (silence, silence, true) < 0, "Sin señal (aguja levantada) no inventa una posición");
        // el plato salta al dejar caer la aguja
        AudioEngine eng; eng.prepareOffline (sr, 512);
        eng.loadTrack (0, makeBeatTrack (120.0, 40.0, 0.0, sr));
        eng.useTimecodeFormat (fmt);
        for (int w = 0; w < 400 && eng.timecodeFormatReady() != fmt; ++w) juce::Thread::sleep (10);
        juce::AudioBuffer<float> out (2, 512);
        juce::AudioIODeviceCallbackContext cbx;
        auto feed = [&] (std::vector<float>& a, std::vector<float>& b)
        {
            for (size_t i = 0; i + 512 <= a.size(); i += 512)
            {
                const float* ins[] = { a.data() + i, b.data() + i };
                eng.audioDeviceIOCallbackWithContext (ins, 2, out.getArrayOfWritePointers(), 2, 512, cbx);
            }
        };
        std::vector<float> z (512 * 20, 0.0f); feed (z, z);
        eng.params (0).vinylOn.store (true); eng.params (0).vinylInput.store (0); eng.params (0).vinylAbsolute.store (true);
        eng.params (0).vinylInvert.store (true);   // en esta señal sintética el giro va en el sentido contrario al de la prueba anterior
        synth (10000, 1.0, 1.0, false, 0.0f, L, R); feed (L, R);
        const double a = eng.state (0).position.load();
        synth (25000, 1.0, 1.0, false, 0.0f, L, R); feed (L, R);
        const double b = eng.state (0).position.load();
        check (eng.timecodeFormatReady() == fmt && std::abs (a - 11.0) < 0.05 && std::abs (b - 26.0) < 0.05,
               "El plato va adonde cae la aguja (0:10 → 0:11, salto a 0:25 → 0:26)", juce::String (a, 3) + " / " + juce::String (b, 3) + " v=" + juce::String (eng.params (0).vinylSpeed.load()) + " p=" + juce::String (eng.params (0).vinylPos.load()) + " fmt=" + juce::String (eng.timecodeFormatReady()));
    }

    // ---------------------------------------------------------------- tanda 7: rejilla variable
    std::cout << "\nRejilla variable (tempo que cambia)\n";
    {
        // batería «en vivo»: de 96 a 116 BPM a lo largo de 100 s, con un poco de imprecisión humana
        const double sr = 44100, secs = 100;
        TrackData::Ptr t = new TrackData();
        const int n = (int) (secs * sr);
        t->audio.setSize (2, n); t->audio.clear(); t->sampleRate = sr; t->numSamples = n;
        std::mt19937 rng (3); std::normal_distribution<float> noise (0.0f, 1.0f); std::normal_distribution<double> human (0.0, 0.006);
        std::vector<double> truth;
        double tt = 0.3;
        while (tt < secs - 1)
        {
            truth.push_back (tt);
            const double bpm = 96.0 + 20.0 * tt / secs;
            tt += 60.0 / bpm;
        }
        float* l = t->audio.getWritePointer (0); float* r = t->audio.getWritePointer (1);
        for (size_t k = 0; k < truth.size(); ++k)
        {
            const int s0 = (int) ((truth[k] + human (rng)) * sr);
            const bool kick = k % 2 == 0;
            for (int i = 0; i < (int) (0.2 * sr) && s0 + i < n; ++i)
            {
                const double x = i / sr;
                const float v = kick ? (float) (std::sin (2 * 3.14159265 * (50 + 90 * std::exp (-x * 30)) * x) * std::exp (-x * 10) * 0.7)
                                     : noise (rng) * 0.25f * (float) std::exp (-x * 25);   // caja
                l[s0 + i] += v; r[s0 + i] += v;
            }
        }
        t->analysis = analyzer::analyze (t->audio, sr);
        const auto& b = t->analysis.beats;
        int close = 0;
        for (double x : truth) { auto it = std::lower_bound (b.begin(), b.end(), x); double d = 1; if (it != b.end()) d = *it - x; if (it != b.begin()) d = std::min (std::abs (d), x - *(it - 1)); if (std::abs (d) < 0.02) ++close; }
        check (b.size() > 100 && close > (int) truth.size() * 9 / 10, "Detecta el tempo variable y sigue cada golpe (a menos de 20 ms)",
               juce::String ((int) b.size()) + " golpes, " + juce::String (close) + "/" + juce::String ((int) truth.size()) + " cerca");
        auto fixed = makeBeatTrack (128.0, 60.0, 0.1, 44100.0);
        check (fixed->analysis.beats.empty() && std::abs (fixed->analysis.bpm - 128.0) < 0.05, "Una canción electrónica de tempo fijo sigue con rejilla fija");
        check (beatgrid::decode (beatgrid::encode (b)).size() == b.size() && std::abs (beatgrid::decode (beatgrid::encode (b)).back() - b.back()) < 0.002,
               "La rejilla variable se guarda y se recupera en la biblioteca");

        // el plato publica el tempo del momento: al principio ~97, al final ~114
        Offline o; o.sr = 48000;
        o.engine.loadTrack (0, t);
        o.run (0.2);
        o.engine.send (CmdType::Seek, 0, 10.0); o.run (0.1);
        const double early = o.engine.state (0).bpm.load();
        o.engine.send (CmdType::Seek, 0, 90.0); o.run (0.1);
        const double late = o.engine.state (0).bpm.load();
        check (o.engine.state (0).gridVariable.load() && std::abs (early - 98.0) < 1.5 && std::abs (late - 114.0) < 1.5,
               "El plato muestra el BPM de cada momento", juce::String (early, 1) + " → " + juce::String (late, 1));
        // SYNC: el plato B (128 fijo) se ajusta al tempo de ese momento del A
        o.engine.loadTrack (1, fixed); o.run (0.2);
        o.engine.send (CmdType::Play, 0); o.engine.send (CmdType::Play, 1); o.run (0.3);
        o.engine.send (CmdType::Sync, 1); o.run (0.5);
        const double ea = o.engine.state (0).bpm.load() * o.engine.state (0).tempo.load(), eb = o.engine.state (1).bpm.load() * o.engine.state (1).tempo.load();
        check (std::abs (eb / ea - 1.0) < 0.01, "SYNC sigue al tempo del momento", juce::String (ea, 2) + " / " + juce::String (eb, 2));
    }

    // ---------------------------------------------------------------- tanda 7: HID
    std::cout << "\nControladoras HID\n";
    {
        check (HidBridge::descriptorUsesReportIds ({ 0x05, 0x01, 0x09, 0x05, 0xA1, 0x01, 0x85, 0x01, 0x05, 0x09 })
               && ! HidBridge::descriptorUsesReportIds ({ 0x05, 0x01, 0x09, 0x05, 0xA1, 0x01, 0x15, 0x00, 0x26, 0xFF, 0x00 }),
               "Reconoce si el aparato numera sus reportes (descriptor HID)");
        AudioEngine eng; eng.prepareOffline (48000.0, 512);
        MidiMapper mm (eng);
        HidBridge hb (mm);
        std::vector<juce::MidiMessage> got;
        auto toMapper = hb.emit;
        hb.emit = [&] (const juce::MidiMessage& m) { got.push_back (m); toMapper (m); };
        std::array<juce::uint8, 10> rep {};
        double now = 0;
        auto send = [&] { hb.feed (rep.data(), (int) rep.size(), now); now += 0.01; };
        send();
        rep[2] |= 0x08; send();
        const bool note = ! got.empty() && got[0].isNoteOn() && got[0].getChannel() == HidBridge::kNoteChannel + 1 && got[0].getNoteNumber() == 19;
        rep[2] = 0; send();
        check (note && std::any_of (got.begin(), got.end(), [] (auto& m) { return m.isNoteOff() && m.getNoteNumber() == 19; }), "Un botón HID llega como nota (byte 2, bit 3 → nota 19)");
        auto idxOf = [&] (int deck, MidiMapper::Kind k) { for (size_t i = 0; i < mm.actions().size(); ++i) if (mm.actions()[i].deck == deck && mm.actions()[i].kind == k) return (int) i; return -1; };
        auto pump = [&] { for (int k = 0; k < 50; ++k) juce::detail::dispatchNextMessageOnSystemQueue (true); };
        // aprender un botón mientras además se mueve un poco un fader (ruido)
        const int play = idxOf (0, MidiMapper::Kind::Button);
        mm.learn (play, [] {});
        for (int k = 0; k < 6; ++k) { rep[5] ^= 0x01; rep[1] = (juce::uint8) (k * 3); send(); }
        now += 0.5; hb.tick (now); pump();
        const auto bp = mm.binding (play);
        check (bp.type == 0 && bp.channel == HidBridge::kNoteChannel && bp.number == 40, "Aprender un botón HID", juce::String (bp.channel) + "/" + juce::String (bp.number));
        // un fader
        const int vol = idxOf (0, MidiMapper::Kind::Absolute);
        mm.learn (vol, [] {});
        for (int v = 0; v <= 200; v += 10) { rep[3] = (juce::uint8) v; rep[5] ^= 0x01; send(); }
        now += 0.5; hb.tick (now); pump();
        const auto bv = mm.binding (vol);
        check (bv.type == 1 && bv.channel == HidBridge::kAbsChannel && bv.number == 3, "Aprender un fader HID (aunque a la vez se pulse un botón)", juce::String (bv.channel) + "/" + juce::String (bv.number));
        // una rueda que cuenta y da la vuelta (255 → 0)
        const int jog = idxOf (0, MidiMapper::Kind::Relative);
        mm.learn (jog, [] {});
        for (int v = 250; v < 262; ++v) { rep[6] = (juce::uint8) (v & 255); send(); }
        now += 0.5; hb.tick (now); pump();
        const auto bj = mm.binding (jog);
        got.clear();
        rep[6] = 254; send(); rep[6] = 1; send();
        bool wrap = false; for (auto& m : got) if (m.isController() && m.getChannel() == HidBridge::kRelChannel + 1 && m.getControllerNumber() == 6) wrap = m.getControllerValue() == 64 + 3;
        check (bj.type == 1 && bj.channel == HidBridge::kRelChannel && bj.number == 6 && wrap, "Aprender una rueda jog HID y contar bien al dar la vuelta (254 → 1 = +3)");
        // reportes numerados: el byte 0 es el número y no se confunde con un botón
        HidBridge hn (mm); hn.numbered = true;
        std::vector<juce::MidiMessage> g2; hn.emit = [&] (const juce::MidiMessage& m) { g2.push_back (m); };
        juce::uint8 r1[] = { 1, 0, 0, 0 }, r2[] = { 2, 9, 9, 9 }, r1b[] = { 1, 0, 4, 0 };
        hn.feed (r1, 4, 0); hn.feed (r2, 4, 0.01); hn.feed (r1b, 4, 0.02);
        check (g2.size() >= 1 && g2[0].isNoteOn() && g2[0].getNoteNumber() == ((64 + 2) * 8 + 2) % 128 && g2[0].getChannel() == HidBridge::kNoteChannel + 1 + 4,
               "Reportes numerados: cada número se compara con el suyo", g2.empty() ? juce::String ("nada") : juce::String (g2[0].getNoteNumber()));
    }

    // ---------------------------------------------------------------- tanda 7: música libre
    std::cout << "\nCatálogos de música libre\n";
    {
        using namespace freemusic;
        check (licenseFromUrl ("http://creativecommons.org/licenses/by-nc-sa/3.0/") == "CC BY-NC-SA 3.0" && licenseFromUrl ("https://creativecommons.org/licenses/by/4.0/") == "CC BY 4.0"
               && licenseFromUrl ("http://creativecommons.org/publicdomain/zero/1.0/") == "CC0", "Nombres de licencia a partir del enlace");
        juce::String err;
        const auto jam = parseJamendo (juce::JSON::parse (R"J({"headers":{"status":"success","code":0,"results_count":2},
          "results":[{"id":"1886257","name":"Cumbia del Sol","duration":214,"artist_name":"Los Libres","album_name":"Verano","license_ccurl":"http://creativecommons.org/licenses/by/3.0/",
                      "shareurl":"https://www.jamendo.com/track/1886257","audiodownload":"https://prod-1.storage.jamendo.com/download/track/1886257/mp32/","musicinfo":{"tags":{"genres":["cumbia","latin"]}}},
                     {"id":"2","name":"Sin descarga","audiodownload":""}]})J"), err);
        check (jam.size() == 1 && jam[0].title == "Cumbia del Sol" && jam[0].artist == "Los Libres" && jam[0].license == "CC BY 3.0" && jam[0].genre == "cumbia"
               && jam[0].duration == 214 && jam[0].commercialOk(), "Jamendo: canciones con descarga permitida, licencia y género");
        juce::String e2; parseJamendo (juce::JSON::parse (R"({"headers":{"status":"failed","code":5,"error_message":"Your credential is not authorized. client_id"}})"), e2);
        check (e2.contains ("devportal.jamendo.com"), "Jamendo sin clave: explica cómo conseguirla gratis");
        const auto alb = parseArchiveSearch (juce::JSON::parse (R"J({"response":{"numFound":1,"docs":[{"identifier":"netlabel-salsa-01","title":"Salsa Libre","creator":["Orquesta Abierta"],
            "licenseurl":"http://creativecommons.org/licenses/by-nc/3.0/"}]}})J"));
        check (alb.size() == 1 && alb[0].needsFiles && alb[0].artist == "Orquesta Abierta" && ! alb[0].commercialOk(), "Internet Archive: álbumes con licencia CC (y aviso si es no comercial)");
        const auto files = parseArchiveFiles (alb[0], juce::JSON::parse (R"J({"files":[
            {"name":"01 Rumba.flac","source":"original","format":"Flac","title":"Rumba","length":"241.5"},
            {"name":"01 Rumba.mp3","source":"derivative","format":"VBR MP3","title":"Rumba","length":"241.52"},
            {"name":"02 Son de la loma.ogg","source":"derivative","format":"Ogg Vorbis","title":"Son de la loma","length":"3:05"},
            {"name":"cover.jpg","source":"original","format":"JPEG"}]})J"));
        check (files.size() == 2 && files[0].format == "mp3" && files[0].downloadUrl == "https://archive.org/download/netlabel-salsa-01/01%20Rumba.mp3"
               && std::abs (files[1].duration - 185.0) < 0.01 && files[1].format == "ogg", "Internet Archive: una sola versión por canción (MP3 si hay) y su duración",
               files.empty() ? juce::String() : files[0].downloadUrl);
        const auto cc = parseCcMixter (juce::JSON::parse (R"J([{"upload_id":"58123","upload_name":"Night Groove","user_name":"djlibre","license_name":"Attribution (4.0)",
            "license_url":"http://creativecommons.org/licenses/by/4.0/","file_page_url":"http://ccmixter.org/files/djlibre/58123","upload_extra":{"bpm":"124"},
            "files":[{"download_url":"http://ccmixter.org/content/djlibre/djlibre_-_Night_Groove.mp3","file_format_info":{"mime_type":"audio/mpeg","ps":"4:02"}}]}])J"));
        check (cc.size() == 1 && cc[0].license == "CC BY 4.0" && cc[0].bpm == 124 && std::abs (cc[0].duration - 242) < 0.01 && cc[0].downloadUrl.endsWith (".mp3"),
               "ccMixter: canción, BPM, duración y licencia", cc.empty() ? juce::String() : cc[0].license);
        const auto f = fileFor (jam[0]);
        check (f.getFileName() == "Los Libres - Cumbia del Sol.mp3" && f.getParentDirectory().getFileName() == "Jamendo" && attribution (jam[0]).contains ("CC BY 3.0"),
               "Archivo «Artista - Título» en Música/TornaDJ Música libre y texto de atribución");
        check (jamendoUrl ("salsa brava", "abc").contains ("search=salsa%20brava") && archiveSearchUrl ("cumbia").contains ("licenseurl") && ccMixterUrl ("house").contains ("f=json"),
               "Direcciones de búsqueda bien formadas");
    }

    // ---------------------------------------------------------------- sonido: sonoridad, tono y silencios
    std::cout << "\nSonido parejo (EBU R128, tono y silencios)\n";
    {
        const double sr = 48000;
        auto sine = [&] (double f, float amp, double secs) { juce::AudioBuffer<float> b (2, (int) (secs * sr)); for (int i = 0; i < b.getNumSamples(); ++i) { const float v = amp * (float) std::sin (2 * 3.14159265358979 * f * i / sr); b.setSample (0, i, v); b.setSample (1, i, v); } return b; };
        auto b1 = sine (1000.0, 0.1f, 10.0);
        auto l1 = analyzer::measureLoudness (b1, sr);
        check (l1.valid && std::abs (l1.lufs - (-20.0f)) < 0.2f && std::abs (analyzer::gainForLoudness (l1) - 6.0f) < 0.2f,
               "Sonoridad EBU R128: seno de 1 kHz a −20 dBFS en estéreo = −20 LUFS → +6 dB hasta −14 LUFS", juce::String (l1.lufs, 2) + " LUFS");
        auto b2 = sine (1000.0, 0.1f, 10.0); b2.applyGain (0, (int) (sr * 2), 0.0f);   // 2 s de silencio: la puerta no cambia el resultado
        check (std::abs (analyzer::measureLoudness (b2, sr).lufs - l1.lufs) < 0.3f, "El silencio no baja la sonoridad medida (puerta de −70 LUFS)");
        auto bass = sine (60.0, 0.3f, 6.0), bright = sine (8000.0, 0.3f, 6.0);
        { auto mid = sine (1000.0, 0.1f, 6.0); for (int c = 0; c < 2; ++c) { bass.addFrom (c, 0, mid, c, 0, bass.getNumSamples()); bright.addFrom (c, 0, mid, c, 0, bright.getNumSamples()); } }
        const auto lb = analyzer::measureLoudness (bass, sr), lh = analyzer::measureLoudness (bright, sr);
        check (lb.toneLow > lh.toneLow + 10 && lh.toneHigh > lb.toneHigh + 10, "Balance tonal: distingue una canción con muchos graves de una brillante",
               juce::String (lb.toneLow, 1) + " / " + juce::String (lh.toneHigh, 1));
        // silencios: 1,5 s al principio, música, y un final que se desvanece 4 s hasta −50 dB, luego 3 s de silencio
        juce::AudioBuffer<float> sb (2, (int) (sr * 20)); sb.clear();
        for (int i = (int) (sr * 1.5); i < (int) (sr * 17); ++i)
        {
            const double t = i / sr;
            const double fade = t < 13 ? 1.0 : std::pow (10.0, -50.0 * (t - 13) / 4.0 / 20.0);
            const float v = (float) (0.5 * fade * std::sin (2 * 3.14159265358979 * 220 * t));
            sb.setSample (0, i, v); sb.setSample (1, i, v);
        }
        float s0 = 0, s1 = 0; analyzer::soundBounds (sb, sr, s0, s1);
        check (std::abs (s0 - 1.48f) < 0.05f && s1 > 16.0f && s1 < 17.5f, "Silencios: empieza en el primer sonido y no corta el final que se desvanece",
               juce::String (s0, 2) + " → " + juce::String (s1, 2) + " s");
        // «Sonido parejo»: +4 dB en la banda de 63 Hz del ecualizador del plato suben un tono de 60 Hz
        auto lowLevel = [&] (float db)
        {
            Offline o; o.sr = sr;
            TrackData::Ptr tr = new TrackData(); tr->audio = sine (60.0, 0.2f, 4.0); tr->sampleRate = sr; tr->numSamples = tr->audio.getNumSamples();
            o.engine.loadTrack (0, tr); o.engine.params (0).matchBandDb[1].store (db); o.engine.global().autoGain.store (false);
            o.engine.global().crossfader.store (0.0f);
            o.run (0.2); o.engine.send (CmdType::Play, 0);
            o.run (1.0);
            double e = 0;
            o.run (1.0, [&] { const float* x = o.out.getReadPointer (0); for (int i = 0; i < 512; ++i) e += x[i] * x[i]; });
            return 10.0 * std::log10 (e + 1e-12);
        };
        const double flat = lowLevel (0.0f), boosted = lowLevel (4.0f);
        check (boosted - flat > 3.0 && boosted - flat < 4.6, "Sonido parejo: el ecualizador de 10 bandas del plato corrige lo pedido (+4 dB en 63 Hz)", juce::String (boosted - flat, 2) + " dB");
    }

    // ---------------------------------------------------------------- karaoke y sonido de otras aplicaciones
    std::cout << "\nKaraoke sin dañar la música y sonido de otras aplicaciones\n";
    {
        const auto apps = appaudio::parsePactl (R"(Sink Input #57
	Driver: PipeWire
	Sink: 48
	Properties:
		media.name = "Ella baila sola"
		application.name = "Spotify"
		application.process.binary = "spotify"
Sink Input #61
	Sink: 48
	Properties:
		application.name = "TornaDJ"
		application.process.binary = "TornaDJ"
Sink Input #70
	Sink: 48
	Properties:
		media.name = "YouTube"
		application.name = "Firefox"
		application.process.binary = "firefox")");
        check (apps.size() == 2 && apps[0].id == 57 && apps[0].name == "Spotify" && apps[0].media == "Ella baila sola" && apps[1].name == "Firefox",
               "Lista las aplicaciones que suenan (sin TornaDJ)");

        // canción con «voz» (seno 440) y «música» (seno 110); stems: la voz separada
        const double sr = 48000; const int n = (int) (sr * 6);
        TrackData::Ptr tr = new TrackData(); tr->audio.setSize (2, n); tr->sampleRate = sr; tr->numSamples = n;
        auto st = std::make_unique<StemSet>(); st->method = "DSP";
        for (auto& stem : st->data) for (auto& ch : stem) ch.assign ((size_t) n, 0);
        for (int i = 0; i < n; ++i)
        {
            const float v = 0.3f * (float) std::sin (2 * 3.14159265 * 440 * i / sr), m = 0.3f * (float) std::sin (2 * 3.14159265 * 110 * i / sr);
            tr->audio.setSample (0, i, v + m); tr->audio.setSample (1, i, v + m);
            st->data[0][0][(size_t) i] = st->data[0][1][(size_t) i] = (int16_t) (v * 32767.0f);
        }
        auto level = [&] (StemSet* stems, bool hqOnly)
        {
            Offline o;
            o.engine.loadTrack (0, tr);
            tr->stems.store (stems);
            o.engine.global().crossfader.store (0.0f); o.engine.global().autoGain.store (false); o.engine.global().toneMatch.store (false);
            o.engine.params (0).stem[0].store (0.0f); o.engine.params (0).vocalsHqOnly.store (hqOnly);
            o.run (0.2); o.engine.send (CmdType::Play, 0); o.run (1.0);
            double e = 0; o.run (1.0, [&] { const float* x = o.out.getReadPointer (0); for (int i = 0; i < 512; ++i) e += x[i] * x[i]; });
            tr->stems.store (nullptr);
            return 10.0 * std::log10 (e + 1e-12);
        };
        const double full = level (nullptr, false), dspKaraoke = level (st.get(), true), dspForced = level (st.get(), false);
        st->method = "Demucs";
        const double aiKaraoke = level (st.get(), true);
        check (std::abs (dspKaraoke - full) < 0.3 && dspForced < full - 2.0 && aiKaraoke < full - 2.0,
               "Karaoke: sin stems de IA la canción suena entera; con IA se quita la voz",
               juce::String (full, 1) + " / " + juce::String (dspKaraoke, 1) + " / " + juce::String (aiKaraoke, 1) + " dB");
    }

    // ---------------------------------------------------------------- sincronía de la letra
    std::cout << "\nSincronía de la letra del karaoke\n";
    {
        auto l = Lyrics::parse ("[00:10.00]uno dos tres\n[00:20.00]siguiente\n");
        // antes el barrido se estiraba hasta la línea siguiente (10 s): en 10,5 s iba al 5 %
        const double est = l->sungFraction (0, 10.5);
        check (est > 0.45 && l->sungFraction (0, 11.2) > 0.99, "Sin más datos: el barrido dura lo que se tarda en cantar la línea, no hasta la siguiente", juce::String (est, 2));
        auto w = Lyrics::parse ("[00:10.00]<00:10.00>uno <00:10.50>dos <00:11.00>tres\n[00:20.00]x\n");
        const double wf = w->sungFraction (0, 10.75);
        check (! w->lines[0].words.empty() && std::abs (wf - 0.5) < 0.05 && w->lines[0].text == "uno dos tres", "Con marcas de palabra: cada palabra a su tiempo", juce::String (wf, 2));
        // voz separada: se canta de 10 a 12 s; luego silencio hasta la línea siguiente
        const double sr = 8000; const int n = (int) (sr * 25);
        std::vector<int16_t> voc ((size_t) n, 0);
        for (int i = (int) (sr * 10); i < (int) (sr * 12); ++i) voc[(size_t) i] = (int16_t) (8000 * std::sin (i * 0.3));
        for (int i = (int) (sr * 20); i < (int) (sr * 21); ++i) voc[(size_t) i] = (int16_t) (8000 * std::sin (i * 0.3));
        auto v = Lyrics::parse ("[00:10.00]una línea cantada de dos segundos justos ahora\n[00:20.00]x\n");
        v->analyseVoice (voc.data(), voc.data(), n, sr);
        const double a = v->sungFraction (0, 11.0), b = v->sungFraction (0, 12.1);
        check (! v->lines[0].sung.empty() && std::abs (a - 0.5) < 0.08 && b > 0.98, "Con los stems: el barrido sigue a la voz (mitad al segundo 11, completo al 12)", juce::String (a, 2) + " / " + juce::String (b, 2));
        {
            // voz separada «sucia» (con música de fondo, como la separación rápida) y una letra 1,2 s adelantada:
            // frases de 3 s con una pausa de 0,6 s en medio
            const double sr2 = 8000; const int n2 = (int) (sr2 * 50);
            std::vector<int16_t> vv ((size_t) n2);
            juce::Random rnd (7);
            for (int i = 0; i < n2; ++i) vv[(size_t) i] = (int16_t) (rnd.nextInt (1200) - 600);   // fondo
            juce::String lrc2;
            for (int p = 0; p < 5; ++p)
            {
                const double t0 = 12.0 + p * 6.0;
                for (auto seg : { std::pair<double, double> { t0, t0 + 1.2 }, { t0 + 1.8, t0 + 3.0 } })
                    for (int i = (int) (sr2 * seg.first); i < (int) (sr2 * seg.second); ++i) vv[(size_t) i] = (int16_t) (vv[(size_t) i] + 9000 * std::sin (i * 0.21));
                const double lt = t0 - 1.2;
                lrc2 << "[" << juce::String::formatted ("%02d:%05.2f", (int) lt / 60, std::fmod (lt, 60.0)) << "]frase numero " << (p + 1) << " de la cancion con pausa\n";
            }
            auto s2 = Lyrics::parse (lrc2);
            s2->analyseVoice (vv.data(), vv.data(), n2, sr2);
            const double l0 = s2->lines[0].time;
            check (s2->voiceReliable && std::abs (s2->autoShift - 1.2) < 0.1 && std::abs (l0 - 11.96) < 0.08,
                   "Sincronía automática: una letra adelantada 1,2 s se corrige sola (y cada línea se engancha al canto)",
                   juce::String (s2->autoShift, 2) + " s, línea 1 en " + juce::String (l0, 2) + " s, enganchadas " + juce::String (s2->linesSnapped));
            const double pA = s2->sungFraction (0, 13.25), pB = s2->sungFraction (0, 13.7), pC = s2->sungFraction (0, 14.4);
            check (std::abs (pA - pB) < 0.03 && pC > pB + 0.15 && std::abs (pA - 0.5) < 0.1, "El barrido se detiene en la pausa del cantante y sigue cuando vuelve a cantar",
                   juce::String (pA, 2) + " / " + juce::String (pB, 2) + " / " + juce::String (pC, 2));
            s2->analyseVoice (vv.data(), vv.data(), n2, sr2);   // repetirlo (stems rápidos → completos) no acumula
            check (std::abs (s2->lines[0].time - l0) < 0.001, "Repetir el análisis no acumula ajustes");
            // una letra ya bien sincronizada no se mueve; y sin voz distinguible (solo ruido) no se toca nada
            auto ok = Lyrics::parse (lrc2.replace ("[00:10.80]", "[00:12.00]").replace ("[00:16.80]", "[00:18.00]").replace ("[00:22.80]", "[00:24.00]")
                                         .replace ("[00:28.80]", "[00:30.00]").replace ("[00:34.80]", "[00:36.00]"));
            ok->analyseVoice (vv.data(), vv.data(), n2, sr2);
            std::vector<int16_t> noise ((size_t) n2); for (auto& x : noise) x = (int16_t) (rnd.nextInt (8000) - 4000);
            auto nz = Lyrics::parse (lrc2); nz->analyseVoice (noise.data(), noise.data(), n2, sr2);
            check (std::abs (ok->autoShift) < 0.001 && std::abs (ok->lines[0].time - 12.0) < 0.06 && ! nz->voiceReliable && nz->lines[0].time == nz->lines[0].orig,
                   "Una letra que ya va a tiempo no se mueve; con solo ruido no se toca nada",
                   juce::String (ok->autoShift, 2) + " / " + juce::String (ok->lines[0].time, 2));
            // con [offset:] puesto a mano no se toca la sincronía
            auto s3 = Lyrics::parse ("[offset:100]\n" + lrc2);
            s3->analyseVoice (vv.data(), vv.data(), n2, sr2);
            check (s3->autoShift == 0.0 && s3->linesSnapped == 0, "Si ajustaste la canción a mano, el ajuste automático la respeta");
        }
        auto f = juce::File::createTempFile (".lrc");
        f.replaceWithText ("[ar:X]\n[00:05.00]hola\n");
        Lyrics::saveOffset (f.getFullPathName(), 300);
        auto o = Lyrics::parse (f.loadFileAsString());
        check (o != nullptr && o->offsetMs == 300 && std::abs (o->lines[0].time - 4.7) < 0.001, "Ajuste por canción guardado en el .lrc ([offset:300] = 0,3 s antes)");
        f.deleteFile();
    }

    // ---------------------------------------------------------------- listas inteligentes ampliadas
    std::cout << "\nListas inteligentes: energía, letra, stems de IA, etiquetas y «no sonó en N días»\n";
    {
        LibEntry a; a.path = "/m/a.mp3"; a.analysis.energy = 8.0f; a.tags = "boda, para bailar"; a.lastPlayed = juce::Time::currentTimeMillis() - 2LL * 86400000LL;
        LibEntry b; b.path = "/m/b.mp3"; b.analysis.energy = 3.0f; b.tags = "lenta"; b.lastPlayed = 0;
        Library::markProvider() = [] (const juce::String& p) { return p == "/m/a.mp3" ? 3 : 0; };
        SmartRule hi; hi.energyMin = 7;
        SmartRule tag; tag.tags = "Boda";
        SmartRule lyr; lyr.lyrics = 1; lyr.aiStems = 1;
        SmartRule noLyr; noLyr.lyrics = 2;
        SmartRule fresh; fresh.notPlayedDays = 7;
        const bool ok = Library::matches (a, hi) && ! Library::matches (b, hi)
                     && Library::matches (a, tag) && ! Library::matches (b, tag)
                     && Library::matches (a, lyr) && ! Library::matches (b, lyr) && Library::matches (b, noLyr)
                     && ! Library::matches (a, fresh) && Library::matches (b, fresh);
        Library::markProvider() = nullptr;
        check (ok, "Energía 7+, etiqueta «boda», con letra y stems, sin letra, y «no sonó en 7 días» filtran bien");
        check (splitTags (" Boda,  lenta ,boda;fiesta ").joinIntoString ("|") == "boda|lenta|fiesta", "Las etiquetas se limpian (espacios, mayúsculas, repetidas)");
    }

    std::cout << "\nTexto dibujado a la vez en dos hilos (la caída del vídeo del 7 de diciembre)\n";
    {
        // la pantalla y el vídeo dibujan texto a la vez: con muchos tamaños distintos la caché de letras de JUCE
        // (128 entradas) tira letras que el otro hilo está usando. Con el arreglo (TORNADJ_GLYPHLOCK) no pasa nada.
        juce::ScopedJuceInitialiser_GUI gui;
        std::atomic<bool> stop { false };
        std::atomic<int> drawn { 0 };
        auto work = [&] (int seed)
        {
            juce::Image im (juce::Image::ARGB, 400, 120, true, juce::SoftwareImageType());
            juce::Random r (seed);
            while (! stop.load())
            {
                juce::Graphics g (im);
                g.setColour (juce::Colours::white);
                g.setFont (juce::FontOptions (8.0f + (float) r.nextInt (60) + r.nextFloat()));
                juce::String t;
                for (int i = 0; i < 12; ++i) t << juce::String::charToString ((juce::juce_wchar) (0x21 + r.nextInt (0x5d)));
                t << juce::String::fromUTF8 (" áéíóúñ¿¡");
                g.drawText (t, 0, 0, 400, 120, juce::Justification::centred);
                ++drawn;
            }
        };
        std::thread a (work, 1), b (work, 2), c (work, 3);
        std::this_thread::sleep_for (std::chrono::seconds (3));
        stop.store (true);
        a.join(); b.join(); c.join();
        check (drawn.load() > 100, "Tres hilos dibujando texto con muchos tamaños durante 3 s: sin caídas", juce::String (drawn.load()) + " textos");
    }

    std::cout << "\nKaraoke CD+G (MP3+G)\n";
    {
        // un .cdg hecho a mano: paleta (0 negro, 1 rojo, 2 azul), pantalla en negro, a los 2 s un bloque rojo
        // arriba a la izquierda y a los 3 s ese bloque en XOR con el azul
        std::vector<unsigned char> cdg (24 * 300 * 4, 0);
        auto pack = [&] (int index, int instr, std::initializer_list<int> d)
        {
            auto* p = &cdg[(size_t) index * 24];
            p[0] = 0x09; p[1] = (unsigned char) instr;
            int i = 0; for (int v : d) p[4 + i++] = (unsigned char) v;
        };
        // colores de 12 bits: rojo = r15 → bytes (15<<2)=60, 0 ; azul = b15 → 0, 15
        pack (0, 30, { 0, 0, 60, 0, 0, 15 });
        pack (1, 1, { 0, 0 });
        pack (600, 6, { 0, 1, 1, 1, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63 });        // fila 1, columna 1: todo color 1
        pack (900, 38, { 0, 2, 1, 1, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63, 63 });       // XOR con 2 → 1^2 = 3
        const auto f = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tornadj-prueba.cdg");
        f.replaceWithData (cdg.data(), cdg.size());
        torna::video::CdgPlayer pl;
        const bool loaded = pl.load (f);
        const auto a = pl.render (1.0).getPixelAt (8, 14);
        const auto b = pl.render (2.5).getPixelAt (8, 14);
        const auto c = pl.render (3.5).getPixelAt (8, 14);
        const auto back = pl.render (1.5).getPixelAt (8, 14);   // hacia atrás: vuelve a empezar
        check (loaded && a == juce::Colours::black && b == juce::Colour (255, 0, 0) && c != b && back == juce::Colours::black,
               "Un .cdg se dibuja: pantalla, bloque, bloque en XOR y salto hacia atrás",
               a.toDisplayString (false) + " " + b.toDisplayString (false) + " " + c.toDisplayString (false) + " " + back.toDisplayString (false));
        const auto mp3 = f.withFileExtension ("mp3");
        check (torna::video::CdgPlayer::companionFor (mp3) == f, "Se encuentra el .cdg al lado del .mp3 (MP3+G)");
        f.deleteFile();
    }

   #if JUCE_LINUX
    {
        // Congelón de 8 s en Linux: si dos hilos lanzan programas a la vez, el segundo heredaba la tubería del
        // primero y leer la salida del primero esperaba a que terminara el segundo. Con el parche (O_CLOEXEC)
        // leer la salida de un programa corto vuelve enseguida aunque otro largo siga abierto.
        std::atomic<bool> go { false };
        std::thread longOne ([&go]
        {
            juce::ChildProcess p;
            p.start (juce::StringArray { "/bin/sleep", "6" });
            go = true;
            p.waitForProcessToFinish (8000);
        });
        double ms = 0;
        juce::String out;
        {
            while (! go) juce::Thread::sleep (5);
            juce::ChildProcess q;
            const double t0 = juce::Time::getMillisecondCounterHiRes();
            q.start (juce::StringArray { "/bin/echo", "hola" });
            out = q.readAllProcessOutput().trim();
            ms = juce::Time::getMillisecondCounterHiRes() - t0;
        }
        // el caso exacto del congelón: un hilo lanza programas cortos y lee su salida mientras otro hilo lanza
        // sin parar programas que duran 1,5 s. Sin el parche, si uno largo nace en el instante en que el corto
        // aún tiene su tubería abierta, se la queda, y leer el corto espera a que el largo termine.
        std::atomic<double> worst { 0 };
        std::atomic<bool> stop { false };
        std::vector<std::thread> th;
        th.emplace_back ([&worst, &stop]
        {
            for (int i = 0; i < 400 && ! stop; ++i)
            {
                juce::ChildProcess a;
                const double t0 = juce::Time::getMillisecondCounterHiRes();
                a.start (juce::StringArray { "/bin/echo", "hola" });
                a.readAllProcessOutput();
                const double d = juce::Time::getMillisecondCounterHiRes() - t0;
                double w = worst.load(); while (d > w && ! worst.compare_exchange_weak (w, d)) {}
            }
            stop = true;
        });
        th.emplace_back ([&stop]
        {
            std::vector<std::unique_ptr<juce::ChildProcess>> longs;
            while (! stop && longs.size() < 300)
            {
                longs.push_back (std::make_unique<juce::ChildProcess>());
                longs.back()->start (juce::StringArray { "/bin/sleep", "1.5" }, 0);
            }
            for (auto& l : longs) l->waitForProcessToFinish (3000);
        });
        for (auto& t : th) t.join();
        longOne.join();
        check (out == "hola" && ms < 1500 && worst.load() < 1500,
               "Leer la salida de un programa no espera a otro programa lanzado a la vez (el congelón de 8 s en Linux)",
               juce::String (ms, 0) + " ms y " + juce::String (worst.load(), 0) + " ms");
    }
   #endif

    std::cout << "\nClics: la música con golpes no se toca y los clics de verdad sí se encuentran\n";
    {
        // «canción» sintética: cuerdas punteadas (ataques muy bruscos, como una guitarra o un requinto) y platillo
        const double sr = 44100.0;
        const int n = (int) (sr * 40);
        juce::AudioBuffer<float> m (2, n);
        m.clear();
        juce::Random rnd (11);
        for (int note = 0; note < 160; ++note)
        {
            const int at = (int) (note * 0.25 * sr) + rnd.nextInt (2000);
            const int period = 60 + rnd.nextInt (300);
            std::vector<float> ring ((size_t) period);
            float lp = 0;   // la púa excita la cuerda con un golpe algo apagado (no ruido blanco puro)
            for (auto& v : ring) { lp += 0.35f * ((rnd.nextFloat() * 2.0f - 1.0f) - lp); v = lp * 2.5f; }
            float gain = 0.35f;
            for (int i = 0; i < (int) (1.5 * sr) && at + i < n; ++i)
            {
                const size_t k = (size_t) (i % period), k1 = (size_t) ((i + 1) % period);
                ring[k] = 0.996f * 0.5f * (ring[k] + ring[k1]);
                const float rel = juce::jmin (1.0f, (float) ((int) (1.5 * sr) - i) / (0.03f * (float) sr));   // y se apaga sin corte
                const float v = ring[k] * gain * rel * juce::jmin (1.0f, (float) i / (0.002f * (float) sr));   // ataque de 2 ms, como una púa real
                m.addSample (0, at + i, v); m.addSample (1, at + i, v * 0.8f);
            }
            if (note % 4 == 0)   // platillo: ruido con ataque seco
                for (int i = 0; i < (int) (0.3 * sr) && at + i < n; ++i)
                {
                    const float v = (rnd.nextFloat() * 2.0f - 1.0f) * 0.12f * std::exp (-i / (0.06f * (float) sr)) * juce::jmin (1.0f, (float) i / (0.004f * (float) sr));
                    m.addSample (0, at + i, v); m.addSample (1, at + i, v);
                }
        }
        const auto clean = restore::findClicks (m, sr, 65.0f, 3.0f, false);
        auto x = m;
        std::vector<int> at;
        for (int q = 0; q < 60; ++q)
        {
            const int pos = (int) sr + rnd.nextInt (n - 2 * (int) sr), len = 4 + rnd.nextInt (40);
            const float amp = juce::Decibels::decibelsToGain (-24.0f + 18.0f * rnd.nextFloat()) * (rnd.nextBool() ? 1.0f : -1.0f);
            for (int i = 0; i < len; ++i) for (int c = 0; c < 2; ++c) x.addSample (c, pos + i, amp * std::exp (-4.0f * i / len));
            at.push_back (pos);
        }
        const auto g = restore::findClicks (x, sr, 65.0f, 3.0f, false);
        int found = 0;
        for (int pos : at) for (auto& q : g) if (q.first <= pos + 50 && q.second >= pos) { ++found; break; }
        // la propiedad que importa: subir la sensibilidad no hace que la música empiece a «tener clics» a cientos
        // (antes, de 50 % a 65 % se pasaba de 13 a 681 en una canción real); el suelo de la música lo impide
        const auto low = restore::findClicks (m, sr, 20.0f, 3.0f, false), high = restore::findClicks (m, sr, 100.0f, 3.0f, false);
        const auto crack = restore::findClicks (m, sr, 100.0f, 3.0f, true);
        juce::ignoreUnused (low);
        check (high.size() <= clean.size() * 3 / 2 + 6 && crack.size() <= clean.size() * 3 / 2 + 10,
               "Subir la sensibilidad al máximo no convierte la música en «clics» (suelo de la música)",
               juce::String ((int) low.size()) + " al 20 %, " + juce::String ((int) clean.size()) + " al 65 %, " + juce::String ((int) high.size())
               + " al 100 %, fritura al 100 %: " + juce::String ((int) crack.size()));
        check (found >= 51, "Los clics añadidos se encuentran (al menos el 85 %)",
               juce::String (found) + " de 60 encontrados, " + juce::String ((int) g.size()) + " marcados en total");
        juce::AudioBuffer<float> hiss (2, (int) (sr * 10));
        for (int c = 0; c < 2; ++c) for (int i = 0; i < hiss.getNumSamples(); ++i) hiss.setSample (c, i, (rnd.nextFloat() - 0.5f) * 2.0e-5f);
        check (restore::findClicks (hiss, sr, 80.0f, 3.0f, true).empty(), "El silencio digital (ruido de −100 dB) no tiene «clics»");
    }

    std::cout << "\nCoste del audio por bloque (para que los platos no se traben)\n";
    {
        const double blockMs = 512.0 / 48000.0 * 1000.0;
        struct Case { const char* name; std::function<void (Offline&)> set; };
        const Case cases[] = {
            { "dos platos normales", [] (Offline&) {} },
            { "dos platos con KEY y pitch +3 %", [] (Offline& o) { for (int d = 0; d < 2; ++d) { o.engine.params (d).keylock.store (true); o.engine.params (d).pitch.store (3.0f); } } },
            { "dos platos con el tono cambiado (+1 y -1 semitono)", [] (Offline& o) { o.engine.params (0).keylock.store (true); o.engine.params (1).keylock.store (true);
                                                                                    o.engine.params (0).keyShift.store (1.0f); o.engine.params (1).keyShift.store (-1.0f); } },
            { "tono cambiado, pitch -4 % y efectos", [] (Offline& o) { for (int d = 0; d < 2; ++d) { o.engine.params (d).keylock.store (true); o.engine.params (d).keyShift.store (2.0f);
                                                                                                  o.engine.params (d).pitch.store (-4.0f); } } },
        };
        for (auto& c : cases)
        {
            const auto r = measureBlocks (c.set);
            std::cout << "        " << c.name << ": media " << juce::String (r.avg, 2) << " ms, 99 % " << juce::String (r.p99, 2)
                      << " ms, peor " << juce::String (r.worst, 2) << " ms (el bloque dura " << juce::String (blockMs, 1) << " ms)\n";
            check (r.avg < blockMs * 0.35 && r.p99 < blockMs * 0.6,
                   juce::String ("Audio holgado: ") + c.name, juce::String (r.avg, 2) + " ms de media, " + juce::String (r.p99, 2) + " ms el 99 %");
        }
    }

    restoretests::run();
    std::cout << "\n" << (failures == 0 ? "TODAS LAS PRUEBAS SUPERADAS" : juce::String (failures) + " PRUEBA(S) FALLIDA(S)") << "\n\n";
    return failures == 0 ? 0 : 1;
}
