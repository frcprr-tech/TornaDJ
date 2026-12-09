// TornaDJ — pasar un CD de audio a la biblioteca
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "CdRip.h"
#include "WinCd.h"
#include "engine/FFmpeg.h"
#include "net/Http.h"
#include "net/Identify.h"
#include <juce_audio_formats/juce_audio_formats.h>

namespace torna::cdrip
{
namespace
{
juce::String U (const char* s) { return juce::String::fromUTF8 (s); }

// SHA-1 (solo para el identificador de MusicBrainz; JUCE no lo trae)
std::array<juce::uint8, 20> sha1 (const juce::String& text)
{
    const auto utf8 = text.toStdString();
    std::vector<juce::uint8> msg (utf8.begin(), utf8.end());
    const juce::uint64 bits = (juce::uint64) msg.size() * 8;
    msg.push_back (0x80);
    while (msg.size() % 64 != 56) msg.push_back (0);
    for (int i = 7; i >= 0; --i) msg.push_back ((juce::uint8) (bits >> (i * 8)));
    juce::uint32 h[5] = { 0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0 };
    auto rol = [] (juce::uint32 v, int n) { return (v << n) | (v >> (32 - n)); };
    for (size_t chunk = 0; chunk < msg.size(); chunk += 64)
    {
        juce::uint32 w[80];
        for (int i = 0; i < 16; ++i)
            w[i] = (juce::uint32) msg[chunk + (size_t) i * 4] << 24 | (juce::uint32) msg[chunk + (size_t) i * 4 + 1] << 16
                   | (juce::uint32) msg[chunk + (size_t) i * 4 + 2] << 8 | (juce::uint32) msg[chunk + (size_t) i * 4 + 3];
        for (int i = 16; i < 80; ++i) w[i] = rol (w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        juce::uint32 a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 80; ++i)
        {
            juce::uint32 f, k;
            if (i < 20) { f = (b & c) | (~b & d); k = 0x5A827999; }
            else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1; }
            else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDC; }
            else { f = b ^ c ^ d; k = 0xCA62C1D6; }
            const juce::uint32 t = rol (a, 5) + f + e + k + w[i];
            e = d; d = c; c = rol (b, 30); b = a; a = t;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
    }
    std::array<juce::uint8, 20> out {};
    for (int i = 0; i < 20; ++i) out[(size_t) i] = (juce::uint8) (h[i / 4] >> (24 - (i % 4) * 8));
    return out;
}

juce::String hex8 (juce::uint32 v) { return juce::String::toHexString ((juce::int64) v).paddedLeft ('0', 8).toUpperCase(); }

juce::String credit (const juce::var& credits)
{
    juce::String s;
    if (auto* a = credits.getArray())
        for (auto& c : *a) s << c["name"].toString() << c["joinphrase"].toString();
    return s.trim();
}

juce::uint32 readLE32 (const juce::uint8* p) { return (juce::uint32) p[0] | (juce::uint32) p[1] << 8 | (juce::uint32) p[2] << 16 | (juce::uint32) p[3] << 24; }
} // namespace

Toc parseToc (const juce::String& text)
{
    Toc t;
    std::vector<int> lengths;
    for (auto line : juce::StringArray::fromLines (text))
    {
        auto tok = juce::StringArray::fromTokens (line.trim(), " \t", "");
        tok.removeEmptyStrings();
        if (tok.size() < 5 || ! tok[0].endsWithChar ('.') || ! tok[0].dropLastCharacters (1).containsOnly ("0123456789")) continue;
        const int n = tok[0].getIntValue();
        if (! tok[1].containsOnly ("0123456789") || ! tok[3].containsOnly ("0123456789")) continue;
        if (t.start.empty()) t.first = n;
        t.last = n;
        lengths.push_back (tok[1].getIntValue());
        t.start.push_back (tok[3].getIntValue());
    }
    if (! t.start.empty()) t.leadout = t.start.back() + lengths.back();
    return t;
}

