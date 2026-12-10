// TornaDJ — mantenimiento de la biblioteca: favoritas, carpetas vigiladas, canciones movidas o
// desaparecidas, duplicados y copias de seguridad.
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Library.h"
#include "Trash.h"
#include "FileNames.h"
#include "../engine/TagReader.h"
#include <unordered_map>

namespace torna
{
static juce::String U (const char* s) { return juce::String::fromUTF8 (s); }

void Library::setFavourite (const juce::StringArray& paths, bool on)
{
    const juce::ScopedLock sl (lock);
    for (const auto& p : paths)
    {
        auto it = entries.find (p);
        if (it == entries.end()) { LibEntry e; e.path = p; e.title = juce::File (p).getFileNameWithoutExtension(); e.added = juce::Time::currentTimeMillis(); it = entries.emplace (p, e).first; }
        it->second.favourite = on;
    }
    dirty = true;
}

juce::StringArray Library::favouritePaths() const
{
    const juce::ScopedLock sl (lock);
    juce::StringArray out;
    for (const auto& [p, e] : entries) if (e.favourite) out.add (p);
    return out;
}

std::vector<LibEntry> Library::allEntries() const
{
    const juce::ScopedLock sl (lock);
    std::vector<LibEntry> out;
    out.reserve (entries.size());
    for (const auto& [p, e] : entries) out.push_back (e);
    return out;
}

void Library::storeMixPoints (const juce::File& f, double mixIn, double mixOut)
{
    const juce::ScopedLock sl (lock);
    const auto it = entries.find (f.getFullPathName());
    if (it == entries.end()) return;
    it->second.mixIn = mixIn;
    it->second.mixOut = mixOut;
    dirty = true;
}

void Library::notePlayed (const juce::File& f)
{
    const juce::ScopedLock sl (lock);
    const auto it = entries.find (f.getFullPathName());
    if (it == entries.end()) return;
    it->second.lastPlayed = juce::Time::currentTimeMillis();
    ++it->second.playCount;
    dirty = true;
}

// ------------------------------------------------------------------------------------------------
Library::SyncReport Library::syncFolders (const juce::StringArray& folders, const std::atomic<bool>& cancel)
{
    SyncReport r;
    std::set<juce::String> onDisk;
    std::unordered_multimap<std::string, juce::String> byNameSize;   // "nombre|tamaño" → ruta (para encontrar las movidas)
    for (const auto& folderPath : folders)
    {
        const juce::File folder (folderPath);
        if (! folder.isDirectory()) continue;   // memoria USB o disco desconectado: no se declara nada desaparecido
        for (const auto& it : juce::RangedDirectoryIterator (folder, true, "*", juce::File::findFiles))
        {
            if (cancel.load()) return r;
            const auto f = it.getFile();
            if (! isSupportedAudioFile (f) || ! f.existsAsFile()) continue;
            if (isIgnored (f.getFullPathName()) || trash::isInTrash (f.getFullPathName())) continue;   // quitada a propósito o en la papelera: no es «nueva»
            onDisk.insert (f.getFullPathName());
            byNameSize.emplace ((f.getFileName() + "|" + juce::String (it.getFileSize())).toStdString(), f.getFullPathName());
            if (onDisk.size() > 200000) break;
        }
        for (const auto& raw : filenames::findBadNames (folder, true, 5000)) r.badNames.add (filenames::readable (raw));
    }
    r.total = (int) onDisk.size();

    // carpetas vigiladas que están conectadas, con su separador al final («/» en Linux, «\\» en Windows)
    juce::StringArray watched;
    for (const auto& f : folders)
        if (juce::File (f).isDirectory()) watched.add (juce::File (f).getFullPathName() + juce::File::getSeparatorString());
    std::vector<LibEntry> missing;
    {
        const juce::ScopedLock sl (lock);
        for (const auto& [path, e] : entries)
        {
            bool underWatched = false;
            for (const auto& w : watched)
               #if JUCE_WINDOWS
                if (path.startsWithIgnoreCase (w)) underWatched = true;   // en Windows «C:\Música» y «c:\música» son la misma carpeta
               #else
                if (path.startsWith (w)) underWatched = true;
               #endif
            if (underWatched && onDisk.count (path) == 0 && ! juce::File (path).existsAsFile()) missing.push_back (e);
        }
        for (const auto& p : onDisk) if (entries.find (p) == entries.end()) r.added.add (p);
    }
    // ¿se movió o se renombró la carpeta? mismo nombre y tamaño en otro sitio → se actualiza sola
    for (const auto& e : missing)
    {
        const auto key = (juce::File (e.path).getFileName() + "|" + juce::String (e.size)).toStdString();
        const auto range = byNameSize.equal_range (key);
        juce::String target;
        int count = 0;
        for (auto i = range.first; i != range.second; ++i) if (r.added.contains (i->second)) { target = i->second; ++count; }
        if (count == 1)
        {
            replacePath (e.path, target);
            r.relinkedFrom.add (e.path); r.relinkedTo.add (target);
            r.added.removeString (target);
        }
        else r.missing.add (e.path);
    }
    // las nuevas entran en la base de datos con sus etiquetas (el análisis de BPM se hace aparte)
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    for (const auto& p : r.added)
    {
        if (cancel.load()) break;
        describe (juce::File (p), formats);
    }
    return r;
}

void Library::removeEntries (const juce::StringArray& paths, bool alsoHistory)
{
    {
        const juce::ScopedLock sl (lock);
        for (const auto& p : paths) entries.erase (p);
        for (auto& l : lists) for (const auto& p : paths) l.paths.removeString (p);
        if (alsoHistory)
            for (auto& s : sessions)
                s.items.erase (std::remove_if (s.items.begin(), s.items.end(), [&] (const HistoryItem& i) { return paths.contains (i.path); }), s.items.end());
        dirty = true;
    }
    saveExtras();
}

void Library::replacePath (const juce::String& from, const juce::String& to)
{
    {
        const juce::ScopedLock sl (lock);
        auto it = entries.find (from);
        if (it != entries.end())
        {
            auto e = it->second;
            entries.erase (it);
            const auto existing = entries.find (to);
            if (existing == entries.end())
            {
                e.path = to;
                entries[to] = e;
            }
            else
            {
                // se fusiona: la que queda hereda lo mejor de la otra
                auto& k = existing->second;
                k.rating = juce::jmax (k.rating, e.rating);
                k.favourite = k.favourite || e.favourite;
                k.playCount += e.playCount;
                if (k.cues.cue <= 0 && e.cues.cue > 0) k.cues = e.cues;
            }
        }
        for (auto& l : lists)
            for (int i = 0; i < l.paths.size(); ++i)
                if (l.paths[i] == from) l.paths.set (i, to);
        for (auto& s : sessions) for (auto& i : s.items) if (i.path == from) i.path = to;
        dirty = true;
    }
    saveExtras();
}

// ------------------------------------------------------------------------------------------------
juce::String Library::normalizedTitle (const juce::String& s)
{
    auto t = s.toLowerCase();
    // fuera lo que va entre paréntesis o corchetes: (Official Video), [HD], (Remastered 2011)…
    for (const auto& pair : { std::pair<juce::juce_wchar, juce::juce_wchar> { '(', ')' }, { '[', ']' }, { '{', '}' } })
        for (int guard = 0; guard < 8; ++guard)
        {
            const int a = t.indexOfChar (pair.first);
            if (a < 0) break;
            const int b = t.indexOfChar (a, pair.second);
            if (b < 0) { t = t.substring (0, a); break; }
            t = t.substring (0, a) + " " + t.substring (b + 1);
        }
    for (auto* w : { " feat.", " feat ", " ft.", " ft ", " - official", " official video", " video oficial", " lyrics", " letra", " audio" })
    {
        const int i = t.indexOf (w);
        if (i > 0) t = t.substring (0, i);
    }
    // sin tildes ni signos: «Canción» = «cancion»
    juce::String out;
    const juce::String from = U ("áàäâãéèëêíìïîóòöôõúùüûñç"), to = "aaaaaeeeeiiiiooooouuuunc";
    for (auto ch : t)
    {
        const int k = from.indexOfChar (ch);
        if (k >= 0) ch = to[k];
        if (juce::CharacterFunctions::isLetterOrDigit (ch)) out += ch;
    }
    return out;
}

static juce::String contentKey (const juce::File& f)
{
    // huella rápida: tamaño + 64 KB del principio + 64 KB del final (no hace falta leer canciones enteras)
    juce::FileInputStream in (f);
    if (! in.openedOk()) return {};
    const auto size = in.getTotalLength();
    juce::MemoryBlock head, tail;
    in.readIntoMemoryBlock (head, 65536);
    if (size > 131072) { in.setPosition (size - 65536); in.readIntoMemoryBlock (tail, 65536); }
    juce::MemoryOutputStream mo;
    mo << size;
    mo.write (head.getData(), head.getSize());
    mo.write (tail.getData(), tail.getSize());
    return juce::String (size) + ":" + juce::String::toHexString ((juce::int64) juce::DefaultHashFunctions::generateHash (mo.toString(), 0x7fffffff))
           + juce::String::toHexString ((juce::int64) mo.getMemoryBlock().toBase64Encoding().hashCode64());
}

std::vector<Library::DuplicateGroup> Library::findDuplicates (const std::atomic<bool>& cancel, std::function<void (float)> progress)
{
    std::vector<DuplicateGroup> groups;
    auto all = allEntries();
    all.erase (std::remove_if (all.begin(), all.end(), [] (const LibEntry& e) { return ! juce::File (e.path).existsAsFile(); }), all.end());

    // 1) mismo tamaño → se compara el contenido
    std::map<juce::int64, std::vector<size_t>> bySize;
    for (size_t i = 0; i < all.size(); ++i) bySize[all[i].size].push_back (i);
    std::set<size_t> used;
    size_t done = 0;
    for (auto& [size, idx] : bySize)
    {
        done += idx.size();
        if (progress) progress (0.5f * (float) done / (float) juce::jmax ((size_t) 1, all.size()));
        if (cancel.load()) return groups;
        if (idx.size() < 2 || size <= 0) continue;
        std::map<juce::String, std::vector<size_t>> byKey;
        for (auto i : idx) byKey[contentKey (juce::File (all[i].path))].push_back (i);
        for (auto& [k, v] : byKey)
            if (k.isNotEmpty() && v.size() > 1)
            {
                DuplicateGroup g; g.reason = U ("Archivos idénticos (mismo contenido)");
                for (auto i : v) { g.items.push_back (all[i]); used.insert (i); }
                groups.push_back (g);
            }
    }
    // 2) misma canción (artista + título normalizados) y duración parecida (±3 s)
    std::map<juce::String, std::vector<size_t>> byName;
    for (size_t i = 0; i < all.size(); ++i)
    {
        if (used.count (i)) continue;
        const auto& e = all[i];
        auto title = e.title.isNotEmpty() ? e.title : juce::File (e.path).getFileNameWithoutExtension();
        const auto key = normalizedTitle (e.artist) + "|" + normalizedTitle (title);
        if (normalizedTitle (title).length() < 2) continue;
        byName[key].push_back (i);
    }
    for (auto& [k, v] : byName)
    {
        if (v.size() < 2) continue;
        // se agrupan solo las de duración parecida (una versión extendida de 7 min no es un duplicado)
        std::vector<bool> taken (v.size(), false);
        for (size_t a = 0; a < v.size(); ++a)
        {
            if (taken[a]) continue;
            DuplicateGroup g; g.reason = U ("La misma canción (artista, título y duración)");
            g.items.push_back (all[v[a]]);
            for (size_t b = a + 1; b < v.size(); ++b)
            {
                const double da = all[v[a]].duration, db = all[v[b]].duration;
                if (! taken[b] && (da <= 0 || db <= 0 || std::abs (da - db) <= 3.0)) { g.items.push_back (all[v[b]]); taken[b] = true; }
            }
            if (g.items.size() > 1) groups.push_back (g);
        }
    }
    // cuál conservar: mejor calidad (kbps estimados), luego más etiquetas, valoración y uso
    for (auto& g : groups)
    {
        auto score = [] (const LibEntry& e)
        {
            const double kbps = e.duration > 0 ? e.size * 8.0 / e.duration / 1000.0 : 0.0;
            const int tags = (e.title.isNotEmpty() ? 1 : 0) + (e.artist.isNotEmpty() ? 1 : 0) + (e.album.isNotEmpty() ? 1 : 0) + (e.genre.isNotEmpty() ? 1 : 0);
            const bool lossless = juce::File (e.path).hasFileExtension ("flac;wav;aiff;aif");
            // la salud manda: una copia dañada nunca es la que se queda, y una «a revisar» pierde ante una sana
            const double health = e.healthOk || e.health <= 0 ? 0.0 : (e.health >= 2 ? -1.0e6 : -150000.0);
            return health + (lossless ? 100000.0 : 0.0) + juce::jmin (kbps, 1411.0) * 10.0 + tags * 5.0 + e.rating * 3.0 + (e.favourite ? 4.0 : 0.0) + juce::jmin (e.playCount, 10);
        };
        for (size_t i = 1; i < g.items.size(); ++i) if (score (g.items[i]) > score (g.items[(size_t) g.keep])) g.keep = (int) i;
    }
    if (progress) progress (1.0f);
    return groups;
}

// ------------------------------------------------------------------------------------------------
juce::File Library::backupDirectory() { return dataDirectory().getChildFile ("copias"); }

bool Library::makeBackup (const juce::String& reason)
{
    save(); saveExtras();
    const auto dir = backupDirectory().getChildFile (juce::Time::getCurrentTime().formatted ("%Y-%m-%d_%H-%M-%S"));
    if (! dir.createDirectory()) return false;
    bool any = false;
    for (auto* n : { "biblioteca.json", "listas.json", "historial.json", "automix.json", "ignoradas.json" })
    {
        const auto f = dataDirectory().getChildFile (n);
        if (f.existsAsFile()) any = f.copyFileTo (dir.getChildFile (n)) || any;
    }
    dir.getChildFile ("motivo.txt").replaceWithText (reason);
    // se guardan las 20 más recientes
    auto all = backups();
    for (size_t i = 20; i < all.size(); ++i) all[i].dir.deleteRecursively();
    return any;
}

std::vector<Library::BackupInfo> Library::backups() const
{
    std::vector<BackupInfo> out;
    for (const auto& d : backupDirectory().findChildFiles (juce::File::findDirectories, false))
    {
        BackupInfo b;
        b.dir = d;
        b.when = d.getCreationTime();
        const auto n = d.getFileName();   // 2026-11-17_14-05-00
        if (n.length() >= 19)
            b.when = juce::Time (n.substring (0, 4).getIntValue(), n.substring (5, 7).getIntValue() - 1, n.substring (8, 10).getIntValue(),
                                 n.substring (11, 13).getIntValue(), n.substring (14, 16).getIntValue(), n.substring (17, 19).getIntValue());
        b.reason = d.getChildFile ("motivo.txt").loadFileAsString().trim();
        const auto bj = juce::JSON::parse (d.getChildFile ("biblioteca.json"));
        if (auto* a = bj["tracks"].getArray()) b.tracks = a->size();
        const auto lj = juce::JSON::parse (d.getChildFile ("listas.json"));
        if (auto* a = lj["lists"].getArray()) b.lists = a->size();
        out.push_back (b);
    }
    std::sort (out.begin(), out.end(), [] (const BackupInfo& a, const BackupInfo& b) { return a.when > b.when; });
    return out;
}

bool Library::restoreBackup (const juce::File& dir)
{
    if (juce::JSON::parse (dir.getChildFile ("biblioteca.json"))["tracks"].getArray() == nullptr) return false;
    makeBackup (U ("Antes de restaurar la copia del ") + dir.getFileName());
    for (auto* n : { "biblioteca.json", "listas.json", "historial.json", "automix.json" })
        if (dir.getChildFile (n).existsAsFile()) dir.getChildFile (n).copyFileTo (dataDirectory().getChildFile (n));
    // las quitadas de la biblioteca: las de la copia (una copia anterior a esta función no tiene ninguna)
    if (dir.getChildFile ("ignoradas.json").existsAsFile()) dir.getChildFile ("ignoradas.json").copyFileTo (dataDirectory().getChildFile ("ignoradas.json"));
    else dataDirectory().getChildFile ("ignoradas.json").deleteFile();
    {
        const juce::ScopedLock sl (lock);
        entries.clear(); lists.clear(); sessions.clear();
        dirty = false;
    }
    load();
    loadExtras();
    return true;
}

// ------------------------------------------------------------------------------------------------
// canciones y carpetas quitadas de la biblioteca a propósito
namespace
{
    // «/música/salsa» contiene «/música/salsa/x.mp3» pero no «/música/salsa vieja/x.mp3»
    bool under (const juce::String& path, const juce::String& folder)
    {
        const auto sep = juce::File::getSeparatorString();
        const auto f = folder.endsWith (sep) ? folder : folder + sep;
       #if JUCE_WINDOWS
        return path.startsWithIgnoreCase (f);
       #else
        return path.startsWith (f);
       #endif
    }
    bool samePath (const juce::String& a, const juce::String& b)
    {
       #if JUCE_WINDOWS
        return a.equalsIgnoreCase (b);
       #else
        return a == b;
       #endif
    }
}

bool Library::ignoredLocked (const juce::String& path) const
{
    for (const auto& r : ignored)
        if (r.folder ? (samePath (path, r.path) || under (path, r.path)) : samePath (path, r.path)) return true;
    return false;
}

bool Library::isIgnored (const juce::String& path) const
{
    const juce::ScopedLock sl (lock);
    return ignoredLocked (path);
}

bool Library::isIgnoredFolder (const juce::String& folder) const
{
    const juce::ScopedLock sl (lock);
    for (const auto& r : ignored)
        if (r.folder && (samePath (folder, r.path) || under (folder, r.path))) return true;
    return false;
}

void Library::forget (const juce::StringArray& files, const juce::StringArray& folders)
{
    const auto now = juce::Time::currentTimeMillis();
    juce::StringArray gone;
    {
        const juce::ScopedLock sl (lock);
        auto take = [&] (const juce::String& p, std::vector<juce::var>& saved)
        {
            if (auto it = entries.find (p); it != entries.end()) { saved.push_back (entryToVar (it->second)); gone.add (p); }
        };
        for (const auto& folder : folders)
        {
            IgnoredRecord r; r.path = folder; r.folder = true; r.when = now;
            for (const auto& [p, e] : entries) if (under (p, folder)) { r.saved.push_back (entryToVar (e)); gone.add (p); }
            for (const auto& l : lists) for (const auto& p : l.paths) if (under (p, folder)) gone.addIfNotAlreadyThere (p);
            // una carpeta que contiene a otra ya apartada: se juntan en una sola
            for (auto it = ignored.begin(); it != ignored.end();)
                if (under (it->path, folder) || samePath (it->path, folder)) { for (auto& v : it->saved) r.saved.push_back (v); it = ignored.erase (it); }
                else ++it;
            ignored.push_back (std::move (r));
        }
        for (const auto& f : files)
        {
            if (ignoredLocked (f)) continue;
            IgnoredRecord r; r.path = f; r.when = now;
            take (f, r.saved);
            ignored.push_back (std::move (r));
        }
    }
    removeEntries (gone);   // también de las listas (las favoritas son una marca de la canción: se van con ella)
    saveIgnored();
}

void Library::forgetDeleted (const juce::StringArray& files, const juce::StringArray& folders)
{
    juce::StringArray gone (files);
    {
        const juce::ScopedLock sl (lock);
        for (const auto& folder : folders)
        {
            for (const auto& [p, e] : entries) if (under (p, folder)) gone.add (p);
            for (const auto& l : lists) for (const auto& p : l.paths) if (under (p, folder)) gone.addIfNotAlreadyThere (p);
            ignored.erase (std::remove_if (ignored.begin(), ignored.end(), [&] (const IgnoredRecord& r)
                                           { return samePath (r.path, folder) || under (r.path, folder); }), ignored.end());
        }
        for (const auto& f : files)
            ignored.erase (std::remove_if (ignored.begin(), ignored.end(), [&] (const IgnoredRecord& r) { return ! r.folder && samePath (r.path, f); }), ignored.end());
    }
    removeEntries (gone);
    saveIgnored();
}

std::vector<Library::Ignored> Library::ignoredItems() const
{
    const juce::ScopedLock sl (lock);
    std::vector<Ignored> out;
    for (const auto& r : ignored) out.push_back ({ r.path, r.folder, r.when, r.folder ? (int) r.saved.size() : 1 });
    std::sort (out.begin(), out.end(), [] (const Ignored& a, const Ignored& b) { return a.when > b.when; });
    return out;
}

int Library::unignore (const juce::StringArray& paths)
{
    int back = 0;
    {
        const juce::ScopedLock sl (lock);
        for (auto it = ignored.begin(); it != ignored.end();)
        {
            bool match = false;
            for (const auto& p : paths) if (samePath (p, it->path)) match = true;
            if (! match) { ++it; continue; }
            for (const auto& v : it->saved)
            {
                auto e = entryFromVar (v);
                // vuelve con lo que se sabía (BPM, cues, valoración…) si el archivo sigue ahí; si cambió, se vuelve a leer al verlo
                if (e.path.isNotEmpty() && juce::File (e.path).existsAsFile() && entries.find (e.path) == entries.end()) { entries[e.path] = e; ++back; }
            }
            if (! it->folder && it->saved.empty() && juce::File (it->path).existsAsFile()) ++back;   // no tenía datos: entrará al buscar
            it = ignored.erase (it);
            dirty = true;
        }
    }
    saveIgnored();
    return back;
}

void Library::unignoreUnder (const juce::String& pathOrFolder)
{
    juce::StringArray back;
    {
        const juce::ScopedLock sl (lock);
        for (const auto& r : ignored)
            if (samePath (r.path, pathOrFolder) || under (r.path, pathOrFolder) || (r.folder && under (pathOrFolder, r.path))) back.add (r.path);
    }
    if (! back.isEmpty()) unignore (back);
}

void Library::loadIgnored()
{
    const auto j = juce::JSON::parse (dataDirectory().getChildFile ("ignoradas.json"));
    const juce::ScopedLock sl (lock);
    ignored.clear();
    if (const auto* arr = j["items"].getArray())
        for (const auto& v : *arr)
        {
            IgnoredRecord r;
            r.path = v["p"].toString(); r.folder = (bool) v["carpeta"]; r.when = (juce::int64) v["at"];
            if (const auto* sv = v["datos"].getArray()) for (const auto& x : *sv) r.saved.push_back (x);
            if (r.path.isNotEmpty()) ignored.push_back (std::move (r));
        }
}

void Library::saveIgnored() const
{
    juce::Array<juce::var> arr;
    {
        const juce::ScopedLock sl (lock);
        for (const auto& r : ignored)
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("p", r.path); o->setProperty ("carpeta", r.folder); o->setProperty ("at", r.when);
            juce::Array<juce::var> sv; for (const auto& x : r.saved) sv.add (x);
            o->setProperty ("datos", sv);
            arr.add (juce::var (o));
        }
    }
    auto* root = new juce::DynamicObject();
    root->setProperty ("version", 1);
    root->setProperty ("items", arr);
    const auto f = dataDirectory().getChildFile ("ignoradas.json");
    if (arr.isEmpty() && ! f.existsAsFile()) return;
    juce::TemporaryFile tmp (f);
    if (tmp.getFile().replaceWithText (juce::JSON::toString (juce::var (root), false))) tmp.overwriteTargetFileWithTemporary();
}
} // namespace torna
