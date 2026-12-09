// TornaDJ — identificar canciones (MusicBrainz y AcoustID)
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Identify.h"
#include "engine/Platform.h"
#include "Http.h"

namespace torna::identify
{
namespace
{
juce::String U (const char* s) { return juce::String::fromUTF8 (s); }
juce::String luceneQuote (const juce::String& s) { return "\"" + s.removeCharacters ("\"\\").trim() + "\""; }

juce::String artistCredit (const juce::var& credits)
{
    juce::String a;
    if (auto* arr = credits.getArray())
        for (auto& c : *arr) a << c["name"].toString() << c["joinphrase"].toString();
    return a.trim();
}

/** Puntuación por duración: 1 si coincide, baja con la diferencia. */
double durationMatch (double a, double b)
{
    if (a <= 0 || b <= 0) return 0.8;
    const double d = std::abs (a - b);
    return d < 3 ? 1.0 : (d < 10 ? 0.85 : (d < 30 ? 0.5 : 0.2));
}

void dedupe (std::vector<Candidate>& v)
{
    std::sort (v.begin(), v.end(), [] (const Candidate& a, const Candidate& b) { return a.score > b.score; });
    std::vector<Candidate> out;
    for (auto& c : v)
        if (std::none_of (out.begin(), out.end(), [&] (const Candidate& o)
            { return o.title.equalsIgnoreCase (c.title) && o.artist.equalsIgnoreCase (c.artist) && o.album.equalsIgnoreCase (c.album); }))
            out.push_back (c);
    if (out.size() > 12) out.resize (12);
    v = out;
}
} // namespace

void guessFromFileName (const juce::String& fileName, juce::String& artist, juce::String& title)
{
    // nombre sin carpeta ni extensión, igual en Linux y en Windows (antes se usaba juce::File con «/»,
    // que en Windows no es separador y dejaba el nombre entero con la barra delante)
    auto n = fileName.fromLastOccurrenceOf ("/", false, false).fromLastOccurrenceOf ("\\", false, false);
    if (n.lastIndexOfChar ('.') > 0) n = n.upToLastOccurrenceOf (".", false, false);
    n = n.replaceCharacter ('_', ' ').trim();
    // quita números de pista al principio («01 - », «01. »)
    while (n.isNotEmpty() && juce::CharacterFunctions::isDigit (n[0])) n = n.substring (1);
    n = n.trimCharactersAtStart (" .-)").trim();
    for (auto sep : { juce::String (" - "), U (" – "), juce::String (" -"), juce::String ("- ") })
        if (n.contains (sep))
        {
            artist = n.upToFirstOccurrenceOf (sep, false, false).trim();
            title = n.fromFirstOccurrenceOf (sep, false, false).trim();
            return;
        }
    title = n;
}

// ------------------------------------------------------------------------------------------------
std::vector<Candidate> parseMusicBrainz (const juce::var& json, double duration)
{
    std::vector<Candidate> out;
    if (auto* recs = json["recordings"].getArray())
        for (auto& r : *recs)
        {
            Candidate base;
            base.source = "MusicBrainz";
            base.recordingId = r["id"].toString();
            base.title = r["title"].toString();
            base.artist = artistCredit (r["artist-credit"]);
            base.artistId = r["artist-credit"][0]["artist"]["id"].toString();
            base.genre = bestGenre (r);
            base.duration = (double) r["length"] / 1000.0;
            const double s = juce::jlimit (0.0, 1.0, (double) r["score"] / 100.0) * durationMatch (base.duration, duration);
            // el mejor disco: oficial, álbum antes que recopilatorio, el más antiguo
            const juce::var* best = nullptr; int bestRank = 1 << 30;
            if (auto* rels = r["releases"].getArray())
                for (auto& rel : *rels)
                {
                    const auto type = rel["release-group"]["primary-type"].toString();
                    const auto secondary = rel["release-group"]["secondary-types"];
                    const bool compilation = secondary.getArray() != nullptr && secondary.getArray()->contains ("Compilation");
                    const auto date = rel["date"].toString();
                    int rank = (rel["status"].toString() == "Official" ? 0 : 4) + (type == "Album" ? 0 : (type == "Single" ? 1 : 2)) + (compilation ? 3 : 0);
                    rank = rank * 10000 + (date.isNotEmpty() ? date.substring (0, 4).getIntValue() % 10000 : 9999);
                    if (rank < bestRank) { bestRank = rank; best = &rel; }
                }
            Candidate c = base;
            c.score = s;
            if (best != nullptr)
            {
                c.album = (*best)["title"].toString();
                c.year = (*best)["date"].toString().substring (0, 4);
                c.releaseId = (*best)["id"].toString();
            }
            out.push_back (c);
        }
    dedupe (out);
    return out;
}

// MusicBrainz admite una petición por segundo por equipo y contesta «503» cuando está ocupado o se le pide
// muy seguido. Se respeta el ritmo y se reintenta con espera creciente (2, 4 y 8 s) antes de rendirse.
net::Response mbGet (const juce::String& url, int timeoutSec)
{
    static juce::CriticalSection rate;
    static double lastCall = 0;
    net::Response res;
    for (int attempt = 0; attempt < 4; ++attempt)
    {
        {
            const juce::ScopedLock sl (rate);
            const double wait = lastCall + 1100.0 - juce::Time::getMillisecondCounterHiRes();
            if (wait > 0) juce::Thread::sleep ((int) wait);
            lastCall = juce::Time::getMillisecondCounterHiRes();
        }
        res = net::get (url, { "Accept: application/json" }, timeoutSec);
        if (res.ok() || (res.status != 503 && res.status != 429 && res.status != 0)) break;
        if (attempt < 3) juce::Thread::sleep (2000 << attempt);
    }
    if (! res.ok() && (res.status == 503 || res.status == 429))
        res.error = U ("MusicBrainz está ocupado ahora mismo (error ") + juce::String (res.status)
                    + U ("). Se reintentó 4 veces; prueba en unos minutos o usa «identificar por el sonido».");
    return res;
}

juce::String bestGenre (const juce::var& e)
{
    for (auto key : { "genres", "tags" })
        if (auto* arr = e[key].getArray())
        {
            juce::String best; int bestCount = 0;
            for (auto& g : *arr)
            {
                const int n = (int) g["count"];
                const auto name = g["name"].toString().trim();
                if (name.isNotEmpty() && (best.isEmpty() || n > bestCount)) { best = name; bestCount = n; }
            }
            if (best.isNotEmpty())
            {
                // «hip hop» → «Hip Hop»
                juce::StringArray w; w.addTokens (best, " ", {});
                for (auto& x : w) x = x.substring (0, 1).toUpperCase() + x.substring (1);
                return w.joinIntoString (" ");
            }
        }
    return {};
}

bool fetchGenre (Candidate& c, juce::String& error)
{
    if (c.genre.isNotEmpty()) return true;
    if (c.recordingId.isNotEmpty())
    {
        const auto res = mbGet ("https://musicbrainz.org/ws/2/recording/" + c.recordingId + "?fmt=json&inc=genres+tags+artists", 15);
        if (res.ok())
        {
            const auto v = res.json();
            c.genre = bestGenre (v);
            if (c.artistId.isEmpty()) c.artistId = v["artist-credit"][0]["artist"]["id"].toString();
        }
        else error = res.error;
    }
    if (c.genre.isEmpty() && c.artistId.isNotEmpty())
    {
        const auto res = mbGet ("https://musicbrainz.org/ws/2/artist/" + c.artistId + "?fmt=json&inc=genres+tags", 15);
        if (res.ok()) c.genre = bestGenre (res.json());
        else if (error.isEmpty()) error = res.error;
    }
    return c.genre.isNotEmpty();
}

std::vector<Candidate> byName (const juce::String& artist, const juce::String& title, double duration, juce::String& error)
{
    if (title.trim().isEmpty()) { error = U ("falta el título (escríbelo o usa «identificar por el sonido»)"); return {}; }
    auto q = "recording:" + luceneQuote (title);
    if (artist.trim().isNotEmpty()) q << " AND artist:" << luceneQuote (artist);
    const auto res = mbGet ("https://musicbrainz.org/ws/2/recording?fmt=json&limit=15&query=" + net::encode (q), 20);
    if (! res.ok()) { error = res.error.isNotEmpty() ? res.error : U ("MusicBrainz no respondió"); return {}; }
    auto v = parseMusicBrainz (res.json(), duration);
    if (v.empty()) error = U ("MusicBrainz no conoce esa canción con ese nombre");
    return v;
}

// ------------------------------------------------------------------------------------------------
juce::File fpcalcProgram()
{
    return platform::findProgram ("fpcalc", { "Chromaprint" });
}

bool fingerprint (const juce::File& audio, juce::String& fp, double& duration, juce::String& error)
{
    const auto exe = fpcalcProgram();
    if (! exe.existsAsFile()) { error = U ("falta fpcalc (Chromaprint): instálalo con el botón de esta ventana"); return false; }
    juce::ChildProcess p;
    if (! p.start ({ exe.getFullPathName(), "-json", "-length", "120", audio.getFullPathName() }, juce::ChildProcess::wantStdOut))
    { error = U ("no se pudo ejecutar fpcalc"); return false; }
    const auto out = p.readAllProcessOutput();
    p.waitForProcessToFinish (60000);
    const auto v = juce::JSON::parse (out);
    fp = v["fingerprint"].toString();
    duration = (double) v["duration"];
    if (fp.isEmpty()) { error = U ("no se pudo calcular la huella del sonido de este archivo"); return false; }
    return true;
}

std::vector<Candidate> parseAcoustId (const juce::var& json, double duration)
{
    std::vector<Candidate> out;
    if (auto* results = json["results"].getArray())
        for (auto& r : *results)
        {
            const double score = (double) r["score"];
            if (auto* recs = r["recordings"].getArray())
                for (auto& rec : *recs)
                {
                    Candidate c;
                    c.source = "AcoustID";
                    c.recordingId = rec["id"].toString();
                    c.title = rec["title"].toString();
                    c.artist = artistCredit (rec["artists"]);
                    c.artistId = rec["artists"][0]["id"].toString();
                    c.duration = (double) rec["duration"];
                    c.score = score * durationMatch (c.duration, duration);
                    if (c.title.isEmpty()) continue;
                    int bestYear = 99999;
                    if (auto* rels = rec["releases"].getArray())
                        for (auto& rel : *rels)
                        {
                            const int y = (int) rel["date"]["year"];
                            if (c.releaseId.isEmpty() || (y > 0 && y < bestYear))
                            {
                                if (y > 0) bestYear = y;
                                c.releaseId = rel["id"].toString();
                                c.album = rel["title"].toString();
                                c.year = y > 0 ? juce::String (y) : juce::String();
                            }
                        }
                    out.push_back (c);
                }
        }
    dedupe (out);
    return out;
}

std::vector<Candidate> bySound (const juce::File& audio, const juce::String& apiKey, juce::String& error)
{
    if (apiKey.trim().isEmpty()) { error = U ("falta la clave de AcoustID (Ajustes → Internet)"); return {}; }
    juce::String fp; double dur = 0;
    if (! fingerprint (audio, fp, dur, error)) return {};
    juce::StringPairArray f;
    f.set ("client", apiKey.trim()); f.set ("format", "json"); f.set ("duration", juce::String ((int) std::lround (dur)));
    f.set ("fingerprint", fp); f.set ("meta", "recordings releases");
    const auto res = net::postForm ("https://api.acoustid.org/v2/lookup", f, 25);
    const auto v = res.json();
    if (v["status"].toString() == "error")
    {
        const auto msg = v["error"]["message"].toString();
        error = msg.containsIgnoreCase ("invalid API key") || msg.containsIgnoreCase ("client") ? U ("la clave de AcoustID no es válida") : U ("AcoustID: ") + msg;
        return {};
    }
    if (! res.ok()) { error = res.error.isNotEmpty() ? res.error : U ("AcoustID no respondió"); return {}; }
    auto c = parseAcoustId (v, dur);
    if (c.empty()) error = U ("AcoustID no reconoce esta grabación");
    return c;
}

bool downloadCover (const juce::String& releaseId, const juce::File& dest, juce::String& error)
{
    if (releaseId.isEmpty()) { error = U ("este resultado no tiene disco asociado"); return false; }
    const auto r = net::download ("https://coverartarchive.org/release/" + releaseId + "/front-500", dest, 30);
    if (! r.ok() || dest.getSize() < 100) { error = r.status == 404 ? U ("ese disco no tiene portada en Cover Art Archive") : r.error; dest.deleteFile(); return false; }
    return true;
}
} // namespace torna::identify