juce::String musicBrainzId (const Toc& t)
{
    if (! t.valid()) return {};
    juce::String s;
    s << juce::String::toHexString (t.first).paddedLeft ('0', 2).toUpperCase() << juce::String::toHexString (t.last).paddedLeft ('0', 2).toUpperCase();
    s << hex8 ((juce::uint32) t.leadout + 150);
    for (int i = 0; i < 99; ++i)
        s << hex8 (i < t.tracks() ? (juce::uint32) t.start[(size_t) i] + 150 : 0);
    const auto d = sha1 (s);
    return juce::Base64::toBase64 (d.data(), d.size()).replaceCharacters ("+/=", "._-");
}

juce::uint32 freedbId (const Toc& t)
{
    if (! t.valid()) return 0;
    juce::uint32 n = 0;
    for (int s : t.start)
        for (int sec = (s + 150) / 75; sec > 0; sec /= 10) n += (juce::uint32) (sec % 10);
    const juce::uint32 len = (juce::uint32) ((t.leadout + 150) / 75 - (t.start.front() + 150) / 75);
    return ((n % 255) << 24) | (len << 8) | (juce::uint32) t.tracks();
}

juce::String musicBrainzTocParam (const Toc& t)
{
    juce::String s;
    s << t.first << "+" << t.last << "+" << (t.leadout + 150);
    for (int v : t.start) s << "+" << (v + 150);
    return s;
}

ArIds accurateRipIds (const Toc& t)
{
    ArIds r;
    for (int i = 0; i < t.tracks(); ++i)
    {
        const auto o = (juce::uint32) t.start[(size_t) i];
        r.id1 += o;
        r.id2 += (o > 0 ? o : 1u) * (juce::uint32) (i + 1);
    }
    r.id1 += (juce::uint32) t.leadout;
    r.id2 += (juce::uint32) t.leadout * (juce::uint32) (t.tracks() + 1);
    r.cddb = freedbId (t);
    return r;
}

juce::String accurateRipUrl (const Toc& t)
{
    const auto id = accurateRipIds (t);
    auto h = [] (juce::uint32 v) { return juce::String::toHexString ((juce::int64) v).paddedLeft ('0', 8); };
    return "http://www.accuraterip.com/accuraterip/" + juce::String::toHexString ((int) (id.id1 & 0xF)) + "/"
           + juce::String::toHexString ((int) ((id.id1 >> 4) & 0xF)) + "/" + juce::String::toHexString ((int) ((id.id1 >> 8) & 0xF))
           + "/dBAR-" + juce::String (t.tracks()).paddedLeft ('0', 3) + "-" + h (id.id1) + "-" + h (id.id2) + "-" + h (id.cddb) + ".bin";
}

std::vector<ArPressing> parseAccurateRip (const juce::MemoryBlock& data, int tracks)
{
    std::vector<ArPressing> out;
    const auto* p = static_cast<const juce::uint8*> (data.getData());
    size_t pos = 0;
    const size_t size = data.getSize();
    while (pos + 13 <= size)
    {
        const int n = p[pos];
        pos += 13;
        if (n <= 0 || pos + (size_t) n * 9 > size) break;
        ArPressing pr;
        for (int i = 0; i < n; ++i, pos += 9)
        {
            pr.confidence.push_back (p[pos]);
            pr.crc.push_back (readLE32 (p + pos + 1));
        }
        if (n == tracks) out.push_back (std::move (pr));
    }
    return out;
}

ArCrc accurateRipCrc (const juce::int16* x, size_t frames, int trackNumber, int totalTracks)
{
    ArCrc r;
    const juce::uint32 from = trackNumber == 1 ? 2940u : 0u;
    const juce::uint32 to = (juce::uint32) frames - (trackNumber == totalTracks ? 2940u : 0u);
    juce::uint32 mul = 1;
    for (size_t i = 0; i < frames; ++i, ++mul)
    {
        if (mul < from || mul > to) continue;
        const juce::uint32 v = (juce::uint32) (juce::uint16) x[i * 2] | (juce::uint32) (juce::uint16) x[i * 2 + 1] << 16;
        r.v1 += v * mul;
        const juce::uint64 p = (juce::uint64) v * mul;
        r.v2 += (juce::uint32) (p & 0xFFFFFFFFu) + (juce::uint32) (p >> 32);
    }
    return r;
}

