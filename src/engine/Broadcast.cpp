// TornaDJ — emisión en directo
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Broadcast.h"
#include "FFmpeg.h"
#include <csignal>

namespace torna
{
static juce::String T (const char* s) { return juce::String::fromUTF8 (s); }
void BroadcastSettings::load (juce::PropertySet& p)
{
    host = p.getValue ("bcHost", host);  port = p.getIntValue ("bcPort", port);
    mount = p.getValue ("bcMount", mount); user = p.getValue ("bcUser", user);
    password = p.getValue ("bcPass", password); station = p.getValue ("bcName", station);
    genre = p.getValue ("bcGenre", genre); description = p.getValue ("bcDesc", description); url = p.getValue ("bcUrl", url);
    bitrate = p.getIntValue ("bcBitrate", bitrate); format = p.getIntValue ("bcFormat", format);
    publicListing = p.getBoolValue ("bcPublic", publicListing); sendTitles = p.getBoolValue ("bcTitles", sendTitles);
    shoutcast = p.getBoolValue ("bcShoutcast", shoutcast);
}

void BroadcastSettings::save (juce::PropertySet& p) const
{
    p.setValue ("bcHost", host); p.setValue ("bcPort", port); p.setValue ("bcMount", mount); p.setValue ("bcUser", user);
    p.setValue ("bcPass", password); p.setValue ("bcName", station); p.setValue ("bcGenre", genre);
    p.setValue ("bcDesc", description); p.setValue ("bcUrl", url); p.setValue ("bcBitrate", bitrate);
    p.setValue ("bcFormat", format); p.setValue ("bcPublic", publicListing); p.setValue ("bcTitles", sendTitles);
    p.setValue ("bcShoutcast", shoutcast);
}

static juce::String cleanMount (juce::String m)
{
    m = m.trim();
    if (! m.startsWithChar ('/')) m = "/" + m;
    return m;
}

juce::String BroadcastSettings::listenUrl() const
{
    if (shoutcast) return "http://" + host.trim() + ":" + juce::String (port) + "/";
    return "http://" + host.trim() + ":" + juce::String (port) + cleanMount (mount);
}

juce::StringArray Broadcaster::ffmpegArgs (const BroadcastSettings& s, double sr, int pcmPort, int outPort)
{
    // la mezcla entra por un puerto local (TornaDJ escucha, ffmpeg se conecta): funciona igual en Linux y en Windows
    juce::StringArray a { ffmpeg::tool ("ffmpeg").getFullPathName(), "-hide_banner", "-loglevel", "error", "-nostdin",
                          "-f", "s16le", "-ar", juce::String ((int) sr), "-ac", "2",
                          "-i", pcmPort > 0 ? "tcp://127.0.0.1:" + juce::String (pcmPort) : juce::String ("pipe:0") };
    const int rate = s.format == 2 && ! s.shoutcast ? 48000 : (sr > 48000 ? 48000 : (int) sr);
    a.addArray ({ "-ar", juce::String (rate) });
    if (s.format == 0 || s.shoutcast) a.addArray ({ "-c:a", "libmp3lame", "-b:a", juce::String (s.bitrate) + "k", "-content_type", "audio/mpeg", "-f", "mp3" });
    else if (s.format == 1) a.addArray ({ "-c:a", "libvorbis", "-b:a", juce::String (s.bitrate) + "k", "-content_type", "application/ogg", "-f", "ogg" });
    else                    a.addArray ({ "-c:a", "libopus", "-b:a", juce::String (s.bitrate) + "k", "-content_type", "application/ogg", "-f", "ogg" });
    if (s.shoutcast)
    {
        // Shoutcast: ffmpeg solo codifica; TornaDJ habla con el servidor (protocolo de fuente de Shoutcast 1, que Shoutcast 2 también acepta)
        a.removeString ("-content_type"); a.removeString ("audio/mpeg");
        a.add ("tcp://127.0.0.1:" + juce::String (outPort));
        return a;
    }
    a.addArray ({ "-ice_name", s.station, "-ice_public", s.publicListing ? "1" : "0" });
    if (s.genre.isNotEmpty()) a.addArray ({ "-ice_genre", s.genre });
    if (s.description.isNotEmpty()) a.addArray ({ "-ice_description", s.description });
    if (s.url.isNotEmpty()) a.addArray ({ "-ice_url", s.url });
    a.add ("icecast://" + juce::URL::addEscapeChars (s.user.trim(), true) + ":" + juce::URL::addEscapeChars (s.password, true)
           + "@" + s.host.trim() + ":" + juce::String (s.port) + cleanMount (s.mount));
    return a;
}

void Broadcaster::start (const BroadcastSettings& s)
{
    stop();
    settings = s;
    liveSamples = 0; sent = 0;
   #if ! JUCE_WINDOWS
    signal (SIGPIPE, SIG_IGN);   // si el servidor corta, write() devuelve error en vez de matar el programa
   #endif
    tap = std::make_unique<AudioEngine::MasterTap> (1 << 17);
    engine.setMasterTap (tap.get());
    setStatus (State::Connecting, T ("Conectando con ") + s.host + T ("…"));
    startThread();
}

void Broadcaster::stop()
{
    signalThreadShouldExit();
    stopThread (4000);
    engine.setMasterTap (nullptr);
    tap.reset();
    if (state.load() != State::Failed) setStatus (State::Off, {});
}

void Broadcaster::run()
{
    int attempt = 0;
    while (! threadShouldExit())
    {
        const bool wasLive = runOnce();
        if (threadShouldExit()) break;
        attempt = wasLive ? 1 : attempt + 1;
        if (! wasLive && attempt >= 6)
        {
            setStatus (State::Failed, getMessage());
            break;
        }
        // reintento: se descarta el audio acumulado para no emitir con retraso
        for (int i = 0; i < 50 && ! threadShouldExit(); ++i)
        {
            float junk[2048];
            while (tap->pull (junk, 1024) > 0) {}
            wait (100);
        }
    }
}

static int listenLocal (juce::StreamingSocket& s)
{
    auto& r = juce::Random::getSystemRandom();
    for (int i = 0; i < 60; ++i)
    {
        const int p = 21000 + r.nextInt (30000);
        if (s.createListener (p, "127.0.0.1")) return p;
    }
    return 0;
}

static juce::String readLine (juce::StreamingSocket& s, int timeoutMs)
{
    juce::String line;
    const auto t0 = juce::Time::getMillisecondCounter();
    char c = 0;
    while (juce::Time::getMillisecondCounter() - t0 < (juce::uint32) timeoutMs)
    {
        if (s.waitUntilReady (true, 100) != 1) continue;
        if (s.read (&c, 1, true) != 1) break;
        if (c == '\n') return line.trimEnd();
        line += juce::String::charToString ((juce::juce_wchar) (juce::uint8) c);
    }
    return line.isEmpty() ? juce::String ("(sin respuesta)") : line;
}

juce::String Broadcaster::shoutcastHandshake (juce::StreamingSocket& srv, const BroadcastSettings& s)
{
    // fuente Shoutcast 1: al puerto del servidor + 1 se manda la contraseña; responde «OK2» y luego van las cabeceras icy-
    if (! srv.connect (s.host.trim(), s.port + 1, 5000))
        return T ("no hay ningún servidor Shoutcast escuchando en ") + s.host.trim() + ":" + juce::String (s.port + 1)
             + T (" (Shoutcast recibe la fuente en el puerto de los oyentes + 1)");
    const auto pw = s.password + "\r\n";
    srv.write (pw.toRawUTF8(), (int) pw.getNumBytesAsUTF8());
    const auto reply = readLine (srv, 5000);
    if (! reply.startsWithIgnoreCase ("OK"))
        return reply.containsIgnoreCase ("invalid") || reply.containsIgnoreCase ("denied") ? T ("el servidor rechazó la contraseña")
                                                                                         : T ("el servidor respondió: ") + reply.substring (0, 80);
    // el resto de la respuesta (icy-caps…) hasta la línea vacía, si la manda
    for (int i = 0; i < 8 && srv.waitUntilReady (true, 150) == 1; ++i) if (readLine (srv, 300).isEmpty()) break;
    juce::String h;
    h << "icy-name:" << s.station << "\r\n" << "icy-genre:" << s.genre << "\r\n" << "icy-pub:" << (s.publicListing ? "1" : "0") << "\r\n"
      << "icy-br:" << s.bitrate << "\r\n" << "icy-url:" << s.url << "\r\n" << "icy-description:" << s.description << "\r\n"
      << "content-type:audio/mpeg\r\n\r\n";
    srv.write (h.toRawUTF8(), (int) h.getNumBytesAsUTF8());
    return {};
}

bool Broadcaster::runOnce()
{
    const double sr = engine.getSampleRate();
    juce::StreamingSocket pcmListen, outListen, server;
    std::unique_ptr<juce::StreamingSocket> pcm, encoded;
    const int pcmPort = listenLocal (pcmListen);
    const int outPort = settings.shoutcast ? listenLocal (outListen) : 0;
    if (pcmPort == 0 || (settings.shoutcast && outPort == 0)) { setStatus (State::Failed, T ("No se pudo abrir un puerto local para el codificador")); return false; }
    if (settings.shoutcast)
    {
        const auto why = shoutcastHandshake (server, settings);
        if (why.isNotEmpty()) { setStatus (State::Retrying, T ("No se pudo conectar (") + why + T ("). Reintentando…")); return false; }
    }

    juce::ChildProcess proc;
    if (! proc.start (ffmpegArgs (settings, sr, pcmPort, outPort), juce::ChildProcess::wantStdErr | juce::ChildProcess::wantStdOut))
    { setStatus (State::Failed, T ("No se pudo ejecutar FFmpeg")); return false; }
    for (int i = 0; i < 100 && pcm == nullptr && ! threadShouldExit() && proc.isRunning(); ++i)
        if (pcmListen.waitUntilReady (true, 100) == 1) pcm.reset (pcmListen.waitForNextConnection());

    bool live = false, broken = pcm == nullptr;
    if (! broken)
    {
        // vacía lo que se acumuló mientras arrancaba para empezar «en directo»
        { float junk[2048]; while (tap->pull (junk, 1024) > 0) {} }
        const int chunk = 1024;
        std::vector<float> f ((size_t) chunk * 2);
        std::vector<juce::int16> pcmBuf ((size_t) chunk * 2);
        std::vector<char> fwd (32768);
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        while (! threadShouldExit())
        {
            if (settings.shoutcast)
            {
                // lo que codifica ffmpeg se reenvía al servidor Shoutcast
                if (encoded == nullptr && outListen.waitUntilReady (true, 0) == 1) encoded.reset (outListen.waitForNextConnection());
                while (encoded != nullptr && encoded->waitUntilReady (true, 0) == 1)
                {
                    const int n = encoded->read (fwd.data(), (int) fwd.size(), false);
                    if (n <= 0) { broken = true; break; }
                    if (server.write (fwd.data(), n) != n) { broken = true; break; }
                    sent += n;
                }
                if (broken) break;
            }
            const int got = tap->pull (f.data(), chunk);
            if (got == 0)
            {
                if (! proc.isRunning()) { broken = true; break; }
                wait (5);
                continue;
            }
            for (int i = 0; i < got * 2; ++i)
                pcmBuf[(size_t) i] = (juce::int16) juce::jlimit (-32767, 32767, (int) std::lrint (f[(size_t) i] * 32767.0f));
            const int bytes = got * 4;
            if (pcm->write (pcmBuf.data(), bytes) != bytes) { broken = true; break; }
            if (! settings.shoutcast) sent += bytes;
            liveSamples += got;
            // ffmpeg conecta al arrancar: si sigue vivo tras 2 s, el servidor aceptó la emisión
            if (! live && juce::Time::getMillisecondCounterHiRes() - t0 > 2000.0 && proc.isRunning() && (! settings.shoutcast || encoded != nullptr))
            {
                live = true;
                setStatus (State::Live, T ("En directo: ") + settings.listenUrl());
            }
        }
    }
    // cierre ordenado: al cerrar la entrada ffmpeg termina; si no, se le fuerza
    pcm.reset();
    for (int i = 0; i < 30 && proc.isRunning(); ++i) juce::Thread::sleep (50);
    if (proc.isRunning()) proc.kill();
    const auto err = proc.readAllProcessOutput().trim();
    encoded.reset();
    server.close();
    if (threadShouldExit()) return live;

    juce::String why;
    if (err.containsIgnoreCase ("401") || err.containsIgnoreCase ("Unauthorized")) why = T ("el servidor rechazó el usuario o la contraseña");
    else if (err.containsIgnoreCase ("403") || err.containsIgnoreCase ("Forbidden")) why = T ("el punto de montaje está ocupado o no permitido");
    else if (err.containsIgnoreCase ("Connection refused")) why = T ("no hay ningún servidor escuchando en esa dirección y puerto");
    else if (err.containsIgnoreCase ("resolve") || err.containsIgnoreCase ("Name or service")) why = T ("no se encuentra el servidor (revisa la dirección)");
    else if (err.containsIgnoreCase ("timed out")) why = T ("el servidor no responde");
    else why = err.isNotEmpty() ? err.getLastCharacters (160) : T ("la conexión se cortó");
    setStatus (State::Retrying, (live ? T ("Se perdió la conexión (") : T ("No se pudo conectar (")) + why + T ("). Reintentando…"));
    return live;
}

void Broadcaster::setNowPlaying (const juce::String& artist, const juce::String& title)
{
    if (! settings.sendTitles || (settings.format != 0 && ! settings.shoutcast) || state.load() != State::Live) return;
    const auto song = artist.isNotEmpty() ? artist + " - " + title : title;
    const auto s = settings;
    juce::Thread::launch ([s, song]
    {
        if (s.shoutcast)
        {
            // Shoutcast: admin.cgi con la contraseña de la fuente
            juce::URL u ("http://" + s.host.trim() + ":" + juce::String (s.port) + "/admin.cgi");
            u = u.withParameter ("pass", s.password).withParameter ("mode", "updinfo").withParameter ("song", song);
            auto st = u.createInputStream (juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                                               .withExtraHeaders ("User-Agent: Mozilla/5.0 (TornaDJ)").withConnectionTimeoutMs (4000));
            if (st != nullptr) st->readEntireStreamAsString();
            return;
        }
        juce::URL u ("http://" + s.host.trim() + ":" + juce::String (s.port) + "/admin/metadata");
        u = u.withParameter ("mount", cleanMount (s.mount)).withParameter ("mode", "updinfo").withParameter ("song", song);
        juce::MemoryOutputStream auth;
        juce::Base64::convertToBase64 (auth, (s.user.trim() + ":" + s.password).toRawUTF8(), (s.user.trim() + ":" + s.password).getNumBytesAsUTF8());
        auto stream = u.createInputStream (juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                                               .withExtraHeaders ("Authorization: Basic " + auth.toString())
                                               .withConnectionTimeoutMs (4000));
        if (stream != nullptr) stream->readEntireStreamAsString();
    });
}
} // namespace torna
