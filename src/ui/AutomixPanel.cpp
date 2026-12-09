// TornaDJ — cola y panel de automix
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "AutomixPanel.h"
#include "../engine/StemSeparator.h"
#include "engine/TagReader.h"
#include <set>
#include <random>

namespace torna
{
juce::String AutomixSettings::orderName (int o)
{
    static const char* n[] = { "En el orden en que se añadieron", "Aleatorio", "Aleatorio inteligente (tono y BPM compatibles)",
                               "Título (A-Z)", "Artista (A-Z)", "BPM de menor a mayor (sube la energía)", "BPM de mayor a menor",
                               "Armónico (rueda Camelot)", "Las añadidas a la biblioteca más recientemente", "Las más cortas primero",
                               "Mejor valoradas primero", "Las más sonadas primero", "Las menos sonadas primero" };
    return T (n[juce::jlimit (0, (int) OrderCount - 1, o)]);
}

static double medianOf (std::vector<double> v) { if (v.empty()) return 0; std::sort (v.begin(), v.end()); return v[v.size() / 2]; }
double LearnedStyle::medianDuration() const { std::vector<double> v; for (auto& m : mixes) v.push_back (m.duration); return medianOf (v); }
double LearnedStyle::medianStart() const { std::vector<double> v; for (auto& m : mixes) v.push_back (m.startBeforeEnd); return medianOf (v); }
bool LearnedStyle::usesBassCut() const { int n = 0; for (auto& m : mixes) n += m.bassCut ? 1 : 0; return n * 2 > (int) mixes.size(); }
void LearnedStyle::load()
{
    mixes.clear();
    const auto parsed = juce::JSON::parse (Library::dataDirectory().getChildFile ("estilo.json"));   // vivo mientras se recorre
    if (auto* a = parsed.getArray())
        for (auto& v : *a) mixes.push_back ({ (double) v["d"], (double) v["s"], (bool) v["b"] });
}
void LearnedStyle::save() const
{
    juce::Array<juce::var> arr;
    for (auto& m : mixes) { auto* o = new juce::DynamicObject(); o->setProperty ("d", m.duration); o->setProperty ("s", m.startBeforeEnd); o->setProperty ("b", m.bassCut); arr.add (juce::var (o)); }
    Library::dataDirectory().getChildFile ("estilo.json").replaceWithText (juce::JSON::toString (arr));
}

juce::String AutomixSettings::styleName (int s)
{
    static const char* n[] = { "Fundido sincronizado (iguala tempo y golpes)", "Fundido sin sincronizar", "Fundido con cambio de graves (estilo DJ)",
                               "Salida con eco", "Corte seco al final", "Como mezclas tú (aprendido de tus mezclas a mano)" };
    return T (n[juce::jlimit (0, (int) StyleCount - 1, s)]);
}

// ------------------------------------------------------------------------------------------------
static bool compatibleKeys (int a, int b)
{
    if (a < 0 || b < 0) return true;
    if (a == b) return true;
    const auto ca = keyCamelot (a), cb = keyCamelot (b);
    const int na = ca.getIntValue(), nb = cb.getIntValue();
    if (ca.getLastCharacter() == cb.getLastCharacter()) return std::abs (na - nb) == 1 || std::abs (na - nb) == 11;
    return na == nb;
}

static bool compatibleBpm (double a, double b)
{
    if (a <= 0 || b <= 0) return true;
    for (double k : { 0.5, 1.0, 2.0 }) if (std::abs (b * k / a - 1.0) <= 0.06) return true;
    return false;
}

/** Grabaciones propias (REC): no entran solas en el automix al añadir carpetas/listas ni al rellenar. */
static bool isOwnRecording (const juce::String& path)
{
    // con «/» (Linux) y con «\» (Windows): en Windows las grabaciones se colaban en el automix
    const auto p = path.replaceCharacter ('\\', '/');
    const auto rf = recordingsFolder().getFullPathName().replaceCharacter ('\\', '/') + "/";
    return p.contains ("/TornaDJ Grabaciones/") || p.contains ("/TornaDJ Recordings/") || p.startsWithIgnoreCase (rf);
}

void AutomixQueue::add (const juce::StringArray& paths, int insertAt)
{
    std::vector<Item> fresh;
    for (const auto& p : paths)
    {
        if (! juce::File (p).existsAsFile()) continue;
        if (paths.size() > 1 && isOwnRecording (p)) continue;   // una sola, añadida a propósito, sí
        Item it;
        if (! library.lookup (juce::File (p), it.e))
        {
            bool found = false;
            for (const auto& e : library.allEntries()) if (e.path == p) { it.e = e; found = true; break; }
            if (! found) { it.e.path = p; it.e.title = juce::File (p).getFileNameWithoutExtension(); }
        }
        fresh.push_back (it);
    }
    if (insertAt < 0 || insertAt > (int) items.size()) insertAt = (int) items.size();
    if (current >= insertAt) current += (int) fresh.size();
    items.insert (items.begin() + insertAt, fresh.begin(), fresh.end());
    describeUnknown();
    changed();
}

void AutomixQueue::remove (std::vector<int> rows)
{
    std::sort (rows.rbegin(), rows.rend());
    for (int r : rows)
    {
        if (r < 0 || r >= (int) items.size()) continue;
        items.erase (items.begin() + r);
        if (current == r) current = -1;
        else if (current > r) --current;
    }
    changed();
}

void AutomixQueue::move (int from, int to)
{
    if (from < 0 || from >= (int) items.size()) return;
    to = juce::jlimit (0, (int) items.size(), to);
    auto it = items[(size_t) from];
    const bool wasCurrent = current == from;
    items.erase (items.begin() + from);
    if (to > from) --to;
    if (! wasCurrent && current > from) --current;
    if (! wasCurrent && current >= to && current >= 0) ++current;
    items.insert (items.begin() + to, it);
    if (wasCurrent) current = to;
    changed();
}

void AutomixQueue::clearPlayed()
{
    // solo se quitan las que sonaron enteras (o se mezclaron): nunca una que se quedó a medias
    std::vector<int> rows;
    for (int i = 0; i < (int) items.size(); ++i) if (items[(size_t) i].played && items[(size_t) i].finished && i != current) rows.push_back (i);
    remove (rows);
}

void AutomixQueue::replaceWith (const juce::StringArray& paths)
{
    items.clear(); current = -1;
    add (paths);
    applyOrder();
}

juce::String AutomixSettings::genreKey (const juce::String& genre)
{
    // «Reggaetón», «reguetón», «Reggaeton» → «regueton»; «Salsa Romántica» → «salsa»
    auto g = genre.toLowerCase().trim();
    juce::String out;
    const juce::String from = juce::String::fromUTF8 ("áàäâéèëêíìïîóòöôúùüûñ"), to = "aaaaeeeeiiiioooouuuun";
    for (auto ch : g) { const int k = from.indexOfChar (ch); out += k >= 0 ? to[k] : ch; }
    out = out.replace ("reggaeton", "regueton").replace ("reggeaton", "regueton").replace ("reggaetón", "regueton");
    for (auto* base : { "salsa", "merengue", "bachata", "vallenato", "cumbia", "regueton", "champeta", "rock", "pop", "balada", "house", "techno", "electr", "hip hop", "rap" })
        if (out.contains (base)) return base;
    return out.isEmpty() ? juce::String ("sin genero") : out.upToFirstOccurrenceOf ("/", false, false).upToFirstOccurrenceOf (",", false, false).trim();
}

static void applyTandas (std::vector<AutomixQueue::Item>& pending, const AutomixSettings& s)
{
    // reparte lo pendiente en bloques de N canciones del mismo género, alternando géneros en el orden pedido
    std::vector<juce::String> order;
    for (auto g : juce::StringArray::fromTokens (s.tandaGenres, ",;", ""))
        if (g.trim().isNotEmpty()) order.push_back (AutomixSettings::genreKey (g));
    std::map<juce::String, std::vector<AutomixQueue::Item>> buckets;
    std::vector<juce::String> seen;
    for (auto& it : pending)
    {
        const auto k = AutomixSettings::genreKey (it.e.genre);
        if (buckets.find (k) == buckets.end()) seen.push_back (k);
        buckets[k].push_back (it);
    }
    for (auto& k : seen) if (std::find (order.begin(), order.end(), k) == order.end()) order.push_back (k);
    std::vector<AutomixQueue::Item> out;
    const int n = juce::jmax (1, s.tandaSize);
    bool any = true;
    while (any)
    {
        any = false;
        for (auto& k : order)
        {
            auto it = buckets.find (k);
            if (it == buckets.end() || it->second.empty()) continue;
            for (int i = 0; i < n && ! it->second.empty(); ++i) { out.push_back (it->second.front()); it->second.erase (it->second.begin()); }
            any = true;
        }
    }
    pending = out;
}

void AutomixQueue::applyOrder()
{
    // lo ya sonado y lo que suena se queda arriba; se ordena solo lo pendiente
    std::vector<Item> done, pending;
    for (int i = 0; i < (int) items.size(); ++i) (items[(size_t) i].played || i == current ? done : pending).push_back (items[(size_t) i]);
    const int cur = current >= 0 ? (int) done.size() - 1 : -1;
    std::mt19937 rng ((unsigned) juce::Time::getMillisecondCounter());
    auto byStr = [] (auto f) { return [f] (const Item& a, const Item& b) { return f (a).compareNatural (f (b)) < 0; }; };
    switch (settings.order)
    {
        case AutomixSettings::Shuffle:
        {
            std::shuffle (pending.begin(), pending.end(), rng);
            if (settings.avoidSameArtist)
                for (size_t i = 1; i < pending.size(); ++i)
                    if (pending[i].e.artist.isNotEmpty() && pending[i].e.artist == pending[i - 1].e.artist)
                        for (size_t j = i + 1; j < pending.size(); ++j)
                            if (pending[j].e.artist != pending[i - 1].e.artist) { std::swap (pending[i], pending[j]); break; }
            break;
        }
        case AutomixSettings::SmartShuffle:
        {
            std::shuffle (pending.begin(), pending.end(), rng);
            std::vector<Item> out;
            LibEntry last = done.empty() ? LibEntry() : done.back().e;
            if (done.empty()) last.analysis.key = -1;
            while (! pending.empty())
            {
                size_t best = 0; int bestScore = -1;
                for (size_t i = 0; i < pending.size(); ++i)
                {
                    const auto& e = pending[i].e;
                    int s = (compatibleKeys (last.analysis.key, e.analysis.key) ? 2 : 0) + (compatibleBpm (last.analysis.bpm, e.analysis.bpm) ? 2 : 0);
                    if (settings.avoidSameArtist && e.artist.isNotEmpty() && e.artist == last.artist) s -= 3;
                    if (s > bestScore) { bestScore = s; best = i; }
                    if (s >= 4) break;
                }
                last = pending[best].e;
                out.push_back (pending[best]);
                pending.erase (pending.begin() + (long) best);
            }
            pending = out;
            break;
        }
        case AutomixSettings::TitleAZ:  std::stable_sort (pending.begin(), pending.end(), byStr ([] (const Item& i) { return i.e.title; })); break;
        case AutomixSettings::ArtistAZ: std::stable_sort (pending.begin(), pending.end(), byStr ([] (const Item& i) { return i.e.artist + " " + i.e.title; })); break;
        case AutomixSettings::BpmUp:    std::stable_sort (pending.begin(), pending.end(), [] (const Item& a, const Item& b) { return a.e.analysis.bpm < b.e.analysis.bpm; }); break;
        case AutomixSettings::BpmDown:  std::stable_sort (pending.begin(), pending.end(), [] (const Item& a, const Item& b) { return a.e.analysis.bpm > b.e.analysis.bpm; }); break;
        case AutomixSettings::Harmonic:
            std::stable_sort (pending.begin(), pending.end(), [] (const Item& a, const Item& b)
            {
                auto k = [] (int key) { if (key < 0) return 999; const auto c = keyCamelot (key); return c.getIntValue() * 2 + (c.endsWith ("B") ? 1 : 0); };
                return k (a.e.analysis.key) < k (b.e.analysis.key);
            });
            break;
        case AutomixSettings::NewestFirst: std::stable_sort (pending.begin(), pending.end(), [] (const Item& a, const Item& b) { return a.e.added > b.e.added; }); break;
        case AutomixSettings::ShortFirst:  std::stable_sort (pending.begin(), pending.end(), [] (const Item& a, const Item& b) { return a.e.duration < b.e.duration; }); break;
        case AutomixSettings::BestRated:   std::stable_sort (pending.begin(), pending.end(), [] (const Item& a, const Item& b) { return a.e.rating > b.e.rating; }); break;
        case AutomixSettings::MostPlayed:  std::stable_sort (pending.begin(), pending.end(), [] (const Item& a, const Item& b) { return a.e.playCount > b.e.playCount; }); break;
        case AutomixSettings::LeastPlayed: std::stable_sort (pending.begin(), pending.end(), [] (const Item& a, const Item& b) { return a.e.playCount < b.e.playCount; }); break;
        default: break;
    }
    if (settings.tandas) applyTandas (pending, settings);
    items = done;
    items.insert (items.end(), pending.begin(), pending.end());
    current = cur;
    changed();
}

int AutomixQueue::nextIndex() const
{
    // la siguiente es SIEMPRE la primera sin sonar de arriba abajo: lo que ves en la cola es lo que suena.
    // (Antes se buscaba solo por debajo de la actual y una canción subida por encima se saltaba.)
    for (int i = 0; i < (int) items.size(); ++i) if (! items[(size_t) i].played && i != current) return i;
    return -1;
}

void AutomixQueue::markPlaying (const juce::File& f)
{
    int found = -1;
    const int n = nextIndex();
    if (n >= 0 && items[(size_t) n].e.path == f.getFullPathName()) found = n;
    for (int i = 0; found < 0 && i < (int) items.size(); ++i)
        if (! items[(size_t) i].played && items[(size_t) i].e.path == f.getFullPathName()) found = i;
    if (found < 0) return;
    // la que sonaba hasta ahora ya terminó (se mezcló con esta)
    if (current >= 0 && current < (int) items.size() && current != found) items[(size_t) current].finished = true;
    items[(size_t) found].played = true;
    current = found;
    if (settings.removePlayed) { clearPlayed(); return; }
    changed();
}

double AutomixQueue::remainingSeconds() const
{
    double s = 0;
    for (int i = 0; i < (int) items.size(); ++i) if (! items[(size_t) i].played) s += items[(size_t) i].e.duration;
    return s;
}

AutomixQueue::Stats AutomixQueue::stats (double nowLeft) const
{
    Stats s;
    for (int i = 0; i < (int) items.size(); ++i)
    {
        if (i == current) continue;
        if (items[(size_t) i].played) ++s.played;
        else if (isDamaged (i)) ++s.damaged;   // se saltarán: no cuentan como «quedan»
        else { ++s.pending; s.seconds += items[(size_t) i].e.duration; }
    }
    if (current >= 0) ++s.played;
    // cada mezcla solapa dos canciones unos segundos: se descuentan (con la duración elegida o ~6 s)
    const double overlap = settings.mixSeconds > 0 ? settings.mixSeconds : 6.0;
    s.seconds = juce::jmax (0.0, s.seconds - s.pending * overlap) + juce::jmax (0.0, nowLeft);
    s.endsAt = juce::Time::getCurrentTime() + juce::RelativeTime::seconds (s.seconds);
    return s;
}

void AutomixQueue::describeUnknown()
{
    // lo que la biblioteca aún no conoce se describe en segundo plano (etiquetas y duración)
    juce::StringArray unknown;
    for (const auto& it : items) { LibEntry e; if (! library.lookup (juce::File (it.e.path), e)) unknown.add (it.e.path); }
    if (unknown.isEmpty()) return;
    auto* lib = &library;
    launchBackground ([lib, unknown]
    {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        for (const auto& p : unknown) lib->describe (juce::File (p), formats);
    });
}

bool AutomixQueue::refreshFromLibrary()
{
    bool any = false;
    for (auto& it : items)
    {
        if (it.e.analyzed && it.e.duration > 0) continue;
        LibEntry e;
        if (library.lookup (juce::File (it.e.path), e) && (e.analyzed != it.e.analyzed || e.duration != it.e.duration || e.title != it.e.title))
        { it.e = e; any = true; }
    }
    return any;
}

juce::StringArray AutomixQueue::paths() const
{
    juce::StringArray out;
    for (const auto& i : items) out.add (i.e.path);
    return out;
}

void AutomixQueue::refill()
{
    if (settings.whenDone == AutomixSettings::Repeat)
    {
        for (auto& i : items) i.played = i.finished = false;
        current = -1;
        if (settings.order == AutomixSettings::Shuffle || settings.order == AutomixSettings::SmartShuffle) applyOrder();
        else changed();
        return;
    }
    if (settings.whenDone == AutomixSettings::Backup && settings.backupList.isNotEmpty())
    {
        // lista de respaldo: 15 canciones al azar de esa lista (que no estén en la cola ni sean explícitas a esta hora)
        juce::StringArray pool;
        for (const auto& p : library.playlists()) if (p.name == settings.backupList) pool = p.paths;
        std::set<juce::String> inQueue;
        for (const auto& i : items) if (! i.played) inQueue.insert (i.e.path);
        std::mt19937 rng ((unsigned) juce::Time::getMillisecondCounter());
        std::vector<juce::String> v (pool.begin(), pool.end());
        std::shuffle (v.begin(), v.end(), rng);
        juce::StringArray picks;
        for (const auto& p : v)
        {
            if (picks.size() >= 15) break;
            if (inQueue.count (p) || ! juce::File (p).existsAsFile()) continue;
            LibEntry e;
            if (library.lookupFast (p, e) && settings.explicitBlockedNow() && AutomixSettings::isExplicit (e)) continue;
            picks.add (p);
        }
        if (! picks.isEmpty()) { add (picks); return; }
    }
    if (settings.whenDone != AutomixSettings::Similar && settings.whenDone != AutomixSettings::Backup) return;
    addSimilar (10);
}

int AutomixQueue::addSimilar (int count)
{
    // canciones parecidas a la última, de toda la biblioteca, que no estén ya en la cola (ni dañadas)
    LibEntry last = current >= 0 && current < (int) items.size() ? items[(size_t) current].e : (items.empty() ? LibEntry() : items.back().e);
    std::set<juce::String> inQueue;
    for (const auto& i : items) inQueue.insert (i.e.path);
    auto all = library.allEntries();
    std::mt19937 rng ((unsigned) juce::Time::getMillisecondCounter());
    std::shuffle (all.begin(), all.end(), rng);
    juce::StringArray picks;
    for (int pass = 0; pass < 2 && picks.size() < count; ++pass)
        for (const auto& e : all)
        {
            if (picks.size() >= count) break;
            if (inQueue.count (e.path) || picks.contains (e.path) || ! juce::File (e.path).existsAsFile()) continue;
            if (e.health >= 2 && ! e.healthOk) continue;
            if (pass == 0 && ! (compatibleBpm (last.analysis.bpm, e.analysis.bpm) && compatibleKeys (last.analysis.key, e.analysis.key))) continue;
            if (isOwnRecording (e.path)) continue;
            if (settings.explicitBlockedNow() && AutomixSettings::isExplicit (e)) continue;
            picks.add (e.path);
        }
    add (picks);
    return picks.size();
}

bool AutomixQueue::isDamaged (int i) const
{
    if (i < 0 || i >= (int) items.size()) return false;
    LibEntry le;
    if (! library.lookupFast (items[(size_t) i].e.path, le)) le = items[(size_t) i].e;
    if (settings.explicitBlockedNow() && AutomixSettings::isExplicit (le)) return true;   // horario familiar
    return settings.skipDamaged && le.health >= 2 && ! le.healthOk;
}

void AutomixQueue::saveNow() const
{
    syncSave = true;
    save();
    syncSave = false;
}

void AutomixQueue::save() const
{
    auto* root = new juce::DynamicObject();
    juce::Array<juce::var> arr;
    for (const auto& i : items)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("p", i.e.path);
        if (i.finished) o->setProperty ("played", true);
        arr.add (juce::var (o));
    }
    root->setProperty ("items", arr);
    root->setProperty ("current", current);
    root->setProperty ("settings", settingsVar());
    // el texto se arma aquí (rápido); escribir el archivo, en otro hilo (con 900 canciones y un disco lento tardaba)
    auto text = std::make_shared<juce::String> (juce::JSON::toString (juce::var (root)));
    if (syncSave) { Library::dataDirectory().getChildFile ("automix.json").replaceWithText (*text); return; }
    static std::atomic<int> generation { 0 };
    const int gen = ++generation;
    juce::Thread::launch ([text, gen]
    {
        static juce::CriticalSection writeLock;
        const juce::ScopedLock sl (writeLock);
        if (gen != generation.load()) return;   // ya hay uno más nuevo esperando
        Library::dataDirectory().getChildFile ("automix.json").replaceWithText (*text);
    });
}

