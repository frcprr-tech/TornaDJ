// TornaDJ — emisión en directo a un servidor Icecast o Shoutcast usando FFmpeg como codificador.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "AudioEngine.h"

namespace torna
{
struct BroadcastSettings
{
    juce::String host = "localhost", mount = "/tornadj", user = "source", password, station = "TornaDJ",
                 genre, description, url;
    int port = 8000, bitrate = 192;
    int format = 0;                 // 0 MP3, 1 Ogg Vorbis, 2 Ogg Opus
    bool publicListing = false, sendTitles = true;
    bool shoutcast = false;         // servidor Shoutcast (1 o 2) en vez de Icecast: siempre MP3, sin usuario ni punto de montaje

    void load (juce::PropertySet& p);
    void save (juce::PropertySet& p) const;
    juce::String listenUrl() const;
};

/** Emite la salida master. Un hilo propio lee de la toma sin bloqueos del motor, convierte a PCM 16 bits y
    alimenta a ffmpeg, que codifica y envía al servidor. Si la conexión cae, reintenta cada pocos segundos. */
class Broadcaster : private juce::Thread
{
public:
    enum class State { Off, Connecting, Live, Retrying, Failed };
    explicit Broadcaster (AudioEngine& e) : juce::Thread ("TornaDJ emision"), engine (e) {}
    ~Broadcaster() override { stop(); }

    void start (const BroadcastSettings& s);
    void stop();
    bool isActive() const { return isThreadRunning(); }
    State getState() const { return state.load(); }
    juce::String getMessage() const { const juce::ScopedLock l (lock); return message; }
    double secondsLive() const { return liveSamples.load() / juce::jmax (1.0, engine.getSampleRate()); }
    juce::int64 bytesSent() const { return sent.load(); }

    /** Actualiza el «sonando ahora» en el servidor (Icecast admin/metadata, solo MP3). */
    void setNowPlaying (const juce::String& artist, const juce::String& title);

    /** Argumentos de ffmpeg (públicos para las pruebas). */
    static juce::StringArray ffmpegArgs (const BroadcastSettings& s, double sampleRate, int pcmPort = 0, int outPort = 0);

private:
    void run() override;
    bool runOnce();
    static juce::String shoutcastHandshake (juce::StreamingSocket& server, const BroadcastSettings& s);
    void setStatus (State s, const juce::String& m) { state = s; const juce::ScopedLock l (lock); message = m; }
    static juce::String T (const char* s) { return juce::String::fromUTF8 (s); }

    AudioEngine& engine;
    BroadcastSettings settings;
    std::unique_ptr<AudioEngine::MasterTap> tap;
    std::atomic<State> state { State::Off };
    std::atomic<juce::int64> liveSamples { 0 }, sent { 0 };
    juce::CriticalSection lock;
    juce::String message;
};
} // namespace torna
