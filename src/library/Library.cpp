#include "Library.h"
#include "Trash.h"
#include "../engine/Analyzer.h"
#include "../engine/TagReader.h"
#include "../engine/FFmpeg.h"
#include <juce_events/juce_events.h>

namespace torna
{
Library::Library() { load(); loadExtras(); }

Library::~Library()
{
    cancelFlag.store (true);
    scanGeneration.store (-1);
    scanPool.removeAllJobs (true, 4000);
    analysisPool.removeAllJobs (true, 8000);
    for (int i = 0; i < 200 && saving.load(); ++i) juce::Thread::sleep (25);   // un guardado en marcha termina
    for (int i = 0; i < 1000 && soonRunning.load() > 0; ++i) juce::Thread::sleep (10);
    save();
    saveExtras();
}

juce::File Library::dataDirectory()
{
    // Se calcula y se crea UNA vez. Antes se creaba la carpeta en cada llamada (decenas por segundo desde el
    // reloj de la ventana); en Windows, con el antivirus o un disco lento, eso trabó la interfaz de 2 a 6 s
    // (visto en el registro de rendimiento de la 5.0.9).
    static const juce::File dir = []
    {
#if JUCE_LINUX || JUCE_BSD
    auto base = juce::SystemStats::getEnvironmentVariable ("XDG_DATA_HOME", {});
    auto dir = (base.isNotEmpty() ? juce::File (base)
                                  : juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile (".local/share"))
                   .getChildFile ("TornaDJ");
#else
    auto dir = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("TornaDJ");
#endif
        dir.createDirectory();
        return dir;
    }();
    if (! dir.isDirectory()) dir.createDirectory();   // si la borraron mientras TornaDJ estaba abierto
    return dir;
}

juce::var Library::entryToVar (const LibEntry& e)
{
    auto* o = new juce::DynamicObject();
    o->setProperty ("p", e.path); o->setProperty ("t", e.title); o->setProperty ("a", e.artist);
    o->setProperty ("al", e.album); o->setProperty ("ge", e.genre); o->setProperty ("y", e.year);
    o->setProperty ("co", e.comment); o->setProperty ("r", e.rating);
    if (e.tags.isNotEmpty()) o->setProperty ("tg", e.tags);
    if (e.health >= 0) { o->setProperty ("hs", e.health); if (e.healthInfo.isNotEmpty()) o->setProperty ("hn", e.healthInfo); }
    if (e.healthOk) o->setProperty ("hok", true);
    if (e.checksum.isNotEmpty()) { o->setProperty ("ck", e.checksum); o->setProperty ("cks", e.checksumSize); o->setProperty ("ckm", e.checksumMtime); }
    if (e.license.isNotEmpty()) o->setProperty ("lic", e.license);
    if (e.favourite) o->setProperty ("fav", true);
    if (e.mixIn >= 0) o->setProperty ("mi", e.mixIn);
    if (e.mixOut >= 0) o->setProperty ("mo", e.mixOut);
    o->setProperty ("ad", e.added);
    if (e.lastPlayed > 0) { o->setProperty ("lp", e.lastPlayed); o->setProperty ("pc", e.playCount); }
    o->setProperty ("d", e.duration); o->setProperty ("s", e.size); o->setProperty ("m", e.mtime);
    o->setProperty ("an", e.analyzed);
    if (e.gridLocked) o->setProperty ("gl", true);
    o->setProperty ("bpm", e.analysis.bpm); o->setProperty ("fb", e.analysis.firstBeat);
    o->setProperty ("key", e.analysis.key); o->setProperty ("g", e.analysis.gainDb); o->setProperty ("en", e.analysis.energy);
    if (e.analysis.lufs < 0) { o->setProperty ("lufs", e.analysis.lufs); o->setProperty ("pk", e.analysis.peakDb); o->setProperty ("tl", e.analysis.toneLow); o->setProperty ("th", e.analysis.toneHigh); }
    if (e.analysis.endSound > 0) { o->setProperty ("s0", e.analysis.startSound); o->setProperty ("s1", e.analysis.endSound); }
    if (e.analysis.hasBands)
    {
        juce::StringArray bd;
        for (float b : e.analysis.bands) bd.add (juce::String (b, 1));
        o->setProperty ("bd", bd.joinIntoString (","));
    }
    if (! e.analysis.sections.empty()) o->setProperty ("sec", structure::encode (e.analysis.sections));
    if (e.analysis.beats.size() >= 2) { o->setProperty ("beats", beatgrid::encode (e.analysis.beats)); if (e.analysis.beatsBar != 0) o->setProperty ("bbar", e.analysis.beatsBar); }
    o->setProperty ("cue", e.cues.cue);
    juce::Array<juce::var> hc;
    for (auto h : e.cues.hotcues) hc.add (h);
    o->setProperty ("hc", hc);
    return juce::var (o);
}

LibEntry Library::entryFromVar (const juce::var& v)
{
    LibEntry e;
    e.path = v["p"].toString();
    if (e.path.isEmpty()) return e;
    e.title = v["t"].toString(); e.artist = v["a"].toString();
    e.album = v["al"].toString(); e.genre = v["ge"].toString(); e.year = v["y"].toString();
    e.comment = v["co"].toString(); e.rating = (int) v["r"];
    e.tags = v["tg"].toString();
    e.health = v.hasProperty ("hs") ? (int) v["hs"] : -1;
    e.healthInfo = v["hn"].toString();
    e.healthOk = (bool) v["hok"];
    if (v.hasProperty ("ck")) { e.checksum = v["ck"].toString(); e.checksumSize = (juce::int64) v["cks"]; e.checksumMtime = (juce::int64) v["ckm"]; }
    e.license = v["lic"].toString();
    if (e.license.isEmpty() && e.path.contains (juce::String::fromUTF8 ("Música libre"))) e.license = readLicense (juce::File (e.path));
    e.favourite = (bool) v["fav"];
    e.mixIn = v.hasProperty ("mi") ? (double) v["mi"] : -1.0;
    e.mixOut = v.hasProperty ("mo") ? (double) v["mo"] : -1.0; e.added = (juce::int64) v["ad"]; e.lastPlayed = (juce::int64) v["lp"]; e.playCount = (int) v["pc"];
    e.duration = (double) v["d"]; e.size = (juce::int64) v["s"]; e.mtime = (juce::int64) v["m"];
    e.analyzed = (bool) v["an"];
    e.analysis.bpm = (double) v["bpm"]; e.analysis.firstBeat = (double) v["fb"];
    e.gridLocked = (bool) v["gl"];
    e.analysis.key = v.hasProperty ("key") ? (int) v["key"] : -1;
    e.analysis.sections = structure::decode (v["sec"].toString());
    e.analysis.beats = beatgrid::decode (v["beats"].toString());
    e.analysis.beatsBar = (int) v["bbar"];
    e.analysis.gainDb = (float) (double) v["g"];
    if (v.hasProperty ("lufs")) { e.analysis.lufs = (float) (double) v["lufs"]; e.analysis.peakDb = (float) (double) v["pk"];
                                  e.analysis.toneLow = (float) (double) v["tl"]; e.analysis.toneHigh = (float) (double) v["th"]; }
    if (v.hasProperty ("bd"))
    {
        const auto parts = juce::StringArray::fromTokens (v["bd"].toString(), ",", {});
        if (parts.size() == 10) { for (int k = 0; k < 10; ++k) e.analysis.bands[(size_t) k] = parts[k].getFloatValue(); e.analysis.hasBands = true; }
    }
    if (v.hasProperty ("s0")) { e.analysis.startSound = (float) (double) v["s0"]; e.analysis.endSound = (float) (double) v["s1"]; }
    e.analysis.energy = v.hasProperty ("en") ? (float) (double) v["en"] : analyzer::estimateEnergy (e.analysis.bpm, e.analysis.gainDb);
    e.cues.cue = (double) v["cue"];
    if (const auto* hc = v["hc"].getArray())
        for (int i = 0; i < juce::jmin (kNumHotcues, hc->size()); ++i) e.cues.hotcues[(size_t) i] = (double) (*hc)[i];
    return e;
}

void Library::load()
{
    const auto file = dataDirectory().getChildFile ("biblioteca.json");
    if (! file.existsAsFile()) return;
    auto json = juce::JSON::parse (file);
    if (json["tracks"].getArray() == nullptr && file.getSize() > 0)
    {
        // base de datos dañada (corte de luz, disco lleno…): se aparta y se usa la copia más reciente que esté bien
        file.copyFileTo (file.getSiblingFile ("biblioteca-danada-" + juce::Time::getCurrentTime().formatted ("%Y%m%d-%H%M%S") + ".json"));
        for (const auto& b : backups())
        {
            const auto j = juce::JSON::parse (b.dir.getChildFile ("biblioteca.json"));
            if (j["tracks"].getArray() != nullptr)
            {
                json = j;
                for (auto* n : { "biblioteca.json", "listas.json", "historial.json" })
                    if (b.dir.getChildFile (n).existsAsFile()) b.dir.getChildFile (n).copyFileTo (dataDirectory().getChildFile (n));
                recoveryNote = juce::String::fromUTF8 ("La base de datos estaba dañada y se recuperó automáticamente de la copia del ")
                               + b.when.formatted ("%d/%m/%Y %H:%M") + ".";
                break;
            }
        }
    }
    const auto* arr = json["tracks"].getArray();
    if (arr == nullptr) return;
    const juce::ScopedLock sl (lock);
    for (const auto& v : *arr)
    {
        auto e = entryFromVar (v);
        if (e.path.isEmpty()) continue;
        entries[e.path] = e;
    }
}

void Library::saveInBackground()
{
    if (saving.exchange (true)) return;   // ya hay una guardando
    juce::Thread::launch ([this]
    {
        save();
        saving.store (false);
    });
}

void Library::save()
{
    const juce::ScopedLock saveGuard (saveLock);
    juce::Array<juce::var> arr;
    // copia rápida con el candado puesto y el trabajo pesado (JSON de 1000 canciones con sus golpes) sin él:
    // antes todo se hacía con la biblioteca bloqueada y, desde la interfaz, cada minuto, congelaba la ventana
    std::vector<LibEntry> snapshot;
    {
        const juce::ScopedLock sl (lock);
        if (! dirty) return;
        snapshot.reserve (entries.size());
        for (const auto& kv : entries) snapshot.push_back (kv.second);
        dirty = false;
    }
    {
        for (const auto& e : snapshot)
        {
            arr.add (entryToVar (e));
        }
    }
    auto* root = new juce::DynamicObject();
    root->setProperty ("version", 1);
    root->setProperty ("tracks", arr);
    const auto file = dataDirectory().getChildFile ("biblioteca.json");
    juce::TemporaryFile tmp (file);
    if (tmp.getFile().replaceWithText (juce::JSON::toString (juce::var (root), true)))
        tmp.overwriteTargetFileWithTemporary();
}

void Library::addTransientRoot (const juce::String& prefix)
{
    const juce::ScopedLock sl (lock);
    transientRoots.addIfNotAlreadyThere (prefix);
}

void Library::removeTransientRoot (const juce::String& prefix)
{
    const juce::ScopedLock sl (lock);
    transientRoots.removeString (prefix);
    for (auto it = transientEntries.begin(); it != transientEntries.end();)
        it = it->first.startsWith (prefix) ? transientEntries.erase (it) : std::next (it);
}

bool Library::isTransient (const juce::String& path) const
{
    const juce::ScopedLock sl (lock);
    for (const auto& r : transientRoots) if (r.isNotEmpty() && path.startsWith (r)) return true;
    return false;
}

bool Library::lookupFast (const juce::String& path, LibEntry& out) const
{
    const juce::ScopedLock sl (lock);
    if (const auto t = transientEntries.find (path); t != transientEntries.end()) { out = t->second; return true; }
    const auto it = entries.find (path);
    if (it == entries.end()) return false;
    out = it->second;
    return true;
}

bool Library::lookup (const juce::File& f, LibEntry& out) const
{
    const juce::ScopedLock sl (lock);
    if (const auto t = transientEntries.find (keyFor (f)); t != transientEntries.end())
    {
        if (t->second.size != f.getSize() || t->second.mtime != f.getLastModificationTime().toMilliseconds()) return false;
        out = t->second;
        return true;
    }
    const auto it = entries.find (keyFor (f));
    if (it == entries.end()) return false;
    if (it->second.size != f.getSize() || it->second.mtime != f.getLastModificationTime().toMilliseconds()) return false;
    out = it->second;
    return true;
}

void Library::store (const LibEntry& e)
{
    const juce::ScopedLock sl (lock);
    for (const auto& r : transientRoots)
        if (r.isNotEmpty() && e.path.startsWith (r)) { transientEntries[e.path] = e; return; }   // el CD: solo en memoria
    if (ignoredLocked (e.path)) return;   // se quitó de la biblioteca a propósito: no vuelve sola
    entries[e.path] = e;
    dirty = true;
}

void Library::storeTags (const juce::File& f, const juce::String& tags)
{
    const juce::ScopedLock sl (lock);
    const auto it = entries.find (keyFor (f));
    if (it == entries.end()) return;
    it->second.tags = splitTags (tags).joinIntoString (", ");
    dirty = true;
}

juce::StringArray Library::allTags() const
{
    const juce::ScopedLock sl (lock);
    juce::StringArray out;
    for (const auto& [p, e] : entries) for (const auto& t : splitTags (e.tags)) out.addIfNotAlreadyThere (t);
    out.sort (true);
    return out;
}

void Library::storeCues (const juce::File& f, const TrackCues& cues)
{
    const juce::ScopedLock sl (lock);
    const auto it = entries.find (keyFor (f));
    if (it == entries.end()) return;
    it->second.cues = cues;
    dirty = true;
}

void Library::storeLoudness (const juce::File& f, float lufs, float peakDb, float tl, float th, float gainDb, float start, float end)
{
    const juce::ScopedLock sl (lock);
    const auto it = entries.find (keyFor (f));
    if (it == entries.end()) return;
    auto& a = it->second.analysis;
    a.lufs = lufs; a.peakDb = peakDb; a.toneLow = tl; a.toneHigh = th; a.gainDb = gainDb; a.startSound = start; a.endSound = end;
    dirty = true;
}

void Library::storeBands (const juce::File& f, const std::array<float, 10>& bands)
{
    const juce::ScopedLock sl (lock);
    auto it = entries.find (keyFor (f));
    if (it != entries.end()) { it->second.analysis.bands = bands; it->second.analysis.hasBands = true; dirty = true; return; }
    if (const auto t = transientEntries.find (keyFor (f)); t != transientEntries.end()) { t->second.analysis.bands = bands; t->second.analysis.hasBands = true; }
}

bool Library::toneAverage (float& low, float& high) const
{
    const juce::ScopedLock sl (lock);
    double l = 0, h = 0; int n = 0;
    for (auto& [k, e] : entries)
        if (e.analysis.lufs < 0 && (e.analysis.toneLow != 0 || e.analysis.toneHigh != 0)) { l += e.analysis.toneLow; h += e.analysis.toneHigh; ++n; }
    if (n < 10) { low = 4.0f; high = -14.0f; return false; }   // valores típicos de música actual
    low = (float) (l / n); high = (float) (h / n);
    return true;
}

void Library::storeVariableGrid (const juce::File& f, std::vector<double> beats, int bar)
{
    const juce::ScopedLock sl (lock);
    const auto it = entries.find (keyFor (f));
    if (it == entries.end()) return;
    it->second.analysis.beats = std::move (beats);
    it->second.analysis.beatsBar = bar;
    dirty = true;
}

void Library::storeBeatgrid (const juce::File& f, double bpm, double firstBeat)
{
    const juce::ScopedLock sl (lock);
    const auto it = entries.find (keyFor (f));
    if (it == entries.end()) return;
    it->second.analysis.bpm = bpm;
    it->second.analysis.firstBeat = firstBeat;
    dirty = true;
}

juce::String Library::readAttribution (const juce::File& audio)
{
    const auto txt = audio.withFileExtension ("licencia.txt");
    if (! txt.existsAsFile()) return {};
    for (auto l : juce::StringArray::fromLines (txt.loadFileAsString()))
        if (l.contains (juce::String::fromUTF8 ("Licencia: "))) return l.trim();
    return {};
}

juce::String Library::readLicense (const juce::File& audio)
{
    const auto a = readAttribution (audio);
    if (a.isEmpty()) return {};
    auto lic = a.fromLastOccurrenceOf (juce::String::fromUTF8 ("Licencia: "), false, false).trim();
    if (lic.contains (" http")) lic = lic.upToFirstOccurrenceOf (" http", false, false).trim();
    return lic == "?" ? juce::String::fromUTF8 ("libre (sin detalle)") : lic;
}

LibEntry Library::describe (const juce::File& f, juce::AudioFormatManager& formats)
{
    LibEntry e;
    if (lookup (f, e)) return e;
    {
        // si ya la conocíamos (y solo cambió el archivo) se conservan valoración, favorita, cues y fecha de alta
        const juce::ScopedLock sl (lock);
        const auto it = entries.find (keyFor (f));
        if (it != entries.end()) { e.rating = it->second.rating; e.favourite = it->second.favourite; e.cues = it->second.cues;
                                   e.mixIn = it->second.mixIn; e.mixOut = it->second.mixOut;
                                   e.added = it->second.added; e.playCount = it->second.playCount; e.lastPlayed = it->second.lastPlayed;
                                   e.tags = it->second.tags;
                                   // la salud se conserva solo si el archivo no cambió (si cambió, hay que revisarlo otra vez)
                                   if (it->second.size == f.getSize()) { e.health = it->second.health; e.healthInfo = it->second.healthInfo; e.healthOk = it->second.healthOk; } }
    }
    e.path = f.getFullPathName();
    e.size = f.getSize();
    e.mtime = f.getLastModificationTime().toMilliseconds();
    if (e.added == 0) e.added = juce::Time::currentTimeMillis();
    e.license = readLicense (f);
    const auto tags = readTags (f);
    e.title = tags.title; e.artist = tags.artist; e.album = tags.album;
    {
        // pista de CD de audio ya leída: el WAV no tiene etiquetas, los nombres vienen del índice / MusicBrainz
        const juce::ScopedLock sl (lock);
        if (const auto t = transientEntries.find (keyFor (f)); t != transientEntries.end() && e.title.isEmpty())
        { e.title = t->second.title; e.artist = t->second.artist; e.album = t->second.album; e.comment = t->second.comment; }
    }
    e.genre = tags.genre; e.year = tags.year; e.comment = tags.comment;
    if (std::unique_ptr<juce::AudioFormatReader> r (formats.createReaderFor (f)); r != nullptr && r->sampleRate > 0)
        e.duration = (double) r->lengthInSamples / r->sampleRate;
    else if (ffmpeg::ProbeInfo info; ffmpeg::available() && ffmpeg::probe (f, info))
        e.duration = info.duration;
    if (f.existsAsFile()) store (e);   // un nombre ilegible (codificación antigua) no entra en la base de datos
    else e.comment = juce::String::fromUTF8 ("Nombre de archivo con codificación antigua: Herramientas › Reparar nombres");
    return e;
}

void Library::scanFolder (const juce::File& folder, bool recursive, int generation,
                          std::function<void (int, std::vector<LibEntry>, bool)> onBatch)
{
    scanGeneration.store (generation);
    scanPool.removeAllJobs (false, 0);
    scanPool.addJob ([this, folder, recursive, generation, onBatch]
    {
        backgroundPriority (10);
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::vector<LibEntry> batch;
        auto flush = [&] (bool finished)
        {
            juce::MessageManager::callAsync ([onBatch, generation, b = std::move (batch), finished]() mutable { onBatch (generation, std::move (b), finished); });
            batch.clear();
        };
        juce::Array<juce::File> files;
        for (const auto& it : juce::RangedDirectoryIterator (folder, recursive, "*", juce::File::findFiles))
        {
            if (scanGeneration.load() != generation) return;
            if (isSupportedAudioFile (it.getFile()) && ! isIgnored (it.getFile().getFullPathName()) && ! trash::isInTrash (it.getFile().getFullPathName())) files.add (it.getFile());
            if (files.size() > 20000) break;
        }
        files.sort();
        for (const auto& f : files)
        {
            if (scanGeneration.load() != generation) return;
            batch.push_back (describe (f, formats));
            if (batch.size() >= 40) flush (false);
        }
        flush (true);
    });
}

void Library::analyzeSoon (const juce::Array<juce::File>& files, std::function<void (LibEntry)> onAnalyzed)
{
    ++soonRunning;
    launchBackground ([this, files, onAnalyzed]
    {
        const juce::ScopeGuard done { [this] { --soonRunning; } };
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        for (const auto& f : files)
        {
            LibEntry e = describe (f, formats);
            if (e.analyzed || ! f.existsAsFile()) continue;
            juce::AudioBuffer<float> audio; double sr = 0; juce::String err;
            if (! analyzer::decodeFile (formats, f, audio, sr, err, &cancelFlag)) continue;
            const auto cues = e.cues;
            const auto before = e.analysis;
            e.analysis = analyzer::analyze (audio, sr);
            if (e.gridLocked && before.bpm > 0) { e.analysis.bpm = before.bpm; e.analysis.firstBeat = before.firstBeat; e.analysis.beats = before.beats; e.analysis.beatsBar = before.beatsBar; if (before.key >= 0) e.analysis.key = before.key;
                { const auto mono = analyzer::toMono (audio); e.analysis.sections = structure::detect (mono.data(), (int64_t) mono.size(), sr, e.analysis.bpm, e.analysis.firstBeat); } }
            e.duration = audio.getNumSamples() / sr;
            e.analyzed = true;
            e.cues = cues;
            store (e);
            juce::MessageManager::callAsync ([onAnalyzed, e] { onAnalyzed (e); });
        }
    }, 5);
}

void Library::analyzeFiles (const juce::Array<juce::File>& files, std::function<void (LibEntry)> onAnalyzed,
                            std::function<void (int, int)> onProgress)
{
    cancelFlag.store (false);
    analyzing.store (true);
    analysisPool.addJob ([this, files, onAnalyzed, onProgress]
    {
        backgroundPriority (15);   // el análisis de la biblioteca nunca debe entrecortar la música
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        int done = 0;
        for (const auto& f : files)
        {
            if (cancelFlag.load()) break;
            LibEntry e = describe (f, formats);
            if (! e.analyzed)
            {
                juce::AudioBuffer<float> audio; double sr = 0; juce::String err;
                if (analyzer::decodeFile (formats, f, audio, sr, err, &cancelFlag))
                {
                    const auto cues = e.cues;
                    const auto before = e.analysis;
                    e.analysis = analyzer::analyze (audio, sr);
                    if (e.gridLocked && before.bpm > 0) { e.analysis.bpm = before.bpm; e.analysis.firstBeat = before.firstBeat; e.analysis.beats = before.beats; e.analysis.beatsBar = before.beatsBar; if (before.key >= 0) e.analysis.key = before.key;
                { const auto mono = analyzer::toMono (audio); e.analysis.sections = structure::detect (mono.data(), (int64_t) mono.size(), sr, e.analysis.bpm, e.analysis.firstBeat); } }
                    e.duration = audio.getNumSamples() / sr;
                    e.analyzed = true;
                    e.cues = cues;
                    store (e);
                    juce::MessageManager::callAsync ([onAnalyzed, e] { onAnalyzed (e); });
                }
            }
            ++done;
            juce::MessageManager::callAsync ([onProgress, done, total = files.size()] { onProgress (done, total); });
        }
        analyzing.store (false);
        juce::MessageManager::callAsync ([onProgress, total = files.size()] { onProgress (total, total); });
        save();
    });
}
} // namespace torna