juce::var AutomixQueue::settingsVar() const
{
    auto* s = new juce::DynamicObject();
    s->setProperty ("order", settings.order); s->setProperty ("removePlayed", settings.removePlayed);
    s->setProperty ("whenDone", settings.whenDone); s->setProperty ("mixSeconds", settings.mixSeconds);
    s->setProperty ("style", settings.style); s->setProperty ("skipSilence", settings.skipSilence);
    s->setProperty ("letFinish", settings.letFinish);
    s->setProperty ("skipDamaged", settings.skipDamaged);
    s->setProperty ("explicitFilter", settings.explicitFilter); s->setProperty ("explicitFrom", settings.explicitFrom); s->setProperty ("explicitTo", settings.explicitTo);
    s->setProperty ("backupList", settings.backupList);
    s->setProperty ("warnSongs", settings.warnSongs); s->setProperty ("warnMinutes", settings.warnMinutes);
    s->setProperty ("tempoGlide", settings.tempoGlide); s->setProperty ("avoidSameArtist", settings.avoidSameArtist);
    s->setProperty ("preAnalyze", settings.preAnalyze);
    s->setProperty ("phraseMix", settings.phraseMix);
    s->setProperty ("mixBars", settings.mixBars);
    s->setProperty ("tandas", settings.tandas); s->setProperty ("tandaSize", settings.tandaSize); s->setProperty ("tandaGenres", settings.tandaGenres);
    return juce::var (s);
}