bool accurateRipCrcOfWav (const juce::File& wav, int trackNumber, int totalTracks, ArCrc& out)
{
    juce::WavAudioFormat fmt;
    std::unique_ptr<juce::AudioFormatReader> r (fmt.createReaderFor (wav.createInputStream().release(), true));
    if (r == nullptr || r->numChannels != 2 || r->bitsPerSample != 16) return false;
    const auto n = (size_t) r->lengthInSamples;
    std::vector<int> l (n), rr (n);
    int* dest[2] = { l.data(), rr.data() };
    if (! r->read (dest, 2, 0, (int) n, false)) return false;
    std::vector<juce::int16> x (n * 2);
    for (size_t i = 0; i < n; ++i) { x[i * 2] = (juce::int16) (l[i] >> 16); x[i * 2 + 1] = (juce::int16) (rr[i] >> 16); }
    out = accurateRipCrc (x.data(), n, trackNumber, totalTracks);
    return true;
}

ArMatch matchAccurateRip (const std::vector<ArPressing>& db, int trackIndex, const ArCrc& crc)
{
    ArMatch m;
    m.inDatabase = ! db.empty();
    for (const auto& p : db)
    {
        if (trackIndex < 0 || trackIndex >= (int) p.crc.size()) continue;
        const auto c = p.crc[(size_t) trackIndex];
        const int conf = p.confidence[(size_t) trackIndex];
        if (c == crc.v2 && conf > m.confidence) { m.confidence = conf; m.version = 2; }
        else if (c == crc.v1 && conf > m.confidence) { m.confidence = conf; m.version = 1; }
    }
    return m;
}

juce::String ReadStats::text() const
{
    juce::StringArray s;
    if (skips) s.add (juce::String (skips) + U (" trozos sin poder leer"));
    if (errors) s.add (juce::String (errors) + U (" errores del lector"));
    if (scratches) s.add (juce::String (scratches) + U (" rayones"));
    if (repairs + dropped) s.add (juce::String (repairs + dropped) + U (" reparaciones"));
    return s.isEmpty() ? U ("lectura limpia") : s.joinIntoString (", ");
}

bool parseProgressLine (const juce::String& line, ReadStats& s)
{
    const auto l = line.trim();
    if (! l.startsWith ("##:")) return false;
    const auto what = l.fromFirstOccurrenceOf ("[", false, false).upToFirstOccurrenceOf ("]", false, false).trim();
    if (l.contains ("@")) s.lastPos = l.fromLastOccurrenceOf ("@", false, false).trim().getLargeIntValue();
    if (what == "scratch") ++s.scratches;
    else if (what == "skip") ++s.skips;
    else if (what == "repair") ++s.repairs;
    else if (what == "jitter") ++s.jitter;
    else if (what == "dropped" || what == "duped") ++s.dropped;
    else if (what == "transport error" || what == "read error") ++s.errors;
    return true;
}

juce::File cdparanoiaProgram()
{
    const auto env = juce::SystemStats::getEnvironmentVariable ("TORNADJ_CDPARANOIA", {});
    if (env.isNotEmpty()) return juce::File (env);
    for (auto p : { "/usr/bin/cdparanoia", "/usr/local/bin/cdparanoia", "/usr/bin/cd-paranoia" })
        if (juce::File (p).existsAsFile()) return juce::File (p);
    return {};
}

