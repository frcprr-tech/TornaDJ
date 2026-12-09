// TornaDJ — radios por Internet
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Radio.h"
#include "FFmpeg.h"
#include "../net/Http.h"

namespace torna::radio
{
juce::var Station::toVar() const
{
    auto* o = new juce::DynamicObject();
    o->setProperty ("name", name); o->setProperty ("url", url); o->setProperty ("country", country);
    o->setProperty ("tags", tags); o->setProperty ("codec", codec); o->setProperty ("bitrate", bitrate);
    o->setProperty ("homepage", homepage); o->setProperty ("favicon", favicon);
    return juce::var (o);
}

Station Station::fromVar (const juce::var& v)
{
    Station s;
    s.name = v["name"].toString().trim(); s.url = v["url"].toString();
    if (s.url.isEmpty()) s.url = v["url_resolved"].toString();
    if (v.hasProperty ("url_resolved") && v["url_resolved"].toString().isNotEmpty()) s.url = v["url_resolved"].toString();
    s.country = v["country"].toString(); s.tags = v["tags"].toString(); s.codec = v["codec"].toString();
    s.bitrate = (int) v["bitrate"]; s.homepage = v["homepage"].toString(); s.favicon = v["favicon"].toString();
    return s;
}

std::vector<Station> parseStations (const juce::var& json)
{
    std::vector<Station> out;
    if (auto* arr = json.getArray())
        for (auto& v : *arr)
        {
            auto s = Station::fromVar (v);
            if (s.name.isNotEmpty() && s.url.startsWithIgnoreCase ("http")) out.push_back (s);
        }
    return out;
}

std::vector<Station> search (const juce::String& text, const juce::String& countryCode, juce::String& error, int limit)
{
    // varios servidores espejo: si uno falla se prueba el siguiente
    for (auto host : { "de1.api.radio-browser.info", "fi1.api.radio-browser.info", "nl1.api.radio-browser.info", "all.api.radio-browser.info" })
    {
        juce::String url = juce::String ("https://") + host + "/json/stations/search?hidebroken=true&order=clickcount&reverse=true&limit=" + juce::String (limit);
        const auto q = text.trim();
        if (q.isNotEmpty())
        {
            // «salsa» encuentra emisoras por nombre y por género
            auto byName = net::get (url + "&name=" + net::encode (q) + (countryCode.isNotEmpty() ? "&countrycode=" + countryCode : juce::String()), {}, 15);
            if (byName.status == 0) { error = byName.error; continue; }
            auto list = parseStations (byName.json());
            auto byTag = net::get (url + "&tag=" + net::encode (q.toLowerCase()) + (countryCode.isNotEmpty() ? "&countrycode=" + countryCode : juce::String()), {}, 15);
            for (auto& s : parseStations (byTag.json()))
                if (std::none_of (list.begin(), list.end(), [&] (const Station& o) { return o.url == s.url; })) list.push_back (s);
            error.clear();
            return list;
        }
        auto r = net::get (url + (countryCode.isNotEmpty() ? "&countrycode=" + countryCode : juce::String()), {}, 15);
        if (r.status == 0) { error = r.error; continue; }
        error.clear();
        return parseStations (r.json());
    }
    return {};
}

juce::String firstUrlInPlaylist (const juce::String& text)
{
    for (auto line : juce::StringArray::fromLines (text))
    {
        line = line.trim();
        if (line.startsWithIgnoreCase ("file") && line.containsChar ('=')) line = line.fromFirstOccurrenceOf ("=", false, false).trim();
        if (line.startsWithIgnoreCase ("http://") || line.startsWithIgnoreCase ("https://")) return line;
    }
    return {};
}

juce::String resolvePlaylistUrl (const juce::String& url)
{
    const auto lower = url.toLowerCase().upToFirstOccurrenceOf ("?", false, false);
    if (! (lower.endsWith (".pls") || lower.endsWith (".m3u")))   // .m3u8 (HLS) lo entiende FFmpeg directamente
        return url;
    auto r = net::get (url, {}, 10);
    const auto first = firstUrlInPlaylist (r.text());
    return first.isNotEmpty() ? first : url;
}

// ------------------------------------------------------------------------------------------------
Receiver::Receiver (const Station& s, double deviceSampleRate)
    : juce::Thread ("TornaDJ radio"), station (s), sr (deviceSampleRate > 0 ? deviceSampleRate : 48000.0)
{
    stream = std::make_shared<LiveStream> ((int) (sr * 20.0));
    stream->prebufferFrames = (int) (sr * 2.0);
    statusText = juce::String::fromUTF8 ("Conectando…");
}

Receiver::~Receiver()
{
    signalThreadShouldExit();
    { const juce::ScopedLock sl (procLock); if (current != nullptr) current->kill(); }
    stopThread (4000);
}

void Receiver::run()
{
    backgroundPriority (5);
    stream->producerAlive.store (true);
    const auto exe = ffmpeg::tool ("ffmpeg");
    if (! exe.existsAsFile()) { setStatus (juce::String::fromUTF8 ("Falta FFmpeg: instálalo en Ajustes → Componentes")); stream->producerAlive.store (false); return; }
    const auto url = resolvePlaylistUrl (station.url);
    int failures = 0;
    std::vector<char> raw (1 << 16);
    std::vector<float> frames;
    while (! threadShouldExit())
    {
        juce::ChildProcess p;
        juce::StringArray args { exe.getFullPathName(), "-nostdin", "-hide_banner", "-loglevel", "error",
            "-reconnect", "1", "-reconnect_streamed", "1", "-reconnect_delay_max", "10", "-user_agent", net::kUserAgent,
            "-i", url, "-vn", "-ac", "2", "-ar", juce::String ((int) sr), "-f", "f32le", "pipe:1" };
        if (url.startsWith ("pulse:"))   // sonido de otra aplicación (salida virtual de PipeWire/PulseAudio), con poca latencia
            args = { exe.getFullPathName(), "-nostdin", "-hide_banner", "-loglevel", "error", "-fragment_size", "1920",
                     "-f", "pulse", "-i", url.fromFirstOccurrenceOf ("pulse:", false, false),
                     "-ac", "2", "-ar", juce::String ((int) sr), "-f", "f32le", "pipe:1" };
        setStatus (failures == 0 ? juce::String::fromUTF8 ("Conectando…") : juce::String::fromUTF8 ("Reconectando…"));
        if (! p.start (args, juce::ChildProcess::wantStdOut)) { setStatus (juce::String::fromUTF8 ("No se pudo iniciar FFmpeg")); break; }
        { const juce::ScopedLock sl (procLock); current = &p; }
        size_t carry = 0;
        juce::int64 gotThisTime = 0;
        while (! threadShouldExit())
        {
            const int n = p.readProcessOutput (raw.data() + carry, (int) (raw.size() - carry));
            if (n <= 0) break;
            const size_t total = carry + (size_t) n;
            const size_t whole = total / 8 * 8;                       // cuadros completos (2 × float)
            frames.resize (whole / 4);
            std::memcpy (frames.data(), raw.data(), whole);
            carry = total - whole;
            if (carry > 0) std::memmove (raw.data(), raw.data() + whole, carry);
            int done = 0; const int count = (int) (whole / 8);
            while (done < count && ! threadShouldExit())
            {
                done += stream->push (frames.data() + done * 2, count - done);
                if (done < count) juce::Thread::sleep (20);             // colchón lleno: el plato está en pausa o va justo
            }
            gotThisTime += count;
            framesReceived.fetch_add (count);
            if (gotThisTime > 0 && ! receiving.load()) { receiving.store (true); setStatus (juce::String::fromUTF8 ("En el aire")); failures = 0; }
        }
        { const juce::ScopedLock sl (procLock); current = nullptr; }
        p.kill();
        receiving.store (false);
        if (threadShouldExit()) break;
        ++failures;
        if (gotThisTime == 0 && failures >= 3)
        {
            setStatus (juce::String::fromUTF8 ("La emisora no responde (puede estar fuera del aire o sin Internet)"));
            break;
        }
        setStatus (juce::String::fromUTF8 ("Se cortó: reconectando…"));
        for (int i = 0; i < 30 && ! threadShouldExit(); ++i) juce::Thread::sleep (100);
    }
    stream->producerAlive.store (false);
}
} // namespace torna::radio