void AutomixQueue::setSettingsVar (const juce::var& s)
{
    if (! s.isObject()) return;
    settings.order = (int) s["order"]; settings.removePlayed = (bool) s["removePlayed"];
    settings.whenDone = (int) s["whenDone"]; settings.mixSeconds = (double) s["mixSeconds"];
    settings.style = (int) s["style"]; settings.skipSilence = (bool) s["skipSilence"];
    settings.letFinish = (bool) s["letFinish"];
    if (s.hasProperty ("warnSongs")) settings.warnSongs = (int) s["warnSongs"];
    if (s.hasProperty ("skipDamaged")) settings.skipDamaged = (bool) s["skipDamaged"];
    settings.explicitFilter = (bool) s["explicitFilter"];
    if (s.hasProperty ("explicitFrom")) { settings.explicitFrom = (int) s["explicitFrom"]; settings.explicitTo = (int) s["explicitTo"]; }
    settings.backupList = s["backupList"].toString();
    if (s.hasProperty ("warnMinutes")) settings.warnMinutes = (int) s["warnMinutes"];
    settings.tempoGlide = (bool) s["tempoGlide"]; settings.avoidSameArtist = (bool) s["avoidSameArtist"];
    settings.preAnalyze = (bool) s["preAnalyze"];
    settings.phraseMix = s.hasProperty ("phraseMix") ? (bool) s["phraseMix"] : true;
    settings.mixBars = (int) s["mixBars"];
    settings.tandas = (bool) s["tandas"];
    settings.tandaSize = s.hasProperty ("tandaSize") ? (int) s["tandaSize"] : 3;
    settings.tandaGenres = s["tandaGenres"].toString();
}