bool readToc (const juce::String& device, Toc& toc, juce::String& error)
{
   #if JUCE_WINDOWS
    if (juce::SystemStats::getEnvironmentVariable ("TORNADJ_CDPARANOIA", {}).isEmpty())
        return wincd::readToc (device, toc, error);   // Windows: el lector de CD de JUCE (no hay cdparanoia)
   #endif
    const auto exe = cdparanoiaProgram();
    if (! exe.existsAsFile()) { error = U ("Falta cdparanoia (instálalo: sudo apt install cdparanoia)."); return false; }
    juce::ChildProcess p;
    juce::StringArray args { exe.getFullPathName(), "-Q" };
    if (device.isNotEmpty()) args.addArray ({ "-d", device });
    if (! p.start (args, juce::ChildProcess::wantStdOut | juce::ChildProcess::wantStdErr)) { error = U ("No se pudo ejecutar cdparanoia."); return false; }
    const auto out = p.readAllProcessOutput();
    p.waitForProcessToFinish (30000);
    toc = parseToc (out);
    if (toc.valid()) return true;
    if (out.containsIgnoreCase ("no medium") || out.containsIgnoreCase ("Unable to open disc") || out.containsIgnoreCase ("No disc"))
        error = U ("No hay un CD en la unidad (o todavía está girando: espera unos segundos y vuelve a probar).");
    else if (out.containsIgnoreCase ("permission"))
        error = U ("No hay permiso para leer la unidad de CD (tu usuario debe estar en el grupo «cdrom»).");
    else if (out.containsIgnoreCase ("no cdrom") || out.containsIgnoreCase ("Unable to find"))
        error = U ("No se encuentra ninguna unidad de CD.");
    else if (out.containsIgnoreCase ("cdparanoia III") || out.trim().isEmpty())
        error = U ("No se encontró un CD de audio: mete el disco (o espera a que deje de girar) y vuelve a pulsar «Leer el CD». "
                   "Si es un CD de datos (MP3), cópialo como cualquier carpeta.");
    else
        error = U ("No se pudo leer el índice del CD: ") + out.trim().getLastCharacters (200);
    return false;
}

std::vector<Album> parseMusicBrainzDisc (const juce::var& json, const juce::String& discId, int tracks)
{
    std::vector<Album> out;
    if (auto* rels = json["releases"].getArray())
        for (auto& r : *rels)
        {
            const juce::var* medium = nullptr;
            if (auto* media = r["media"].getArray())
            {
                for (auto& m : *media)
                    if (auto* discs = m["discs"].getArray())
                        for (auto& d : *discs) if (discId.isNotEmpty() && d["id"].toString() == discId) medium = &m;
                if (medium == nullptr)
                    for (auto& m : *media) if (m["tracks"].getArray() != nullptr && m["tracks"].getArray()->size() == tracks) { medium = &m; break; }
            }
            if (medium == nullptr) continue;
            Album a;
            a.artist = credit (r["artist-credit"]);
            a.title = r["title"].toString();
            a.year = r["date"].toString().substring (0, 4);
            a.releaseId = r["id"].toString();
            a.country = r["country"].toString();
            if (auto* li = r["label-info"].getArray(); li != nullptr && ! li->isEmpty()) a.label = (*li)[0]["label"]["name"].toString();
            if (auto* tr = (*medium)["tracks"].getArray())
                for (auto& t : *tr)
                {
                    auto title = t["title"].toString();
                    if (title.isEmpty()) title = t["recording"]["title"].toString();
                    a.tracks.add (title);
                    auto ta = credit (t["artist-credit"]);
                    if (ta.isEmpty()) ta = credit (t["recording"]["artist-credit"]);
                    a.trackArtists.add (ta.isEmpty() ? a.artist : ta);
                }
            if (a.tracks.size() != tracks) continue;
            bool dup = false;
            for (auto& o : out) if (o.artist == a.artist && o.title == a.title && o.year == a.year && o.tracks == a.tracks) dup = true;
            if (! dup) out.push_back (a);
        }
    return out;
}

std::vector<Album> lookup (const Toc& t, juce::String& error)
{
    const auto id = musicBrainzId (t);
    const auto res = identify::mbGet ("https://musicbrainz.org/ws/2/discid/" + id + "?toc=" + musicBrainzTocParam (t)
                                      + "&inc=artist-credits+recordings+labels&fmt=json", 20);
    if (res.status == 404) return {};
    if (! res.ok()) { error = res.error.isNotEmpty() ? res.error : U ("MusicBrainz no contestó (error ") + juce::String (res.status) + ")"; return {}; }
    return parseMusicBrainzDisc (res.json(), id, t.tracks());
}

juce::String extension (Format f) { return f == Format::Mp3 ? ".mp3" : f == Format::Ogg ? ".ogg" : ".flac"; }

