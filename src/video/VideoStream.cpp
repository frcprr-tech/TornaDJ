// TornaDJ — emisión en vídeo en directo
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "VideoStream.h"
#include "engine/FFmpeg.h"
#include <csignal>

namespace torna::video
{
juce::StringArray StreamTarget::serviceNames() { return { "YouTube Live", "Twitch", "Facebook Live", juce::String::fromUTF8 ("Otro servidor (RTMP/RTMPS)") }; }

juce::String StreamTarget::url() const
{
    switch (service)
    {
        case 0: return "rtmp://a.rtmp.youtube.com/live2/" + key.trim();
        case 1: return "rtmp://live.twitch.tv/app/" + key.trim();
        case 2: return "rtmps://live-api-s.facebook.com:443/rtmp/" + key.trim();
        default: return customUrl.trim() + (key.trim().isNotEmpty() ? (customUrl.endsWith ("/") ? "" : "/") + key.trim() : juce::String());
    }
}

juce::StringArray Streamer::ffmpegArgs (int videoPort, int audioPort, double sr, const juce::String& url, int kbps)
{
    juce::StringArray a { ffmpeg::tool ("ffmpeg").getFullPathName(), "-y", "-v", "error", "-nostdin",
        "-thread_queue_size", "512", "-f", "rawvideo", "-pix_fmt", "bgra", "-s", "1280x720", "-r", "30", "-i", "tcp://127.0.0.1:" + juce::String (videoPort),
        "-thread_queue_size", "1024", "-f", "f32le", "-ar", juce::String ((int) sr), "-ac", "2", "-i", "tcp://127.0.0.1:" + juce::String (audioPort),
        "-map", "0:v", "-map", "1:a",
        "-c:v", "libx264", "-preset", "veryfast", "-tune", "zerolatency", "-pix_fmt", "yuv420p",
        "-b:v", juce::String (kbps) + "k", "-maxrate", juce::String (kbps) + "k", "-bufsize", juce::String (kbps * 2) + "k",
        "-g", "60", "-keyint_min", "60",
        "-c:a", "aac", "-b:a", "160k", "-ar", "48000",
        "-f", "flv", url };
    return a;
}

static int listenOn (juce::StreamingSocket& s)
{
    auto& r = juce::Random::getSystemRandom();
    for (int i = 0; i < 60; ++i) { const int p = 22000 + r.nextInt (30000); if (s.createListener (p, "127.0.0.1")) return p; }
    return 0;
}

bool Streamer::start (const juce::String& url, int kbps, juce::String& error)
{
    stop();
    const auto ffm = ffmpeg::tool ("ffmpeg");
    if (! ffm.existsAsFile()) { error = juce::String::fromUTF8 ("Falta FFmpeg (Ajustes → Componentes)"); return false; }
    if (! (url.startsWith ("rtmp://") || url.startsWith ("rtmps://") || url.startsWith ("srt://") || url.startsWith ("file:") || juce::File::isAbsolutePath (url)))
    { error = juce::String::fromUTF8 ("Falta la clave de emisión o la dirección no es RTMP"); return false; }
   #if ! JUCE_WINDOWS
    std::signal (SIGPIPE, SIG_IGN);   // si FFmpeg se cae, escribir no debe cerrar TornaDJ
   #endif
    videoListen.close(); audioListen.close();
    const int vp = listenOn (videoListen), ap = listenOn (audioListen);
    if (vp == 0 || ap == 0) { error = juce::String::fromUTF8 ("No se pudo abrir un puerto local para FFmpeg"); return false; }
    tap = std::make_unique<AudioEngine::MasterTap> (1 << 17);
    {
        const juce::ScopedLock sl (lock);
        proc = std::make_unique<juce::ChildProcess>();
        if (! proc->start (ffmpegArgs (vp, ap, engine.getSampleRate(), url, kbps), juce::ChildProcess::wantStdErr | juce::ChildProcess::wantStdOut))
        { proc.reset(); error = juce::String::fromUTF8 ("No se pudo iniciar FFmpeg"); return false; }
        row.allocate (1280 * 4, true);
        startTime = juce::Time::getMillisecondCounterHiRes();
        written = 0;
        failed.store (false);
        lastError = {};
        running.store (true);
    }
    engine.setVideoTap (tap.get());
    startThread (juce::Thread::Priority::high);
    return true;
}

void Streamer::run()
{
    // FFmpeg abre primero la entrada de vídeo (y lee unos fotogramas para reconocerla) y luego la de audio
    for (int i = 0; i < 200 && videoConn == nullptr && ! threadShouldExit(); ++i)
    {
        if (videoListen.waitUntilReady (true, 50) == 1)
        {
            std::unique_ptr<juce::StreamingSocket> c (videoListen.waitForNextConnection());
            const juce::ScopedLock sl (lock);
            videoConn = std::move (c);
        }
        if (proc != nullptr && ! proc->isRunning()) break;
    }
    std::unique_ptr<juce::StreamingSocket> audio;
    for (int i = 0; i < 400 && audio == nullptr && ! threadShouldExit() && videoConn != nullptr; ++i)
    {
        if (audioListen.waitUntilReady (true, 50) == 1) audio.reset (audioListen.waitForNextConnection());
        if (proc != nullptr && ! proc->isRunning()) break;
    }
    if (audio == nullptr) { failed.store (true); return; }
    { float junk[2048]; while (tap->pull (junk, 1024) > 0) {} }
    std::vector<float> buf (2048 * 2);
    while (! threadShouldExit())
    {
        const int got = tap->pull (buf.data(), 2048);
        if (got <= 0)
        {
            if (proc != nullptr && ! proc->isRunning()) { failed.store (true); break; }
            juce::Thread::sleep (5);
            continue;
        }
        const int bytes = got * 2 * (int) sizeof (float);
        if (audio->write (buf.data(), bytes) != bytes) { failed.store (true); break; }
    }
}

void Streamer::pushFrame (const juce::Image& frame)
{
    const juce::ScopedLock sl (lock);
    if (videoConn == nullptr || failed.load() || frame.getWidth() != 1280 || frame.getHeight() != 720) return;
    const auto due = (juce::int64) ((juce::Time::getMillisecondCounterHiRes() - startTime) * 0.001 * 30) + 1;
    if (written >= due) return;
    const juce::Image::BitmapData bd (frame, juce::Image::BitmapData::readOnly);
    for (; written < due; ++written)
        for (int y = 0; y < 720; ++y)
        {
            const juce::uint8* line = bd.getLinePointer (y);
            if (bd.pixelFormat != juce::Image::ARGB || bd.pixelStride != 4)
            {
                for (int x = 0; x < 1280; ++x) { const auto px = bd.getPixelColour (x, y); auto* d = row.get() + x * 4; d[0] = px.getBlue(); d[1] = px.getGreen(); d[2] = px.getRed(); d[3] = 255; }
                line = row.get();
            }
            if (videoConn->write (line, 1280 * 4) != 1280 * 4) { failed.store (true); return; }
        }
}

void Streamer::stop()
{
    engine.setVideoTap (nullptr);
    signalThreadShouldExit();
    std::unique_ptr<juce::ChildProcess> p;
    {
        const juce::ScopedLock sl (lock);
        if (videoConn != nullptr) videoConn->close();   // al cerrar las entradas FFmpeg termina el archivo y se cierra
        p = std::move (proc);
    }
    videoListen.close(); audioListen.close();
    stopThread (3000);
    if (p != nullptr)
    {
        for (int i = 0; i < 40 && p->isRunning(); ++i) juce::Thread::sleep (50);
        if (p->isRunning()) p->kill();
    }
    { const juce::ScopedLock sl (lock); videoConn.reset(); }
    running.store (false);
    tap.reset();
}

juce::String Streamer::status() const
{
    if (! running.load()) return {};
    if (failed.load())
    {
        juce::String err;
        {
            const juce::ScopedLock sl (lock);
            if (lastError.isEmpty() && proc != nullptr && ! proc->isRunning()) lastError = proc->readAllProcessOutput().trim();
            err = lastError;
        }
        if (err.containsIgnoreCase ("Connection refused") || err.containsIgnoreCase ("Input/output")) err = juce::String::fromUTF8 ("el servidor rechazó la conexión (revisa la clave y que la emisión esté creada en la plataforma)");
        return juce::String::fromUTF8 ("La emisión se cortó: ") + (err.isNotEmpty() ? err.substring (0, 160) : juce::String::fromUTF8 ("sin conexión"));
    }
    const int s = (int) seconds();
    return juce::String::fromUTF8 ("● EN DIRECTO  ") + juce::String (s / 3600) + ":" + juce::String ((s / 60) % 60).paddedLeft ('0', 2) + ":" + juce::String (s % 60).paddedLeft ('0', 2);
}
} // namespace torna::video