void AutomixQueue::load()
{
    const auto j = juce::JSON::parse (Library::dataDirectory().getChildFile ("automix.json"));
    setSettingsVar (j["settings"]);
    juce::StringArray paths; std::vector<bool> played;
    if (auto* a = j["items"].getArray())
        for (const auto& v : *a) { paths.add (v["p"].toString()); played.push_back ((bool) v["played"]); }
    items.clear();
    for (int i = 0; i < paths.size(); ++i)
    {
        if (! juce::File (paths[i]).existsAsFile()) continue;
        Item it;
        if (! library.lookup (juce::File (paths[i]), it.e)) { it.e.path = paths[i]; it.e.title = juce::File (paths[i]).getFileNameWithoutExtension(); }
        it.played = it.finished = played[(size_t) i];
        items.push_back (it);
    }
    current = -1;   // al abrir el programa nada está sonando
    describeUnknown();
}

// ================================================================================================
AutomixPanel::AutomixPanel (AppContext& c, AutomixQueue& q) : ctx (c), queue (q)
{
    list.setRowHeight (34);
    list.setMultipleSelectionEnabled (true);
    list.setColour (juce::ListBox::backgroundColourId, colours::well);
    list.setOutlineThickness (0);
    addAndMakeVisible (list);
    power.setClickingTogglesState (false);
    setAccent (power, colours::loop);
    power.setTooltip (T ("Encender o apagar el automix: mezcla solo la cola, de principio a fin   ·   Ctrl+M"));
    power.onClick = [this] { if (onToggle) onToggle (! isOn); };
    skip.setTooltip (T ("Saltar a la siguiente canción: mezcla corta (3 s) hacia la siguiente de la cola  ·  atajo: Ctrl+N"));
    skip.onClick = [this] { if (onSkip) onSkip(); };
    gear.setTooltip (T ("Orden, duración y tipo de mezcla, qué hacer al terminar…"));
    gear.onClick = [this] { settingsMenu(); };
    for (auto* b : { &power, &skip, &gear }) addAndMakeVisible (*b);
    // duración de la mezcla en vivo: 0 = automática; 1..60 s
    mixLen.setSliderStyle (juce::Slider::LinearHorizontal);
    mixLen.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    mixLen.setRange (0.0, 60.0, 1.0);
    mixLen.setSliderSnapsToMousePosition (false);   // un clic en la barra no la hace saltar (solo arrastrando)
    mixLen.setScrollWheelEnabled (false);   // la rueda al desplazar la cola lo movía sin querer (mezclas de 31 s)
    mixLen.setValue (queue.settings.mixSeconds, juce::dontSendNotification);
    mixLen.setTooltip (T ("Duración de la próxima mezcla. Del todo a la izquierda: automática (16 tiempos). Se aplica a la siguiente transición."));
    mixLen.onValueChange = [this]
    {
        queue.settings.mixSeconds = mixLen.getValue();
        queue.settings.mixBars = 0;
        updateMixLenText();
        queue.save();
    };
    setAccent (mixLen, colours::loop);
    addAndMakeVisible (mixLen);
    mixLenLabel.setFont (uiFont (11.5f));
    mixLenLabel.setColour (juce::Label::textColourId, colours::text);
    addAndMakeVisible (mixLenLabel);
    updateMixLenText();
    queue.onChange = [this] { list.updateContent(); repaint(); };
}

void AutomixPanel::updateMixLenText()
{
    const auto& s = queue.settings;
    mixLenLabel.setText (T ("Mezcla: ") + (s.mixBars > 0 ? juce::String (s.mixBars) + T (" compases")
                                           : (s.mixSeconds > 0 ? juce::String ((int) s.mixSeconds) + " s" : T ("automática")))
                         + (s.tandas ? T ("  ·  tandas de ") + juce::String (s.tandaSize) : juce::String()), juce::dontSendNotification);
    if (! mixLen.isMouseButtonDown()) mixLen.setValue (s.mixBars > 0 ? 0.0 : s.mixSeconds, juce::dontSendNotification);
}