namespace torna
{
// ------------------------------------------------------------------------------------------------
// Listas, listas inteligentes, historial, etiquetas y valoración
void Library::loadExtras()
{
    loadIgnored();
    const juce::ScopedLock sl (lock);
    const auto lj = juce::JSON::parse (dataDirectory().getChildFile ("listas.json"));
    if (const auto* arr = lj["lists"].getArray())
        for (const auto& v : *arr)
        {
            Playlist p;
            p.name = v["name"].toString();
            p.smart = (bool) v["smart"];
            if (const auto* ps = v["paths"].getArray()) for (const auto& x : *ps) p.paths.add (x.toString());
            const auto r = v["rule"];
            p.rule.text = r["text"].toString(); p.rule.genre = r["genre"].toString();
            p.rule.bpmMin = (double) r["bpmMin"]; p.rule.bpmMax = (double) r["bpmMax"];
            p.rule.key = r.hasProperty ("key") ? (int) r["key"] : -1;
            p.rule.compatibleKeys = r.hasProperty ("compat") ? (bool) r["compat"] : true;
            p.rule.minRating = (int) r["minRating"];
            p.rule.energyMin = (float) (double) r["energyMin"]; p.rule.energyMax = (float) (double) r["energyMax"];
            p.rule.lyrics = (int) r["lyrics"]; p.rule.aiStems = (int) r["aiStems"];
            p.rule.tags = r["tags"].toString(); p.rule.notPlayedDays = (int) r["notPlayedDays"]; p.rule.health = (int) r["health"]; p.rule.license = (int) r["license"];
            if (p.name.isNotEmpty()) lists.push_back (p);
        }
    const auto hj = juce::JSON::parse (dataDirectory().getChildFile ("historial.json"));
    if (const auto* arr = hj["sessions"].getArray())
        for (const auto& v : *arr)
        {
            HistorySession s;
            s.start = (juce::int64) v["start"];
            if (const auto* items = v["items"].getArray())
                for (const auto& it : *items)
                    s.items.push_back ({ it["p"].toString(), it["t"].toString(), it["a"].toString(), (juce::int64) it["at"] });
            if (! s.items.empty()) sessions.push_back (s);
        }
}

void Library::saveExtras()
{
    juce::Array<juce::var> la, ha;
    {
        const juce::ScopedLock sl (lock);
        for (const auto& p : lists)
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("name", p.name); o->setProperty ("smart", p.smart);
            juce::Array<juce::var> ps; for (const auto& x : p.paths) ps.add (x);
            o->setProperty ("paths", ps);
            auto* r = new juce::DynamicObject();
            r->setProperty ("text", p.rule.text); r->setProperty ("genre", p.rule.genre);
            r->setProperty ("bpmMin", p.rule.bpmMin); r->setProperty ("bpmMax", p.rule.bpmMax);
            r->setProperty ("key", p.rule.key); r->setProperty ("compat", p.rule.compatibleKeys); r->setProperty ("minRating", p.rule.minRating);
            r->setProperty ("energyMin", p.rule.energyMin); r->setProperty ("energyMax", p.rule.energyMax);
            r->setProperty ("lyrics", p.rule.lyrics); r->setProperty ("aiStems", p.rule.aiStems);
            r->setProperty ("tags", p.rule.tags); r->setProperty ("notPlayedDays", p.rule.notPlayedDays); r->setProperty ("health", p.rule.health); r->setProperty ("license", p.rule.license);
            o->setProperty ("rule", juce::var (r));
            la.add (juce::var (o));
        }
        for (const auto& s : sessions)
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("start", s.start);
            juce::Array<juce::var> items;
            for (const auto& it : s.items)
            {
                auto* io = new juce::DynamicObject();
                io->setProperty ("p", it.path); io->setProperty ("t", it.title); io->setProperty ("a", it.artist); io->setProperty ("at", it.time);
                items.add (juce::var (io));
            }
            o->setProperty ("items", items);
            ha.add (juce::var (o));
        }
    }
    auto write = [] (const juce::File& f, const juce::Identifier& key, const juce::Array<juce::var>& arr)
    {
        auto* root = new juce::DynamicObject();
        root->setProperty ("version", 1);
        root->setProperty (key, arr);
        juce::TemporaryFile tmp (f);
        if (tmp.getFile().replaceWithText (juce::JSON::toString (juce::var (root), true))) tmp.overwriteTargetFileWithTemporary();
    };
    write (dataDirectory().getChildFile ("listas.json"), "lists", la);
    write (dataDirectory().getChildFile ("historial.json"), "sessions", ha);
}