juce::String safeName (const juce::String& s)
{
    auto r = s.replaceCharacters ("/\\:*?\"<>|", "-________").removeCharacters ("\r\n\t").trim();
    while (r.endsWithChar ('.') || r.endsWithChar (' ')) r = r.dropLastCharacters (1);
    while (r.startsWithChar ('.')) r = r.substring (1);
    if (r.length() > 120) r = r.substring (0, 120).trim();
    return r;
}

juce::File destinationFor (const juce::File& root, const Album& a, int i, Format f)
{
    auto artist = safeName (a.artist); if (artist.isEmpty()) artist = U ("Artista desconocido");
    auto album = safeName (a.title); if (album.isEmpty()) album = U ("Disco sin título");
    if (a.year.isNotEmpty()) album << " (" << a.year << ")";
    auto title = safeName (a.tracks[i]); if (title.isEmpty()) title = U ("Pista ") + juce::String (i + 1);
    return root.getChildFile (artist).getChildFile (album).getChildFile (juce::String (i + 1).paddedLeft ('0', 2) + " - " + title + extension (f));
}

int TrackResult::level() const
{
    if (! ok || read.damaged()) return 2;
    return ar.confidence > 0 ? 0 : 1;
}

juce::String TrackResult::verdict() const
{
    if (! ok) return U ("No se pudo guardar: ") + error;
    if (read.damaged()) return U ("CON FALLOS: ") + read.text() + U (". Limpia el CD y vuelve a ripear esta pista (o búscala en otra copia).");
    if (ar.confidence > 0)
        return U ("Perfecta: AccurateRip la confirma (") + juce::String (ar.confidence) + U (" personas la ripearon igual)")
               + (read.corrected() ? U (" · ") + read.text() + U (", corregidos") : juce::String());
    if (ar.inDatabase) return U ("Leída sin errores, pero no coincide con AccurateRip (") + read.text() + U ("): puede ser otra edición del disco o el desplazamiento del lector.");
    return U ("Leída sin errores (") + read.text() + U ("). Este disco no está en AccurateRip: no se puede confirmar al 100 %.");
}