void AutomixPanel::refresh (bool on, const juce::String& status)
{
    if (++refreshCount % 10 == 0 && queue.refreshFromLibrary()) { list.updateContent(); repaint(); }
    isOn = on;
    power.setToggleState (on, juce::dontSendNotification);
    const auto t = on ? T ("■ AUTOMIX") : T ("▶ AUTOMIX");
    if (power.getButtonText() != t) power.setButtonText (t);
    if (status != statusText) { statusText = status; repaint(); }
    list.repaint();
}

void AutomixPanel::paint (juce::Graphics& g)
{
    g.fillAll (colours::panel);
    auto r = getLocalBounds().reduced (8).withTrimmedTop (62);
    g.setColour (colours::dim);
    g.setFont (uiFont (11.5f));
    // siempre a la vista: cuántas quedan, cuánto tiempo y a qué hora se acaba
    const auto st = queue.stats (isOn ? nowLeft : 0.0);
    const int hrs = (int) (st.seconds / 3600), mins = (int) std::fmod (st.seconds / 60.0, 60.0);
    juce::String counter;
    counter << T ("Quedan ") << st.pending << (st.pending == 1 ? T (" canción · ") : T (" canciones · "))
            << (hrs > 0 ? juce::String (hrs) + " h " : juce::String()) << mins << " min";
    if (isOn && st.seconds > 0) counter << T (" · termina hacia las ") << clockText (st.endsAt);
    if (st.played > 0) counter << T (" · sonaron ") << st.played;
    if (st.damaged > 0) counter << T (" · ") << st.damaged << (st.damaged == 1 ? T (" dañada se saltará") : T (" dañadas se saltarán"));
    const bool low = isOn && (st.pending <= queue.settings.warnSongs || st.seconds <= queue.settings.warnMinutes * 60.0);
    g.setColour (low ? colours::cue : colours::text);
    g.setFont (uiFont (12.0f, true));
    g.drawText (counter, r.removeFromTop (16), juce::Justification::centredLeft, true);
    g.setColour (colours::dim);
    g.setFont (uiFont (11.5f));
    if (statusText.isNotEmpty()) g.drawText (statusText, r.removeFromTop (16), juce::Justification::centredLeft, true);
    if (queue.items.empty())
    {
        g.setColour (colours::dim.withAlpha (0.8f));
        g.setFont (uiFont (13.0f));
        g.drawFittedText (T ("Arrastra aquí canciones, una lista o una carpeta desde la biblioteca.\n\n"
                             "También: clic derecho en una lista › «Automix con esta lista».\n\n"
                             "Luego pulsa ▶ AUTOMIX: TornaDJ mezcla solo esta cola, con transiciones de DJ."),
                          list.getBounds().reduced (16), juce::Justification::centred, 8);
    }
}

void AutomixPanel::resized()
{
    auto r = getLocalBounds().reduced (8);
    auto top = r.removeFromTop (30);
    power.setBounds (top.removeFromLeft (juce::jmin (130, top.getWidth() / 3)));
    top.removeFromLeft (6);
    gear.setBounds (top.removeFromRight (juce::jmin (100, top.getWidth() / 2)));
    top.removeFromRight (6);
    skip.setBounds (top);
    r.removeFromTop (4);
    auto ml = r.removeFromTop (22);
    mixLenLabel.setBounds (ml.removeFromLeft (juce::jmin (190, ml.getWidth() / 2)));
    mixLen.setBounds (ml);
    r.removeFromTop (40);   // contador de la cola y estado
    list.setBounds (r);
}

void AutomixPanel::paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected)
{
    if (row < 0 || row >= (int) queue.items.size()) return;
    const auto& it = queue.items[(size_t) row];
    const bool cur = row == queue.current;
    const bool next = row == queue.nextIndex();
    g.fillAll (selected ? colours::panel2 : (row % 2 ? colours::well : colours::well.brighter (0.03f)));
    if (cur) { g.setColour (colours::loop.withAlpha (0.18f)); g.fillRect (0, 0, w, h); g.setColour (colours::loop); g.fillRect (0, 0, 3, h); }
    else if (next) { g.setColour (colours::cue); g.fillRect (0, 0, 3, h); }
    const float a = it.played && ! cur ? 0.45f : 1.0f;
    g.setColour (colours::dim.withAlpha (a));
    g.setFont (uiFont (11.0f));
    g.drawText (cur ? T ("▶") : (it.played ? T ("✓") : juce::String (row + 1)), 6, 0, 24, h, juce::Justification::centred);
    auto right = juce::Rectangle<int> (w - 104, 0, 100, h);
    g.drawText (it.e.duration > 0 ? formatTime (it.e.duration, false) : juce::String(), right.removeFromRight (40), juce::Justification::centredRight);
    g.drawText (it.e.analysis.key >= 0 ? keyCamelot (it.e.analysis.key) : juce::String(), right.removeFromRight (26), juce::Justification::centred);
    g.drawText (it.e.analysis.bpm > 0 ? juce::String ((int) std::lround (it.e.analysis.bpm)) : juce::String(), right, juce::Justification::centredRight);
    const int marks = ctx.marks.get (it.e.path);
    const int bw = ((marks & MediaMarks::Lyrics) ? 44 : 0) + ((marks & MediaMarks::HqStems) ? 24 : 0);
    if (marks != 0) MediaMarks::drawBadges (g, marks, juce::Rectangle<int> (w - 108 - bw, 2, bw, h / 2));
    g.setColour (MediaMarks::colourFor (marks, colours::text).withAlpha (a));
    g.setFont (uiFont (13.0f, cur));
    const auto title = it.e.title.isNotEmpty() ? it.e.title : juce::File (it.e.path).getFileNameWithoutExtension();
    g.drawText (title, 34, 2, w - 144 - bw, h / 2, juce::Justification::bottomLeft, true);
    g.setColour (colours::dim.withAlpha (a));
    g.setFont (uiFont (11.0f));
    g.drawText (it.e.artist, 34, h / 2 + 1, w - 144, h / 2 - 3, juce::Justification::topLeft, true);
}

void AutomixPanel::listBoxItemDoubleClicked (int row, const juce::MouseEvent&) { if (onPlayNow) onPlayNow (row); }

void AutomixPanel::playNext (int row)
{
    // doble clic: que esta sea la siguiente
    if (row < 0 || row >= (int) queue.items.size()) return;
    queue.items[(size_t) row].played = queue.items[(size_t) row].finished = false;
    const int next = queue.nextIndex();
    if (next >= 0 && next != row) queue.move (row, next);   // justo delante de la que iba a sonar
    else queue.changed();
    ctx.notify (T ("Sonará a continuación"));
}

void AutomixPanel::listBoxItemClicked (int row, const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu()) { if (! list.isRowSelected (row)) list.selectRow (row); rowMenu (row); }
}