bool Library::createPlaylist (const juce::String& name, bool smart, const SmartRule& rule)
{
    {
        const juce::ScopedLock sl (lock);
        if (name.trim().isEmpty()) return false;
        for (const auto& p : lists) if (p.name.equalsIgnoreCase (name.trim())) return false;
        Playlist p; p.name = name.trim(); p.smart = smart; p.rule = rule;
        lists.push_back (p);
    }
    saveExtras();
    return true;
}

void Library::renamePlaylist (const juce::String& from, const juce::String& to)
{
    { const juce::ScopedLock sl (lock); for (auto& p : lists) if (p.name == from && to.trim().isNotEmpty()) p.name = to.trim(); }
    saveExtras();
}

void Library::deletePlaylist (const juce::String& name)
{
    { const juce::ScopedLock sl (lock); lists.erase (std::remove_if (lists.begin(), lists.end(), [&] (const Playlist& p) { return p.name == name; }), lists.end()); }
    saveExtras();
}

void Library::addToPlaylist (const juce::String& name, const juce::StringArray& paths)
{
    { const juce::ScopedLock sl (lock); for (auto& p : lists) if (p.name == name && ! p.smart) p.paths.addArray (paths); }
    saveExtras();
}

void Library::removeFromPlaylist (const juce::String& name, int index)
{
    { const juce::ScopedLock sl (lock); for (auto& p : lists) if (p.name == name) p.paths.remove (index); }
    saveExtras();
}