std::vector<TrackResult> rip (const Toc& toc, const Album& album, const Options& o,
                              std::function<void (int, float, const juce::String&)> progress, std::function<bool()> cancelled)
{
    std::vector<TrackResult> out;
    const auto exe = cdparanoiaProgram();
    // base de AccurateRip (una sola descarga para todo el disco)
    std::vector<ArPressing> db;
    if (const auto f = juce::SystemStats::getEnvironmentVariable ("TORNADJ_ACCURATERIP_FILE", {}); f.isNotEmpty())
    {
        juce::MemoryBlock mb; juce::File (f).loadFileAsData (mb); db = parseAccurateRip (mb, toc.tracks());
    }
    else
    {
        const auto res = net::get (accurateRipUrl (toc), {}, 15);
        if (res.ok()) db = parseAccurateRip (res.body, toc.tracks());
    }
    std::vector<int> which = o.tracks;
    if (which.empty()) for (int i = 0; i < toc.tracks(); ++i) which.push_back (i);
    const auto tmpDir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tornadj-cd-" + juce::String (juce::Time::currentTimeMillis()));
    tmpDir.createDirectory();
    for (size_t k = 0; k < which.size(); ++k)
    {
        if (cancelled && cancelled()) break;
        const int i = which[k];
        TrackResult tr;
        tr.number = toc.first + i;
        tr.title = album.tracks[i].isNotEmpty() ? album.tracks[i] : U ("Pista ") + juce::String (tr.number);
        const auto wav = tmpDir.getChildFile ("pista" + juce::String (tr.number) + ".wav");
        auto report = [&] (float f) { if (progress) progress (i, ((float) k + juce::jlimit (0.0f, 1.0f, f)) / (float) which.size(), tr.title); };
        report (0.0f);
       #if JUCE_WINDOWS
        if (! exe.existsAsFile())
        {
            // Windows: lectura con el lector de JUCE (reintenta cada trozo y corrige el «jitter»; no es cdparanoia)
            int unreadable = 0; juce::String rerr;
            const bool readOk = wincd::readTrack (o.device, toc, i, o.driveOffset, wav, [&report] (float f) { report (f); }, cancelled, unreadable, rerr);
            tr.read.errors = unreadable;
            if (! readOk && rerr == "Cancelado") { wav.deleteFile(); break; }
            if (! readOk) { tr.error = rerr; tr.read.errors = juce::jmax (1, tr.read.errors); out.push_back (tr); continue; }
        }
        else
       #endif
        {
            juce::ChildProcess p;
            juce::StringArray args { exe.getFullPathName(), "-e" };
            if (o.device.isNotEmpty()) args.addArray ({ "-d", o.device });
            if (o.driveOffset != 0) args.addArray ({ "-O", juce::String (o.driveOffset) });
            args.addArray ({ "-w", juce::String (tr.number), wav.getFullPathName() });
            if (! exe.existsAsFile() || ! p.start (args, juce::ChildProcess::wantStdOut | juce::ChildProcess::wantStdErr))
            {
                tr.error = U ("no se pudo ejecutar cdparanoia");
                out.push_back (tr);
                break;
            }
            juce::String pending;
            char buf[4096];
            bool stopped = false;
            for (;;)
            {
                const int n = p.readProcessOutput (buf, sizeof (buf));
                if (n > 0)
                {
                    pending += juce::String::fromUTF8 (buf, n);
                    int nl;
                    while ((nl = pending.indexOfAnyOf ("\r\n")) >= 0)
                    {
                        parseProgressLine (pending.substring (0, nl), tr.read);
                        pending = pending.substring (nl + 1);
                    }
                    if (tr.read.lastPos >= 0 && toc.sectors (i) > 0)
                        report ((float) ((tr.read.lastPos / 1176.0 - toc.start[(size_t) i]) / toc.sectors (i)));
                }
                else if (! p.isRunning()) break;
                else juce::Thread::sleep (20);
                if (cancelled && cancelled()) { p.kill(); stopped = true; break; }
            }
            parseProgressLine (pending, tr.read);
            if (stopped) { wav.deleteFile(); break; }
            p.waitForProcessToFinish (5000);
        }
        if (! wav.existsAsFile() || wav.getSize() < 1000)
        {
            tr.error = U ("no se pudo leer la pista del CD");
            tr.read.errors = juce::jmax (1, tr.read.errors);
            out.push_back (tr);
            continue;
        }
        if (accurateRipCrcOfWav (wav, i + 1, toc.tracks(), tr.crc)) tr.ar = matchAccurateRip (db, i, tr.crc);
        // codificar y etiquetar
        auto dest = destinationFor (o.musicRoot, album, i, o.format);
        // si ya existe (otra pasada del mismo disco): una lectura limpia la sustituye; una con fallos queda al lado como «(2)»
        const auto finalDest = dest;
        if (dest.exists())
        {
            if (! tr.read.damaged()) dest = dest.getSiblingFile (dest.getFileNameWithoutExtension() + ".nueva" + dest.getFileExtension());
            else for (int n = 2; dest.exists(); ++n) dest = finalDest.getSiblingFile (finalDest.getFileNameWithoutExtension() + " (" + juce::String (n) + ")" + finalDest.getFileExtension());
        }
        dest.getParentDirectory().createDirectory();
        const auto artist = album.trackArtists[i].isNotEmpty() ? album.trackArtists[i] : album.artist;
        juce::StringArray enc { ffmpeg::tool ("ffmpeg").getFullPathName(), "-nostdin", "-v", "error", "-y", "-i", wav.getFullPathName() };
        auto meta = [&enc] (const char* k, const juce::String& v) { if (v.isNotEmpty()) enc.addArray ({ "-metadata", juce::String (k) + "=" + v }); };
        meta ("title", tr.title); meta ("artist", artist); meta ("album_artist", album.artist); meta ("album", album.title);
        meta ("date", album.year); meta ("track", juce::String (tr.number) + "/" + juce::String (toc.tracks()));
        meta ("publisher", album.label);
        meta ("comment", U ("Ripeado con TornaDJ · ") + (tr.ar.confidence > 0 ? U ("AccurateRip: confirmada (") + juce::String (tr.ar.confidence) + ")" : tr.read.text()));
        if (album.releaseId.isNotEmpty()) meta ("MUSICBRAINZ_ALBUMID", album.releaseId);
        if (o.format == Format::Mp3) enc.addArray ({ "-c:a", "libmp3lame", "-b:a", juce::String (o.mp3Kbps) + "k", "-id3v2_version", "3" });
        else if (o.format == Format::Ogg) enc.addArray ({ "-c:a", "libvorbis", "-q:a", "6" });
        else enc.addArray ({ "-c:a", "flac", "-compression_level", "5" });
        enc.add (dest.getFullPathName());
        juce::ChildProcess e;
        if (e.start (enc, juce::ChildProcess::wantStdErr))
        {
            const auto err = e.readAllProcessOutput();
            e.waitForProcessToFinish (600000);
            tr.ok = dest.existsAsFile() && dest.getSize() > 0;
            if (! tr.ok) tr.error = U ("FFmpeg no pudo convertirla: ") + err.trim().getLastCharacters (160);
        }
        else tr.error = U ("falta FFmpeg");
        if (tr.ok && dest.getFileNameWithoutExtension().endsWith (".nueva"))
        {
            if (dest.moveFileTo (finalDest)) dest = finalDest;
        }
        tr.file = dest;
        wav.deleteFile();
        out.push_back (tr);
        report (1.0f);
    }
    tmpDir.deleteRecursively();
    return out;
}