void AutomixPanel::deleteKeyPressed (int)
{
    std::vector<int> rows;
    const auto sel = list.getSelectedRows();
    for (int i = 0; i < sel.size(); ++i) rows.push_back (sel[i]);
    queue.remove (rows);
    list.deselectAllRows();
}

juce::var AutomixPanel::getDragSourceDescription (const juce::SparseSet<int>& rows)
{
    if (rows.isEmpty()) return {};
    // con rutas: así las canciones de la cola también se pueden arrastrar a un plato o a una lista
    juce::StringArray paths;
    for (int i = 0; i < rows.size(); ++i)
        if (rows[i] >= 0 && rows[i] < (int) queue.items.size()) paths.add (queue.items[(size_t) rows[i]].e.path);
    return "tracks:" + paths.joinIntoString ("\n");
}

bool AutomixPanel::isInterestedInDragSource (const SourceDetails& d)
{
    const auto s = d.description.toString();
    return s.startsWith ("tracks:") || s.startsWith ("amq:") || s.startsWith ("folder:") || s.startsWith ("list:");
}

int AutomixPanel::rowAt (juce::Point<int> p) const
{
    const auto lp = list.getLocalPoint (this, p);
    const int row = list.getRowContainingPosition (lp.x, lp.y);
    if (row < 0) return (int) queue.items.size();
    // mitad inferior de la fila: se inserta debajo
    const auto rr = list.getRowPosition (row, true);
    return lp.y > rr.getCentreY() ? row + 1 : row;
}

void AutomixPanel::itemDragMove (const SourceDetails& d)
{
    dropRow = rowAt (d.localPosition);
    repaint();
}

void AutomixPanel::paintOverChildren (juce::Graphics& g)
{
    if (dropRow < 0) return;
    int y;
    if (queue.items.empty()) y = list.getY() + 4;
    else if (dropRow >= (int) queue.items.size()) y = list.getY() + list.getRowPosition ((int) queue.items.size() - 1, true).getBottom();
    else y = list.getY() + list.getRowPosition (dropRow, true).getY();
    g.setColour (colours::cue);
    g.fillRect (list.getX(), juce::jlimit (list.getY(), list.getBottom() - 2, y - 1), list.getWidth(), 3);
}

void AutomixPanel::itemDropped (const SourceDetails& d)
{
    const auto s = d.description.toString();
    const int at = rowAt (d.localPosition);
    dropRow = -1;
    auto* src = d.sourceComponent.get();
    if (src != nullptr && (src == &list || list.isParentOf (src)))
    {
        // reordenar dentro de la cola (una o varias filas)
        const auto sel = list.getSelectedRows();
        std::vector<int> rows;
        for (int i = 0; i < sel.size(); ++i) rows.push_back (sel[i]);
        std::sort (rows.begin(), rows.end());
        int target = at;
        for (size_t k = 0; k < rows.size(); ++k)
        {
            const int from = rows[k];
            const int placed = target > from ? target - 1 : target;
            queue.move (from, target);
            // dónde quedan las demás filas seleccionadas tras quitar «from» e insertarla en «placed»
            for (size_t j = k + 1; j < rows.size(); ++j)
            {
                int r = rows[j] - (from < rows[j] ? 1 : 0);
                rows[j] = r + (placed <= r ? 1 : 0);
            }
            target = placed + 1;   // las siguientes van detrás, en el mismo orden
        }
        list.deselectAllRows();
        repaint();
        return;
    }
    juce::StringArray paths;
    if (s.startsWith ("tracks:")) paths = juce::StringArray::fromLines (s.fromFirstOccurrenceOf ("tracks:", false, false));
    else if (s.startsWith ("list:")) paths = ctx.library.playlistPaths (s.fromFirstOccurrenceOf ("list:", false, false));
    else if (s.startsWith ("folder:"))
    {
        for (const auto& f : juce::RangedDirectoryIterator (juce::File (s.fromFirstOccurrenceOf ("folder:", false, false)), true, "*", juce::File::findFiles))
            if (isSupportedAudioFile (f.getFile())) paths.add (f.getFile().getFullPathName());
        paths.sortNatural();
    }
    paths.removeEmptyStrings();
    if (paths.isEmpty()) return;
    queue.add (paths, at);
    ctx.notify (juce::String (paths.size()) + T (" canción(es) en la cola de automix"));
}

