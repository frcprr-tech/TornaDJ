// TornaDJ — emisión en vídeo en directo (YouTube, Twitch, Facebook o cualquier servidor RTMP).
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "engine/AudioEngine.h"
#include <juce_graphics/juce_graphics.h>
#include <cstdio>

namespace torna::video
{
struct StreamTarget
{
    int service = 0;                // 0 YouTube, 1 Twitch, 2 Facebook, 3 personalizado
    juce::String key, customUrl;
    int videoKbps = 4500;
    juce::String url() const;
    static juce::StringArray serviceNames();
};

/** FFmpeg recibe la imagen del mezclador de vídeo (con la marca, si se eligió) y el sonido del master por
    dos puertos locales (127.0.0.1; igual en Linux y en Windows); codifica H.264 + AAC y envía en FLV por RTMP(S). */
class Streamer : private juce::Thread
{
public:
    explicit Streamer (AudioEngine& e) : juce::Thread (juce::String::fromUTF8 ("TornaDJ emisión de vídeo")), engine (e) {}
    ~Streamer() override { stop(); }
    bool start (const juce::String& url, int videoKbps, juce::String& error);
    void stop();
    bool isLive() const { return running.load() && ! failed.load(); }
    void pushFrame (const juce::Image& frame);     // desde el hilo del compositor
    juce::String status() const;
    double seconds() const { return isLive() ? (juce::Time::getMillisecondCounterHiRes() - startTime) * 0.001 : 0.0; }
    /** Argumentos de FFmpeg (públicos para las pruebas). */
    static juce::StringArray ffmpegArgs (int videoPort, int audioPort, double sampleRate, const juce::String& url, int videoKbps);
private:
    void run() override;   // acepta las conexiones de FFmpeg y le lleva el audio
    AudioEngine& engine;
    std::unique_ptr<AudioEngine::MasterTap> tap;
    mutable juce::CriticalSection lock;
    std::unique_ptr<juce::ChildProcess> proc;
    juce::StreamingSocket videoListen, audioListen;
    std::unique_ptr<juce::StreamingSocket> videoConn;
    std::atomic<bool> running { false }, failed { false };
    mutable juce::String lastError;
    juce::HeapBlock<juce::uint8> row;
    double startTime = 0;
    juce::int64 written = 0;
};
} // namespace torna::video