void Library::moveInPlaylist (const juce::String& name, int index, int delta)
{
    {
        const juce::ScopedLock sl (lock);
        for (auto& p : lists)
            if (p.name == name && index + delta >= 0 && index + delta < p.paths.size()) p.paths.move (index, index + delta);
    }
    saveExtras();
}

void Library::setSmartRule (const juce::String& name, const SmartRule& rule)
{
    { const juce::ScopedLock sl (lock); for (auto& p : lists) if (p.name == name) p.rule = rule; }
    saveExtras();
}

juce::StringArray splitTags (const juce::String& s)
{
    juce::StringArray out;
    for (auto t : juce::StringArray::fromTokens (s, ",;", ""))
        if (t.trim().isNotEmpty()) out.addIfNotAlreadyThere (t.trim().toLowerCase());
    return out;
}

std::function<int (const juce::String&)>& Library::markProvider()
{
    static std::function<int (const juce::String&)> f;
    return f;
}

bool Library::matches (const LibEntry& e, const SmartRule& r)
{
    if (r.energyMin > 0 && (e.analysis.energy <= 0 || e.analysis.energy < r.energyMin)) return false;
    if (r.energyMax > 0 && (e.analysis.energy <= 0 || e.analysis.energy > r.energyMax)) return false;
    if (r.health == 1 && ! (e.health >= 1 && ! e.healthOk)) return false;
    if (r.health == 2 && ! (e.health == 0 || e.healthOk)) return false;
    if (r.health == 3 && e.health >= 0) return false;
    if (r.license == 1 && e.license.isEmpty()) return false;
    if (r.license == 2 && ! e.licenseCommercialOk()) return false;
    if (r.license == 3 && e.license.isNotEmpty()) return false;
    if (r.notPlayedDays > 0 && e.lastPlayed > 0
        && juce::Time::currentTimeMillis() - e.lastPlayed < (juce::int64) r.notPlayedDays * 86400000LL) return false;
    if (r.tags.isNotEmpty())
    {
        const auto have = splitTags (e.tags);
        for (const auto& t : splitTags (r.tags)) if (! have.contains (t)) return false;
    }
    if ((r.lyrics != 0 || r.aiStems != 0) && markProvider())
    {
        const int m = markProvider() (e.path);
        if (r.lyrics == 1 && ! (m & 1)) return false;
        if (r.lyrics == 2 && (m & 1)) return false;
        if (r.aiStems == 1 && ! (m & 2)) return false;
        if (r.aiStems == 2 && (m & 2)) return false;
    }
    if (r.text.isNotEmpty())
    {
        const auto hay = (e.title + " " + e.artist + " " + e.album + " " + e.genre + " " + e.comment + " " + e.tags).toLowerCase();
        for (const auto& w : juce::StringArray::fromTokens (r.text.toLowerCase(), " ", "")) if (w.isNotEmpty() && ! hay.contains (w)) return false;
    }
    if (r.genre.isNotEmpty() && ! e.genre.containsIgnoreCase (r.genre)) return false;
    if (r.bpmMin > 0 && (e.analysis.bpm <= 0 || e.analysis.bpm < r.bpmMin)) return false;
    if (r.bpmMax > 0 && (e.analysis.bpm <= 0 || e.analysis.bpm > r.bpmMax)) return false;
    if (e.rating < r.minRating) return false;
    if (r.key >= 0)
    {
        const int k = e.analysis.key;
        if (k < 0) return false;
        if (k != r.key)
        {
            if (! r.compatibleKeys) return false;
            const auto a = keyCamelot (k), b = keyCamelot (r.key);
            const int na = a.getIntValue(), nb = b.getIntValue();
            const bool sameLetter = a.getLastCharacter() == b.getLastCharacter();
            const int d = std::abs (na - nb);
            const bool neighbour = sameLetter && (d == 1 || d == 11);
            const bool relative = ! sameLetter && na == nb;
            if (! neighbour && ! relative) return false;
        }
    }
    return true;
}