void AutomixPanel::rowMenu (int row)
{
    std::vector<int> rows;
    const auto sel = list.getSelectedRows();
    for (int i = 0; i < sel.size(); ++i) rows.push_back (sel[i]);
    juce::PopupMenu m;
    m.addItem (T ("Sonar ahora   (doble clic)"), [this, row] { if (onPlayNow) onPlayNow (row); });
    m.addItem (T ("Que suene a continuación"), [this, row] { playNext (row); });
    m.addItem (T ("Cargar en el plato A"), [this, row] { if (row < (int) queue.items.size()) ctx.loadFile (0, juce::File (queue.items[(size_t) row].e.path)); });
    m.addItem (T ("Cargar en el plato B"), [this, row] { if (row < (int) queue.items.size()) ctx.loadFile (1, juce::File (queue.items[(size_t) row].e.path)); });
    if (row < (int) queue.items.size())
    {
        const auto path = queue.items[(size_t) row].e.path;
        m.addItem (T ("Ver en la biblioteca (su salud, etiquetas…)"), ctx.revealInLibrary != nullptr, false, [this, path] { ctx.revealInLibrary (path); });
        if (ctx.showHealthOf) m.addItem (T ("Ver el informe de salud de esta canción"), [this, path] { ctx.showHealthOf (path); });
    }
    {
        juce::StringArray paths; for (int r : rows) if (r < (int) queue.items.size()) paths.add (queue.items[(size_t) r].e.path);
        m.addItem (paths.size() > 1 ? T ("Buscar la letra de las ") + juce::String (paths.size()) + T (" en Internet") : T ("Buscar la letra en Internet (LRCLIB)"),
                   ctx.fetchLyrics != nullptr, false, [this, paths] { ctx.fetchLyrics (paths); });
        m.addItem (T ("Buscar la letra de toda la cola"), ctx.fetchLyrics != nullptr, false, [this] { ctx.fetchLyrics (queue.paths()); });
        // stems de IA (para el karaoke) por adelantado, sin quitarle tiempo al sonido
        juce::StringArray noStems, pendingNoStems;
        for (const auto& p : paths) if (! stems::hasDemucsCache (juce::File (p))) noStems.add (p);
        for (const auto& it : queue.items) if (! it.played && ! stems::hasDemucsCache (juce::File (it.e.path))) pendingNoStems.add (it.e.path);
        m.addItem (paths.size() > 1 ? T ("Preparar stems con IA (karaoke) de las ") + juce::String (paths.size()) + T (" seleccionadas")
                                    : T ("Preparar stems con IA (karaoke) de esta canción"),
                   ctx.prepareStems != nullptr && ! noStems.isEmpty(), false, [this, noStems] { ctx.prepareStems (noStems); });
        m.addItem (T ("Preparar stems con IA de todas las que faltan por sonar (") + juce::String (pendingNoStems.size()) + ")",
                   ctx.prepareStems != nullptr && ! pendingNoStems.isEmpty(), false, [this, pendingNoStems] { ctx.prepareStems (pendingNoStems); });
    }
    if (ctx.exportMenu)
    {
        juce::StringArray sel; for (int r : rows) if (r < (int) queue.items.size()) sel.add (queue.items[(size_t) r].e.path);
        juce::StringArray pending; for (const auto& it : queue.items) if (! it.played) pending.add (it.e.path);
        juce::PopupMenu ex;
        if (sel.size() > 0) ex.addSubMenu (T ("Las seleccionadas (") + juce::String (sel.size()) + ")", ctx.exportMenu (T ("Automix (selección)"), sel));
        ex.addSubMenu (T ("Las que faltan por sonar (") + juce::String (pending.size()) + ")", ctx.exportMenu (T ("Automix"), pending), ! pending.isEmpty());
        ex.addSubMenu (T ("Toda la cola (") + juce::String ((int) queue.items.size()) + ")", ctx.exportMenu (T ("Automix"), queue.paths()));
        m.addSubMenu (T ("Exportar a USB o grabar CD"), ex);
    }
    m.addSeparator();
    m.addItem (T ("Subir"), row > 0, false, [this, row] { queue.move (row, row - 1); list.selectRow (row - 1); });
    m.addItem (T ("Bajar"), row + 1 < (int) queue.items.size(), false, [this, row] { queue.move (row, row + 2); list.selectRow (row + 1); });
    m.addItem (T ("Marcar como no sonada"), [this, rows] { for (int r : rows) if (r < (int) queue.items.size()) queue.items[(size_t) r].played = queue.items[(size_t) r].finished = false; queue.changed(); });
    m.addItem (T ("Quitar de la cola   Supr"), [this, rows] { queue.remove (rows); list.deselectAllRows(); });
    m.addSeparator();
    m.addItem (T ("Quitar todas las ya sonadas"), [this] { queue.clearPlayed(); });
    m.addItem (T ("Guardar la cola como lista…"), [this]
    {
        auto* w = new juce::AlertWindow (T ("Guardar la cola como lista"), T ("Nombre de la lista:"), juce::MessageBoxIconType::NoIcon, this);
        w->addTextEditor ("name", T ("Automix ") + juce::Time::getCurrentTime().formatted ("%d-%m-%Y"));
        w->addButton ("Guardar", 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton ("Cancelar", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        juce::Component::SafePointer<AutomixPanel> safe (this);
        w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w] (int r)
        {
            if (r != 1 || safe == nullptr) return;
            const auto name = w->getTextEditorContents ("name").trim();
            if (safe->ctx.library.createPlaylist (name)) { safe->ctx.library.addToPlaylist (name, safe->queue.paths()); safe->ctx.notify (T ("Lista «") + name + T ("» creada")); if (safe->onListsChanged) safe->onListsChanged(); }
            else safe->ctx.notify (T ("Ya existe una lista con ese nombre"));
        }), true);
    });
    m.addItem (T ("Vaciar la cola"), [this] { queue.clear(); });
    m.showMenuAsync ({});
}