juce::String report (const Toc& toc, const Album& album, const std::vector<TrackResult>& res, bool arAvailable)
{
    juce::String s;
    s << U ("Informe del CD — TornaDJ ") << juce::Time::getCurrentTime().formatted ("%d/%m/%Y %H:%M") << "\n\n";
    s << U ("Disco: ") << album.artist << U (" — ") << album.title << (album.year.isNotEmpty() ? " (" + album.year + ")" : juce::String()) << "\n";
    s << U ("Pistas: ") << toc.tracks() << U (" · duración ") << (int) (toc.leadout / 75 / 60) << ":" << juce::String ((toc.leadout / 75) % 60).paddedLeft ('0', 2) << "\n";
    s << U ("MusicBrainz: ") << musicBrainzId (toc) << (album.releaseId.isNotEmpty() ? U (" (edición ") + album.releaseId + ")" : U (" (no identificado)")) << "\n";
    s << U ("AccurateRip: ") << (arAvailable ? U ("el disco está en la base") : U ("el disco no está en la base (o no se pudo consultar)")) << "\n\n";
    int perfect = 0, clean = 0, bad = 0;
    for (const auto& r : res)
    {
        const int l = r.level();
        (l == 0 ? perfect : l == 1 ? clean : bad)++;
        s << juce::String (r.number).paddedLeft ('0', 2) << ". " << r.title << "\n    " << (l == 0 ? "[OK] " : l == 1 ? "[--] " : "[!!] ") << r.verdict() << "\n";
        s << "    CRC v1 " << hex8 (r.crc.v1) << " · v2 " << hex8 (r.crc.v2) << (r.file != juce::File() ? "\n    " + r.file.getFullPathName() : juce::String()) << "\n";
    }
    s << "\n" << U ("Resumen: ") << perfect << U (" perfectas · ") << clean << U (" sin errores pero sin confirmar · ") << bad << U (" con fallos") << "\n";
    if (bad > 0) s << U ("Las pistas con fallos tienen trozos que el lector no pudo leer: limpia el disco (del centro hacia fuera, con un paño suave) y vuelve a ripearlas.\n");
    if (arAvailable && perfect == 0 && clean > 0)
        s << U ("Ninguna pista coincide con AccurateRip aunque el disco está en la base: lo más probable es que el desplazamiento del lector no sea el correcto "
                "(Ajustes del ripeo). Búscalo para tu modelo en accuraterip.com/driveoffsets.htm.\n");
    return s;
}
} // namespace torna::cdrip
