// TornaDJ — importar bibliotecas de Rekordbox, VirtualDJ y Mixxx
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Import.h"
#include <sqlite3.h>
#include <map>

namespace torna::importer
{
namespace
{
juce::String U (const char* s) { return juce::String::fromUTF8 (s); }

/** «file://localhost/C:/Music/a%20b.mp3» → «C:/Music/a b.mp3»; «file:///home/x.mp3» → «/home/x.mp3». */
juce::String fromFileUrl (juce::String loc)
{
    if (loc.startsWithIgnoreCase ("file://localhost")) loc = loc.substring (16);
    else if (loc.startsWithIgnoreCase ("file://")) loc = loc.substring (7);
    loc = juce::URL::removeEscapeChars (loc);
    if (loc.length() > 3 && loc[0] == '/' && juce::CharacterFunctions::isLetter (loc[1]) && loc[2] == ':') loc = loc.substring (1);
    return loc;
}

int ratingFrom255 (int r) { return juce::jlimit (0, 5, (int) std::lround (r / 51.0)); }

double parseDouble (const juce::String& s) { return s.trim().replaceCharacter (',', '.').getDoubleValue(); }
} // namespace

juce::String sourceName (Source s)
{
    switch (s) { case Source::Rekordbox: return "Rekordbox"; case Source::VirtualDJ: return "VirtualDJ"; default: return "Mixxx"; }
}

int parseKey (const juce::String& raw)
{
    auto t = raw.trim().replace (U ("♯"), "#").replace (U ("♭"), "b");
    if (t.isEmpty()) return -1;
    // Camelot (8A, 10B) y Open Key (1m, 1d)
    if (juce::CharacterFunctions::isDigit (t[0]))
    {
        const int n = t.getIntValue();
        const auto suffix = t.trimCharactersAtStart ("0123456789").toLowerCase();
        if (n < 1 || n > 12 || suffix.isEmpty()) return -1;
        int camelot = n; bool minor = false;
        if (suffix == "a" || suffix == "b") minor = suffix == "a";
        else if (suffix == "m" || suffix == "d") { minor = suffix == "m"; camelot = ((n - 1 + 7) % 12) + 1; }
        else return -1;
        const int major = ((camelot - 8) * 7 % 12 + 12) % 12;        // 8B = Do mayor
        return minor ? 12 + (major + 9) % 12 : major;                // nA = relativa menor de nB
    }
    static const int base[] = { 9, 11, 0, 2, 4, 5, 7 };   // A B C D E F G
    const auto c = juce::CharacterFunctions::toUpperCase (t[0]);
    if (c < 'A' || c > 'G') return -1;
    int pc = base[c - 'A'];
    auto rest = t.substring (1);
    if (rest.startsWith ("#")) { pc += 1; rest = rest.substring (1); }
    else if (rest.startsWith ("b")) { pc += 11; rest = rest.substring (1); }
    rest = rest.trim().toLowerCase();
    const bool minor = rest.startsWith ("m") && ! rest.startsWith ("maj");
    pc %= 12;
    return minor ? 12 + pc : pc;
}

// ------------------------------------------------------------------------------------------------
Result readRekordbox (const juce::File& file)
{
    Result r; r.sourceName = "Rekordbox";
    auto xml = juce::XmlDocument::parse (file);
    if (xml == nullptr || ! xml->hasTagName ("DJ_PLAYLISTS")) { r.error = U ("no es una exportación XML de Rekordbox (Archivo → Exportar colección en formato xml)"); return r; }
    std::map<juce::String, juce::String> byId;
    if (auto* col = xml->getChildByName ("COLLECTION"))
        for (auto* t : col->getChildWithTagNameIterator ("TRACK"))
        {
            Track tr;
            tr.id = t->getStringAttribute ("TrackID");
            tr.path = fromFileUrl (t->getStringAttribute ("Location"));
            tr.title = t->getStringAttribute ("Name"); tr.artist = t->getStringAttribute ("Artist");
            tr.album = t->getStringAttribute ("Album"); tr.genre = t->getStringAttribute ("Genre");
            tr.year = t->getStringAttribute ("Year"); tr.comment = t->getStringAttribute ("Comments");
            tr.duration = parseDouble (t->getStringAttribute ("TotalTime"));
            tr.bpm = parseDouble (t->getStringAttribute ("AverageBpm"));
            tr.key = parseKey (t->getStringAttribute ("Tonality"));
            tr.rating = ratingFrom255 (t->getIntAttribute ("Rating"));
            tr.playCount = t->getIntAttribute ("PlayCount");
            if (auto* tempo = t->getChildByName ("TEMPO"))
            {
                tr.firstBeat = parseDouble (tempo->getStringAttribute ("Inizio"));
                const double b = parseDouble (tempo->getStringAttribute ("Bpm"));
                if (b > 0) tr.bpm = b;
                tr.beatsBar = (tempo->getIntAttribute ("Battito", 1) - 1 + 4) % 4;
            }
            {
                // varios <TEMPO>: rejilla variable (cada tramo con su tempo hasta el siguiente)
                std::vector<std::pair<double, double>> marks;
                for (auto* tm : t->getChildWithTagNameIterator ("TEMPO"))
                {
                    const double at = parseDouble (tm->getStringAttribute ("Inizio")), b = parseDouble (tm->getStringAttribute ("Bpm"));
                    if (b > 20 && b < 300 && at >= 0) marks.push_back ({ at, b });
                }
                bool varies = false;
                for (size_t i = 1; i < marks.size(); ++i) varies = varies || std::abs (marks[i].second - marks[0].second) > 0.05;
                if (varies)
                {
                    const double end = tr.duration > 0 ? tr.duration : marks.back().first + 600.0;
                    for (size_t i = 0; i < marks.size(); ++i)
                    {
                        const double stop = i + 1 < marks.size() ? marks[i + 1].first : end;
                        for (double x = marks[i].first; x < stop - 1.0e-4; x += 60.0 / marks[i].second) tr.beats.push_back (x);
                    }
                    if (tr.beats.size() < 2) tr.beats.clear();
                }
            }
            for (auto* pm : t->getChildWithTagNameIterator ("POSITION_MARK"))
            {
                const int num = pm->getIntAttribute ("Num", -1);
                const double start = parseDouble (pm->getStringAttribute ("Start"));
                if (pm->getIntAttribute ("Type") == 4) continue;           // loops guardados: no se usan como cue
                if (num < 0) { if (tr.cue < 0) tr.cue = start; }
                else if (num < kNumHotcues) tr.hot[(size_t) num] = start;
            }
            byId[tr.id] = tr.path;
            r.tracks.push_back (tr);
        }
    // listas (carpetas anidadas → «Carpeta / Lista»)
    std::function<void (const juce::XmlElement&, const juce::String&)> walk = [&] (const juce::XmlElement& node, const juce::String& prefix)
    {
        for (auto* n : node.getChildWithTagNameIterator ("NODE"))
        {
            const auto name = n->getStringAttribute ("Name");
            if (n->getIntAttribute ("Type") == 0) { walk (*n, (prefix.isEmpty() || prefix == "ROOT") ? (name == "ROOT" ? juce::String() : name) : prefix + " / " + name); continue; }
            List l; l.name = prefix.isEmpty() ? name : prefix + " / " + name;
            const bool byLocation = n->getIntAttribute ("KeyType") == 1;
            for (auto* t : n->getChildWithTagNameIterator ("TRACK"))
            {
                const auto k = t->getStringAttribute ("Key");
                const auto p = byLocation ? fromFileUrl (k) : (byId.count (k) ? byId[k] : juce::String());
                if (p.isNotEmpty()) l.paths.add (p);
            }
            r.lists.push_back (l);
        }
    };
    if (auto* pl = xml->getChildByName ("PLAYLISTS")) walk (*pl, {});
    return r;
}

// ------------------------------------------------------------------------------------------------
Result readVirtualDJ (const juce::File& file)
{
    Result r; r.sourceName = "VirtualDJ";
    auto xml = juce::XmlDocument::parse (file);
    if (xml == nullptr || ! xml->hasTagName ("VirtualDJ_Database")) { r.error = U ("no es una base de datos de VirtualDJ (database.xml)"); return r; }
    auto bpmOf = [] (const juce::String& s) { const double v = parseDouble (s); return v <= 0 ? 0.0 : (v < 10.0 ? 60.0 / v : v); };
    for (auto* s : xml->getChildWithTagNameIterator ("Song"))
    {
        Track tr;
        tr.path = s->getStringAttribute ("FilePath");
        if (auto* tags = s->getChildByName ("Tags"))
        {
            tr.title = tags->getStringAttribute ("Title"); tr.artist = tags->getStringAttribute ("Author");
            tr.album = tags->getStringAttribute ("Album"); tr.genre = tags->getStringAttribute ("Genre");
            tr.year = tags->getStringAttribute ("Year");
            tr.bpm = bpmOf (tags->getStringAttribute ("Bpm"));
            tr.key = parseKey (tags->getStringAttribute ("Key"));
            tr.rating = juce::jlimit (0, 5, tags->getIntAttribute ("Stars"));
        }
        if (auto* infos = s->getChildByName ("Infos"))
        {
            tr.duration = parseDouble (infos->getStringAttribute ("SongLength"));
            tr.playCount = infos->getIntAttribute ("PlayCount");
        }
        if (auto* c = s->getChildByName ("Comment")) tr.comment = c->getAllSubText().trim();
        if (auto* scan = s->getChildByName ("Scan"))
        {
            if (tr.bpm <= 0) tr.bpm = bpmOf (scan->getStringAttribute ("Bpm"));
            if (tr.key < 0) tr.key = parseKey (scan->getStringAttribute ("Key"));
        }
        for (auto* poi : s->getChildWithTagNameIterator ("Poi"))
        {
            const auto type = poi->getStringAttribute ("Type");
            const double pos = parseDouble (poi->getStringAttribute ("Pos"));
            if (type == "beatgrid") { if (tr.firstBeat < 0) tr.firstBeat = pos; const double b = bpmOf (poi->getStringAttribute ("Bpm")); if (b > 0) tr.bpm = b; }
            else if (type == "cue" || type.isEmpty())
            {
                const int num = poi->getIntAttribute ("Num", 0);
                if (num >= 1 && num <= kNumHotcues) tr.hot[(size_t) (num - 1)] = pos;
                else if (tr.cue < 0) tr.cue = pos;
            }
            else if (type == "automix")
            {
                const auto pt = poi->getStringAttribute ("Point");
                if (pt == "realStart" || (pt == "cutStart" && tr.mixIn < 0)) tr.mixIn = pos;
                if (pt == "fadeStart" || (pt == "realEnd" && tr.mixOut < 0)) tr.mixOut = pos;
            }
        }
        if (tr.firstBeat < 0 && tr.bpm > 0) tr.firstBeat = 0;
        r.tracks.push_back (tr);
    }
    // listas de VirtualDJ: .vdjfolder y .m3u en Playlists / MyLists junto a la base de datos
    for (auto sub : { "Playlists", "MyLists", "Favorites" })
    {
        const auto dir = file.getParentDirectory().getChildFile (sub);
        if (! dir.isDirectory()) continue;
        for (const auto& it : juce::RangedDirectoryIterator (dir, true, "*.vdjfolder;*.m3u;*.m3u8", juce::File::findFiles))
        {
            List l; l.name = it.getFile().getFileNameWithoutExtension();
            if (it.getFile().hasFileExtension ("vdjfolder"))
            {
                if (auto vf = juce::XmlDocument::parse (it.getFile()))
                    for (auto* song : vf->getChildWithTagNameIterator ("song"))
                        l.paths.add (song->getStringAttribute ("path"));
            }
            else
                for (auto line : juce::StringArray::fromLines (it.getFile().loadFileAsString()))
                    if (line.trim().isNotEmpty() && ! line.startsWith ("#")) l.paths.add (line.trim());
            if (! l.paths.isEmpty()) r.lists.push_back (l);
        }
    }
    return r;
}

// ------------------------------------------------------------------------------------------------
namespace
{
/** Primer tiempo de una rejilla «BeatGrid» de Mixxx (protobuf: bpm = 1 { bpm = 1 double }, first_beat = 2 { frame = 1 }). */
bool mixxxBeatGrid (const void* data, int size, double& bpm, double& firstFrame)
{
    auto* p = static_cast<const uint8_t*> (data); const uint8_t* end = p + size;
    auto varint = [&] (const uint8_t*& q, const uint8_t* e, uint64_t& v) { v = 0; int sh = 0; while (q < e) { const uint8_t b = *q++; v |= (uint64_t) (b & 0x7f) << sh; if (! (b & 0x80)) return true; sh += 7; if (sh > 63) return false; } return false; };
    bool got = false;
    while (p < end)
    {
        uint64_t tag; if (! varint (p, end, tag)) break;
        const int field = (int) (tag >> 3), wire = (int) (tag & 7);
        if (wire != 2) break;
        uint64_t len; if (! varint (p, end, len) || p + len > end) break;
        const uint8_t* q = p; const uint8_t* qe = p + len;
        while (q < qe)
        {
            uint64_t t2; if (! varint (q, qe, t2)) break;
            const int f2 = (int) (t2 >> 3), w2 = (int) (t2 & 7);
            if (w2 == 1 && q + 8 <= qe) { double d; std::memcpy (&d, q, 8); q += 8; if (field == 1 && f2 == 1) { bpm = d; got = true; } }
            else if (w2 == 0) { uint64_t v; if (! varint (q, qe, v)) break; if (field == 2 && f2 == 1) firstFrame = (double) (int64_t) v; }
            else break;
        }
        p += len;
    }
    return got;
}
} // namespace

Result readMixxx (const juce::File& file)
{
    Result r; r.sourceName = "Mixxx";
    // se trabaja sobre una copia: Mixxx puede estar abierto y tener la base de datos bloqueada
    juce::TemporaryFile copy (".sqlite");
    if (! file.existsAsFile() || ! file.copyFileTo (copy.getFile())) { r.error = U ("no se encuentra la base de datos de Mixxx (mixxxdb.sqlite)"); return r; }
    sqlite3* db = nullptr;
    if (sqlite3_open_v2 (copy.getFile().getFullPathName().toRawUTF8(), &db, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK)
    {
        r.error = U ("no se pudo abrir la base de datos de Mixxx");
        if (db != nullptr) sqlite3_close (db);
        return r;
    }
    auto text = [] (sqlite3_stmt* s, int c) { auto* t = (const char*) sqlite3_column_text (s, c); return t != nullptr ? juce::String::fromUTF8 (t) : juce::String(); };
    auto query = [&] (const char* sql, std::function<void (sqlite3_stmt*)> row)
    {
        sqlite3_stmt* st = nullptr;
        if (sqlite3_prepare_v2 (db, sql, -1, &st, nullptr) != SQLITE_OK) return false;
        while (sqlite3_step (st) == SQLITE_ROW) row (st);
        sqlite3_finalize (st);
        return true;
    };
    std::map<int, size_t> index;   // id de Mixxx → posición en tracks
    std::map<int, double> rates;
    const bool ok = query ("SELECT l.id, tl.location, l.title, l.artist, l.album, l.genre, l.year, l.comment, l.duration, l.bpm, "
                           "l.key, l.key_id, l.rating, l.timesplayed, l.samplerate, l.beats, l.beats_version "
                           "FROM library l JOIN track_locations tl ON tl.id = l.location WHERE l.mixxx_deleted = 0",
        [&] (sqlite3_stmt* s)
        {
            Track tr;
            const int id = sqlite3_column_int (s, 0);
            tr.id = juce::String (id);
            tr.path = text (s, 1); tr.title = text (s, 2); tr.artist = text (s, 3); tr.album = text (s, 4);
            tr.genre = text (s, 5); tr.year = text (s, 6); tr.comment = text (s, 7);
            tr.duration = sqlite3_column_double (s, 8);
            tr.bpm = sqlite3_column_double (s, 9);
            const int keyId = sqlite3_column_int (s, 11);
            tr.key = keyId >= 1 && keyId <= 24 ? keyId - 1 : parseKey (text (s, 10));
            tr.rating = juce::jlimit (0, 5, sqlite3_column_int (s, 12));
            tr.playCount = sqlite3_column_int (s, 13);
            const double sr = juce::jmax (1, sqlite3_column_int (s, 14));
            rates[id] = sr;
            if (text (s, 16).startsWith ("BeatGrid") && sqlite3_column_bytes (s, 15) > 0)
            {
                double b = 0, frame = 0;
                if (mixxxBeatGrid (sqlite3_column_blob (s, 15), sqlite3_column_bytes (s, 15), b, frame)) { if (b > 0) tr.bpm = b; tr.firstBeat = frame / sr; }
            }
            if (tr.firstBeat < 0 && tr.bpm > 0) tr.firstBeat = 0;
            index[id] = r.tracks.size();
            r.tracks.push_back (tr);
        });
    if (! ok) { r.error = U ("la base de datos de Mixxx tiene un formato que no se reconoce: ") + U (sqlite3_errmsg (db)); sqlite3_close (db); return r; }

    // cues: posición en muestras intercaladas (estéreo) → segundos
    query ("SELECT track_id, type, position, length, hotcue FROM cues", [&] (sqlite3_stmt* s)
    {
        const int id = sqlite3_column_int (s, 0);
        auto it = index.find (id); if (it == index.end()) return;
        auto& tr = r.tracks[it->second];
        const double sec = sqlite3_column_double (s, 2) / (2.0 * rates[id]);
        const int type = sqlite3_column_int (s, 1), hot = sqlite3_column_int (s, 4);
        if (sec < 0) return;
        if (type == 1 && hot >= 0 && hot < kNumHotcues) tr.hot[(size_t) hot] = sec;
        else if (type == 2) tr.cue = sec;
        else if (type == 6) tr.mixIn = sec;          // intro: el automix entra aquí
        else if (type == 7) tr.mixOut = sec;         // outro: el automix empieza a salir aquí
    });
    auto addLists = [&] (const char* sql, const juce::String& prefix)
    {
        std::map<juce::String, List> lists;
        std::vector<juce::String> order;
        query (sql, [&] (sqlite3_stmt* s)
        {
            const auto name = prefix + text (s, 0);
            auto it = index.find (sqlite3_column_int (s, 1));
            if (! lists.count (name)) { order.push_back (name); lists[name].name = name; }
            if (it != index.end()) lists[name].paths.add (r.tracks[it->second].path);
        });
        for (auto& n : order) r.lists.push_back (lists[n]);
    };
    addLists ("SELECT p.name, pt.track_id FROM Playlists p JOIN PlaylistTracks pt ON pt.playlist_id = p.id WHERE p.hidden = 0 ORDER BY p.id, pt.position", {});
    addLists ("SELECT 'Auto DJ', pt.track_id FROM Playlists p JOIN PlaylistTracks pt ON pt.playlist_id = p.id WHERE p.hidden = 1 ORDER BY pt.position", {});
    addLists ("SELECT c.name, ct.track_id FROM crates c JOIN crate_tracks ct ON ct.crate_id = c.id ORDER BY c.id", U ("Caja: "));
    sqlite3_close (db);
    return r;
}

Result read (Source s, const juce::File& f)
{
    switch (s) { case Source::Rekordbox: return readRekordbox (f); case Source::VirtualDJ: return readVirtualDJ (f); default: return readMixxx (f); }
}

juce::File findDefault (Source s)
{
    const auto home = juce::File::getSpecialLocation (juce::File::userHomeDirectory);
    juce::Array<juce::File> c;
    if (s == Source::Mixxx)
        c = { home.getChildFile (".mixxx/mixxxdb.sqlite"), home.getChildFile (".var/app/org.mixxx.Mixxx/.mixxx/mixxxdb.sqlite"),
              home.getChildFile (".local/share/mixxx/mixxxdb.sqlite") };
    else if (s == Source::VirtualDJ)
        c = { home.getChildFile ("Documents/VirtualDJ/database.xml"), home.getChildFile ("Documentos/VirtualDJ/database.xml"),
              home.getChildFile ("VirtualDJ/database.xml") };
    else
        c = { home.getChildFile ("rekordbox.xml"), home.getChildFile ("Documents/rekordbox.xml"), home.getChildFile ("Documentos/rekordbox.xml"),
              home.getChildFile ("Descargas/rekordbox.xml"), home.getChildFile ("Downloads/rekordbox.xml") };
    for (auto& f : c) if (f.existsAsFile()) return f;
    return {};
}

// ------------------------------------------------------------------------------------------------
Report apply (Library& lib, const Result& res, const Options& o, std::function<void (float)> progress, const std::atomic<bool>* cancel)
{
    Report rep;
    // rutas que no existen aquí (Windows, otro disco): se buscan por nombre de archivo en la biblioteca
    std::multimap<juce::String, juce::String> byName;
    for (const auto& e : lib.allEntries()) byName.insert ({ juce::File (e.path).getFileName().toLowerCase(), e.path });
    auto resolve = [&] (const juce::String& raw, bool& relinked) -> juce::String
    {
        relinked = false;
        const auto norm = raw.replaceCharacter ('\\', '/');
        if (juce::File::isAbsolutePath (norm) && juce::File (norm).existsAsFile()) return juce::File (norm).getFullPathName();
        const auto name = norm.fromLastOccurrenceOf ("/", false, false).toLowerCase();
        const auto parent = norm.upToLastOccurrenceOf ("/", false, false).fromLastOccurrenceOf ("/", false, false).toLowerCase();
        auto range = byName.equal_range (name);
        juce::String best;
        for (auto it = range.first; it != range.second; ++it)
        {
            if (! juce::File (it->second).existsAsFile()) continue;
            if (best.isEmpty() || juce::File (it->second).getParentDirectory().getFileName().toLowerCase() == parent) best = it->second;
        }
        relinked = best.isNotEmpty();
        return best;
    };

    juce::AudioFormatManager formats; formats.registerBasicFormats();
    std::map<juce::String, juce::String> mapped;   // ruta original → ruta aquí
    int n = 0;
    for (const auto& t : res.tracks)
    {
        if (cancel != nullptr && cancel->load()) break;
        if (progress && (++n % 20) == 0) progress ((float) n / (float) juce::jmax<size_t> (1, res.tracks.size()));
        bool relinked = false;
        const auto path = resolve (t.path, relinked);
        if (path.isEmpty()) { rep.missing.add (t.path); continue; }
        mapped[t.path] = path;
        if (relinked) ++rep.relinked;
        const juce::File f (path);
        LibEntry e = lib.describe (f, formats);
        if (o.tagsIfEmpty)
        {
            if (e.title.isEmpty() || e.title == f.getFileNameWithoutExtension()) e.title = t.title.isNotEmpty() ? t.title : e.title;
            if (e.artist.isEmpty()) e.artist = t.artist;
            if (e.album.isEmpty()) e.album = t.album;
            if (e.genre.isEmpty()) e.genre = t.genre;
            if (e.year.isEmpty()) e.year = t.year;
            if (e.comment.isEmpty()) e.comment = t.comment;
        }
        if (o.ratings) { if (t.rating > 0) e.rating = t.rating; e.playCount = juce::jmax (e.playCount, t.playCount); }
        if (o.grids && t.bpm > 20 && t.bpm < 300)
        {
            e.analysis.bpm = t.bpm;
            e.analysis.firstBeat = juce::jmax (0.0, t.firstBeat);
            e.analysis.beats = t.beats;
            e.analysis.beatsBar = t.beats.empty() ? 0 : t.beatsBar;
            if (! t.beats.empty())
            {
                // la rejilla fija de referencia empieza en el primer golpe importado
                const double b = 60.0 / e.analysis.bpm;
                e.analysis.firstBeat = std::fmod (t.beats[0], b);
                e.analysis.beatsBar = t.beatsBar - beatgrid::offsetFor (t.beats, e.analysis.bpm, e.analysis.firstBeat);
            }
            if (t.key >= 0) e.analysis.key = t.key;
            e.gridLocked = true;
        }
        else if (o.grids && t.key >= 0 && e.analysis.key < 0) e.analysis.key = t.key;
        if (o.cues)
        {
            if (t.cue >= 0) e.cues.cue = t.cue;
            for (size_t i = 0; i < t.hot.size(); ++i) if (t.hot[i] >= 0) e.cues.hotcues[i] = t.hot[i];
            if (t.mixIn >= 0) e.mixIn = t.mixIn;
            if (t.mixOut > 0 && t.mixOut > juce::jmax (0.0, t.mixIn)) e.mixOut = t.mixOut;
        }
        if (e.added == 0) e.added = juce::Time::currentTimeMillis();
        lib.store (e);
        ++rep.imported;
    }
    if (o.lists)
        for (const auto& l : res.lists)
        {
            juce::StringArray paths;
            for (const auto& p : l.paths)
            {
                auto it = mapped.find (p);
                if (it != mapped.end()) paths.add (it->second);
                else { bool rl = false; const auto q = resolve (p, rl); if (q.isNotEmpty()) paths.add (q); }
            }
            if (paths.isEmpty()) continue;
            const auto name = res.sourceName + ": " + l.name;
            lib.deletePlaylist (name);
            lib.createPlaylist (name);
            lib.addToPlaylist (name, paths);
            ++rep.lists;
        }
    lib.save();
    if (progress) progress (1.0f);
    return rep;
}
} // namespace torna::importer