void AutomixPanel::settingsMenu()
{
    auto& s = queue.settings;
    juce::PopupMenu order, len, style, done, m;
    if (ctx.exportMenu)
    {
        // también aquí, a la vista (antes solo con clic derecho en la cola)
        juce::StringArray pending; for (const auto& it : queue.items) if (! it.played) pending.add (it.e.path);
        juce::PopupMenu ex;
        ex.addSubMenu (T ("Las que faltan por sonar (") + juce::String (pending.size()) + ")", ctx.exportMenu (T ("Automix"), pending), ! pending.isEmpty());
        ex.addSubMenu (T ("Toda la cola (") + juce::String ((int) queue.items.size()) + ")", ctx.exportMenu (T ("Automix"), queue.paths()), ! queue.items.empty());
        m.addSubMenu (T ("Exportar la cola a USB o grabar un CD"), ex);
        if (ctx.checkHealth) m.addItem (T ("Revisar la salud de la cola (avisa de las dañadas)"), ! queue.items.empty(), false, [this] { ctx.checkHealth (queue.paths(), T ("la cola del automix")); });
        {
            const bool on = queue.settings.skipDamaged;
            m.addItem (T ("Saltar las canciones dañadas"), true, on, [this, on] { queue.settings.skipDamaged = ! on; queue.changed(); });
        }
        {
            const bool obey = ctx.props.getUserSettings()->getBoolValue ("amObeySysPause", false);
            m.addItem (T ("Hacer caso a las pausas que manda el sistema (al quitar el HDMI, bloquear la sesión…)"), true, obey,
                       [this, obey] { ctx.props.getUserSettings()->setValue ("amObeySysPause", ! obey); });
        }
        m.addSeparator();
    }
    for (int o = 0; o < AutomixSettings::OrderCount; ++o)
        order.addItem (AutomixSettings::orderName (o), true, s.order == o, [this, o] { queue.settings.order = o; queue.applyOrder(); });
    order.addSeparator();
    order.addItem (T ("Volver a mezclar ahora (aplica el orden otra vez)"), [this] { queue.applyOrder(); });
    m.addSubMenu (T ("Orden de reproducción"), order);
    const double lens[] = { 0, 4, 6, 8, 12, 16, 24, 32 };
    for (double l : lens)
        len.addItem (l == 0 ? T ("Automática (16 tiempos, según el BPM)") : juce::String ((int) l) + T (" segundos"), true, s.mixBars == 0 && s.mixSeconds == l,
                     [this, l] { queue.settings.mixSeconds = l; queue.settings.mixBars = 0; queue.changed(); updateMixLenText(); });
    if (s.mixBars == 0 && std::find (std::begin (lens), std::end (lens), s.mixSeconds) == std::end (lens))
        len.addItem (T ("Personalizada: ") + juce::String (s.mixSeconds, 1) + T (" segundos"), true, true, nullptr);
    len.addSeparator();
    for (int b : { 2, 4, 8, 16 })
        len.addItem (juce::String (b) + T (" compases (según el BPM)"), true, s.mixBars == b, [this, b] { queue.settings.mixBars = b; queue.changed(); updateMixLenText(); });
    len.addSeparator();
    len.addItem (T ("Escribir los segundos…"), [this]
    {
        auto* w = new juce::AlertWindow (T ("Duración de la mezcla"), T ("Segundos que dura cada mezcla (0 = automática). Admite decimales, por ejemplo 7,5."),
                                         juce::MessageBoxIconType::NoIcon, this);
        w->addTextEditor ("s", juce::String (queue.settings.mixSeconds));
        w->addButton ("Aceptar", 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton ("Cancelar", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        juce::Component::SafePointer<AutomixPanel> safe (this);
        w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w] (int r)
        {
            if (r != 1 || safe == nullptr) return;
            safe->queue.settings.mixSeconds = juce::jlimit (0.0, 120.0, w->getTextEditorContents ("s").replaceCharacter (',', '.').getDoubleValue());
            safe->queue.settings.mixBars = 0;
            safe->queue.changed();
            safe->updateMixLenText();
        }), true);
    });
    m.addSubMenu (T ("Duración de la mezcla"), len);
    juce::PopupMenu tanda;
    tanda.addItem (T ("Mezclar por tandas de géneros"), true, s.tandas, [this] { queue.settings.tandas = ! queue.settings.tandas; queue.applyOrder(); updateMixLenText(); });
    tanda.addSeparator();
    for (int n = 2; n <= 6; ++n)
        tanda.addItem (juce::String (n) + T (" canciones por tanda"), true, s.tandaSize == n, [this, n] { queue.settings.tandaSize = n; if (queue.settings.tandas) queue.applyOrder(); updateMixLenText(); });
    tanda.addSeparator();
    tanda.addItem (T ("Orden de los géneros…"), [this]
    {
        juce::StringArray found;
        for (auto& it : queue.items) if (it.e.genre.isNotEmpty()) found.addIfNotAlreadyThere (it.e.genre.trim());
        auto* w = new juce::AlertWindow (T ("Orden de las tandas"),
            T ("Escribe los géneros en el orden en que quieres que se alternen, separados por comas.\n"
               "Ejemplo: salsa, merengue, vallenato, reguetón\n\nGéneros en tu cola: ")
            + (found.isEmpty() ? T ("ninguno (pon el género a tus canciones con «Editar etiquetas…»)") : found.joinIntoString (", ")),
            juce::MessageBoxIconType::NoIcon, this);
        w->addTextEditor ("g", queue.settings.tandaGenres);
        w->addButton ("Aceptar", 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton ("Cancelar", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        juce::Component::SafePointer<AutomixPanel> safe (this);
        w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w] (int r)
        {
            if (r != 1 || safe == nullptr) return;
            safe->queue.settings.tandaGenres = w->getTextEditorContents ("g");
            safe->queue.applyOrder();
        }), true);
    });
    m.addSubMenu (T ("Modo tanda (bloques por género)"), tanda);
    m.addItem (T ("Peticiones del público desde el celular…"), [this] { if (ctx.openRequests) ctx.openRequests(); });
    m.addItem (T ("Mapa de energía y sugerencias…"), [this] { if (ctx.openEnergy) ctx.openEnergy(); });
    for (int st = 0; st < AutomixSettings::StyleCount; ++st)
        style.addItem (AutomixSettings::styleName (st), true, s.style == st, [this, st] { queue.settings.style = st; queue.changed(); });
    m.addSubMenu (T ("Tipo de transición"), style);
    done.addItem (T ("Parar"), true, s.whenDone == AutomixSettings::Stop, [this] { queue.settings.whenDone = AutomixSettings::Stop; queue.changed(); });
    done.addItem (T ("Repetir la cola desde el principio"), true, s.whenDone == AutomixSettings::Repeat, [this] { queue.settings.whenDone = AutomixSettings::Repeat; queue.changed(); });
    done.addItem (T ("Seguir con canciones parecidas de la biblioteca"), true, s.whenDone == AutomixSettings::Similar, [this] { queue.settings.whenDone = AutomixSettings::Similar; queue.changed(); });
    {
        // modo bar: nunca silencio
        juce::PopupMenu backup;
        for (const auto& p : ctx.library.playlists())
        {
            if (p.smart) continue;
            const auto name = p.name;
            backup.addItem (name + "  (" + juce::String (p.paths.size()) + ")", true, s.whenDone == AutomixSettings::Backup && s.backupList == name,
                            [this, name] { queue.settings.whenDone = AutomixSettings::Backup; queue.settings.backupList = name; queue.changed(); });
        }
        done.addSubMenu (T ("Seguir con una lista de respaldo (nunca silencio)"), backup, backup.getNumItems() > 0);
    }
    done.addSeparator();
    {
        juce::PopupMenu warn;
        for (auto [n, mins] : { std::pair<int, int> { 3, 10 }, { 5, 15 }, { 10, 30 }, { 0, 0 } })
        {
            const bool tick = s.warnSongs == n && s.warnMinutes == mins;
            warn.addItem (n == 0 ? T ("Sin aviso") : T ("Cuando queden ") + juce::String (n) + T (" canciones o ") + juce::String (mins) + " min",
                          true, tick, [this, n, mins] { queue.settings.warnSongs = n; queue.settings.warnMinutes = mins; queue.changed(); });
        }
        done.addSubMenu (T ("Avisar antes de que se acabe"), warn);
    }
    m.addSubMenu (T ("Cuando se acabe la cola"), done);
    {
        juce::PopupMenu ex;
        ex.addItem (T ("No filtrar"), true, ! s.explicitFilter, [this] { queue.settings.explicitFilter = false; queue.changed(); });
        for (auto [a, b] : { std::pair<int, int> { 6, 21 }, { 8, 22 }, { 0, 24 } })
        {
            const bool tick = s.explicitFilter && s.explicitFrom == a && s.explicitTo == b;
            ex.addItem (a == 0 && b == 24 ? T ("Saltarlas siempre") : T ("Saltarlas de ") + juce::String (a) + T (":00 a ") + juce::String (b) + T (":00 (horario familiar)"),
                        true, tick, [this, a, b] { queue.settings.explicitFilter = true; queue.settings.explicitFrom = a; queue.settings.explicitTo = b; queue.changed(); });
        }
        ex.addSeparator();
        ex.addItem (T ("Cómo se marca una canción explícita: clic derecho › Marcar como explícita"), false, false, [] {});
        m.addSubMenu (T ("Canciones explícitas (modo bar)"), ex);
    }
    m.addSeparator();
    auto flag = [&] (const char* text, bool AutomixSettings::* member, const char* tip)
    {
        juce::PopupMenu::Item it (T (text));
        it.setTicked (s.*member);
        it.setAction ([this, member] { queue.settings.*member = ! (queue.settings.*member); queue.changed(); });
        juce::ignoreUnused (tip);
        m.addItem (it);
    };
    flag ("Quitar de la cola las canciones que ya sonaron", &AutomixSettings::removePlayed, "");
    flag ("Saltar silencios al principio y al final", &AutomixSettings::skipSilence, "");
    flag ("Dejar que la canción termine (mezcla corta solo al final; ideal para baladas, boleros, vallenato)", &AutomixSettings::letFinish, "");
    flag ("Volver poco a poco al tempo original tras mezclar", &AutomixSettings::tempoGlide, "");
    flag ("En aleatorio, no repetir artista seguido", &AutomixSettings::avoidSameArtist, "");
    flag ("Analizar por adelantado lo que viene (carga instantánea)", &AutomixSettings::preAnalyze, "");
    flag ("Mezclar en los cambios de frase (al empezar el outro, cada 8 compases)", &AutomixSettings::phraseMix, "");
    m.addSeparator();
    m.addItem (T ("Igualar el volumen de todas (auto-gain)"), true, ctx.engine.global().autoGain.load(),
               [this] { auto& a = ctx.engine.global().autoGain; a.store (! a.load()); ctx.props.getUserSettings()->setValue ("autoGain", a.load()); });
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&gear));
}
} // namespace torna