juce::StringArray Library::playlistPaths (const juce::String& name) const
{
    const juce::ScopedLock sl (lock);
    for (const auto& p : lists)
    {
        if (p.name != name) continue;
        if (! p.smart) return p.paths;
        juce::StringArray out;
        for (const auto& [path, e] : entries)
            if (matches (e, p.rule) && juce::File (path).existsAsFile()) out.add (path);
        return out;
    }
    return {};
}

void Library::addToHistory (const juce::File& f, const juce::String& title, const juce::String& artist)
{
    {
        const juce::ScopedLock sl (lock);
        const auto now = juce::Time::currentTimeMillis();
        if (! sessionStarted || sessions.empty()) { sessions.push_back ({ now, {} }); sessionStarted = true; }
        sessions.back().items.push_back ({ f.getFullPathName(), title, artist, now });
        while (sessions.size() > 200) sessions.erase (sessions.begin());
    }
    saveExtras();
}

void Library::storeTags (const juce::File& f, const LibEntry& t)
{
    const juce::ScopedLock sl (lock);
    auto& e = entries[f.getFullPathName()];
    e.path = f.getFullPathName();
    e.title = t.title; e.artist = t.artist; e.album = t.album; e.genre = t.genre; e.year = t.year; e.comment = t.comment;
    e.size = f.getSize(); e.mtime = f.getLastModificationTime().toMilliseconds();   // el archivo cambió al escribir etiquetas
    dirty = true;
}

void Library::storeRating (const juce::File& f, int stars)
{
    const juce::ScopedLock sl (lock);
    const auto it = entries.find (f.getFullPathName());
    if (it == entries.end()) return;
    it->second.rating = juce::jlimit (0, 5, stars);
    dirty = true;
}

void Library::describeFiles (const juce::StringArray& paths, int generation,
                             std::function<void (int, std::vector<LibEntry>, bool)> onBatch)
{
    scanGeneration.store (generation);
    scanPool.removeAllJobs (false, 0);
    scanPool.addJob ([this, paths, generation, onBatch]
    {
        backgroundPriority (10);
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::vector<LibEntry> batch;
        for (const auto& p : paths)
        {
            if (scanGeneration.load() != generation) return;
            const juce::File f (p);
            if (f.existsAsFile()) batch.push_back (describe (f, formats));
            else { LibEntry e; e.path = p; e.title = f.getFileNameWithoutExtension() + juce::String::fromUTF8 (" (no encontrado)"); batch.push_back (e); }
        }
        juce::MessageManager::callAsync ([onBatch, generation, b = std::move (batch)]() mutable { onBatch (generation, std::move (b), true); });
    });
}
} // namespace torna
