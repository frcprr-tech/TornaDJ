// TornaDJ — biblioteca de curvas de ecualización por género (ver EqCurves.h)
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "EqCurves.h"
#include "ai/SetPlanner.h"
#include <map>

namespace torna::eqcurves
{
namespace
{
juce::String U (const char* s) { return juce::String::fromUTF8 (s); }
juce::String bandsText (const tone::Bands& b) { juce::StringArray a; for (float v : b) a.add (juce::String (v, 2)); return a.joinIntoString (","); }
tone::Bands bandsFrom (const juce::String& s)
{
    tone::Bands b {};
    const auto p = juce::StringArray::fromTokens (s, ",", {});
    for (int i = 0; i < juce::jmin (tone::kBands, p.size()); ++i) b[(size_t) i] = p[i].getFloatValue();
    return b;
}
} // namespace

juce::var Curve::toVar() const
{
    auto* o = new juce::DynamicObject();
    o->setProperty ("id", id); o->setProperty ("name", name); o->setProperty ("genres", genres.joinIntoString ("|"));
    o->setProperty ("target", bandsText (target)); o->setProperty ("offset", bandsText (offset));
    o->setProperty ("songs", songs); o->setProperty ("references", references); o->setProperty ("modified", modified);
    juce::Array<juce::var> h;
    for (const auto& v : history)
    {
        auto* x = new juce::DynamicObject();
        x->setProperty ("when", v.when); x->setProperty ("target", bandsText (v.target)); x->setProperty ("offset", bandsText (v.offset)); x->setProperty ("songs", v.songs);
        h.add (juce::var (x));
    }
    o->setProperty ("history", h);
    o->setProperty ("format", "tornadj-curva-eq-1");
    return juce::var (o);
}

Curve Curve::fromVar (const juce::var& v)
{
    Curve c;
    c.id = v["id"].toString(); c.name = v["name"].toString();
    c.genres = juce::StringArray::fromTokens (v["genres"].toString(), "|", {});
    c.genres.removeEmptyStrings();
    c.target = bandsFrom (v["target"].toString()); c.offset = bandsFrom (v["offset"].toString());
    c.songs = (int) v["songs"]; c.references = v["references"].toString(); c.modified = (juce::int64) v["modified"];
    if (auto* h = v["history"].getArray())
        for (const auto& x : *h) c.history.push_back ({ (juce::int64) x["when"], bandsFrom (x["target"].toString()), bandsFrom (x["offset"].toString()), (int) x["songs"] });
    return c;
}

Book::Book (Library& lib) : library (lib)
{
    general.id = "auto:general"; general.name = U ("General (toda tu colección)"); general.automatic = true;
    load();
}

juce::File Book::file() { return Library::dataDirectory().getChildFile ("curvas-eq.json"); }

void Book::load()
{
    const auto v = juce::JSON::parse (file());
    if (! v.isObject()) return;
    settings.strength = (float) (double) v.getProperty ("strength", 0.6);
    settings.limitDb = (float) (double) v.getProperty ("limit", 4.0);
    settings.deadzoneDb = (float) (double) v.getProperty ("deadzone", 1.0);
    settings.tiltDb = (float) (double) v.getProperty ("tilt", 0.0);
    minSongs = (int) v.getProperty ("minSongs", 6);
    user.clear();
    if (auto* arr = v["curves"].getArray()) for (const auto& c : *arr) user.push_back (Curve::fromVar (c));
    excluded.clear();
    if (auto* ex = v["excluded"].getArray()) for (const auto& p : *ex) excluded.insert (p.toString());
    // los retoques a mano de las curvas automáticas se guardan aparte (la curva en sí se recalcula)
    autoOffsets.clear();
    if (auto* ao = v["autoOffsets"].getDynamicObject())
        for (const auto& p : ao->getProperties()) autoOffsets[p.name.toString()] = bandsFrom (p.value.toString());
}

void Book::save() const
{
    auto* o = new juce::DynamicObject();
    o->setProperty ("strength", settings.strength); o->setProperty ("limit", settings.limitDb);
    o->setProperty ("deadzone", settings.deadzoneDb); o->setProperty ("tilt", settings.tiltDb); o->setProperty ("minSongs", minSongs);
    juce::Array<juce::var> arr;
    for (const auto& c : user) arr.add (c.toVar());
    o->setProperty ("curves", arr);
    juce::Array<juce::var> ex;
    for (const auto& p : excluded) ex.add (p);
    o->setProperty ("excluded", ex);
    auto* ao = new juce::DynamicObject();
    for (const auto& [k, b] : autoOffsets) ao->setProperty (k, bandsText (b));
    o->setProperty ("autoOffsets", juce::var (ao));
    file().getParentDirectory().createDirectory();
    file().replaceWithText (juce::JSON::toString (juce::var (o)));
}

juce::String Book::genreTitle (const juce::String& g)
{
    if (g.isEmpty()) return U ("Sin género");
    return g.substring (0, 1).toUpperCase() + g.substring (1);
}

void Book::rebuildAutomatic()
{
    std::map<juce::String, std::pair<tone::Bands, int>> acc;
    tone::Bands all {}; int nAll = 0;
    for (const auto& e : library.allEntries())
    {
        if (! e.analysis.hasBands) continue;
        tone::Bands b {};
        std::copy (e.analysis.bands.begin(), e.analysis.bands.end(), b.begin());
        for (int i = 0; i < tone::kBands; ++i) all[(size_t) i] += b[(size_t) i];
        ++nAll;
        const auto g = setplan::genreGroup (e.genre);
        if (g.isEmpty()) continue;
        auto& [sum, cnt] = acc[g];
        for (int i = 0; i < tone::kBands; ++i) sum[(size_t) i] += b[(size_t) i];
        ++cnt;
    }
    autos.clear();
    for (auto& [g, sc] : acc)
    {
        if (sc.second < minSongs) continue;
        Curve c;
        c.id = "auto:" + g; c.name = genreTitle (g); c.genres.add (g); c.automatic = true; c.songs = sc.second;
        for (int i = 0; i < tone::kBands; ++i) c.target[(size_t) i] = sc.first[(size_t) i] / (float) sc.second;
        if (const auto it = autoOffsets.find (c.id); it != autoOffsets.end()) c.offset = it->second;
        c.references = U ("Promedio de las ") + juce::String (sc.second) + U (" canciones de este género en tu biblioteca");
        autos.push_back (c);
    }
    std::sort (autos.begin(), autos.end(), [] (const Curve& a, const Curve& b) { return a.songs > b.songs; });
    general.songs = nAll;
    general.target = {};
    if (nAll > 0) for (int i = 0; i < tone::kBands; ++i) general.target[(size_t) i] = all[(size_t) i] / (float) nAll;
    if (const auto it = autoOffsets.find (general.id); it != autoOffsets.end()) general.offset = it->second;
    general.references = U ("Promedio de las ") + juce::String (nAll) + U (" canciones medidas de tu biblioteca");
    autos.insert (autos.begin(), general);
}

Curve Book::curveFor (const LibEntry& e) const
{
    const auto g = setplan::genreGroup (e.genre);
    if (g.isNotEmpty())
    {
        for (const auto& c : user) if (c.genres.contains (g)) return c;
        for (const auto& c : autos) if (! c.genres.isEmpty() && c.genres.contains (g)) return c;
    }
    for (const auto& c : user) if (c.genres.contains ("*")) return c;   // una curva tuya «para todo»
    return autos.empty() ? general : autos.front();
}

tone::Bands Book::correctionFor (const LibEntry& e, juce::String* name) const
{
    tone::Bands z {};
    if (! e.analysis.hasBands || isExcluded (e.path)) { if (name) *name = isExcluded (e.path) ? U ("sin ecualizar (excluida)") : U ("sin medir"); return z; }
    const auto c = curveFor (e);
    if (c.songs == 0 && ! c.automatic) return z;
    if (name) *name = c.name;
    tone::Bands song {};
    std::copy (e.analysis.bands.begin(), e.analysis.bands.end(), song.begin());
    return tone::correction (song, c.target, c.offset, settings);
}

void Book::setExcluded (const juce::String& path, bool ex)
{
    if (ex) excluded.insert (path); else excluded.erase (path);
    save();
}

Curve& Book::createFromSongs (const juce::String& name, const juce::StringArray& genres, const std::vector<LibEntry>& songs)
{
    Curve c;
    c.id = "user:" + juce::Uuid().toString().substring (0, 8);
    c.name = name; c.genres = genres;
    std::vector<tone::Bands> v;
    juce::StringArray refs;
    for (const auto& e : songs)
    {
        if (! e.analysis.hasBands) continue;
        tone::Bands b {};
        std::copy (e.analysis.bands.begin(), e.analysis.bands.end(), b.begin());
        v.push_back (b);
        refs.add ((e.artist.isNotEmpty() ? e.artist + U (" — ") : juce::String()) + (e.title.isNotEmpty() ? e.title : juce::File (e.path).getFileNameWithoutExtension()));
    }
    c.target = tone::average (v);
    c.songs = (int) v.size();
    c.references = refs.joinIntoString ("\n");
    c.modified = juce::Time::currentTimeMillis();
    user.push_back (c);
    save();
    return user.back();
}

bool Book::addSongs (const juce::String& id, const std::vector<LibEntry>& songs)
{
    auto* c = find (id);
    if (c == nullptr || c->automatic) return false;
    snapshot (*c);
    int added = 0;
    tone::Bands sum {};
    for (int i = 0; i < tone::kBands; ++i) sum[(size_t) i] = c->target[(size_t) i] * (float) c->songs;
    for (const auto& e : songs)
    {
        if (! e.analysis.hasBands) continue;
        for (int i = 0; i < tone::kBands; ++i) sum[(size_t) i] += e.analysis.bands[(size_t) i];
        ++added;
        c->references << "\n" << (e.artist.isNotEmpty() ? e.artist + U (" — ") : juce::String()) << (e.title.isNotEmpty() ? e.title : juce::File (e.path).getFileNameWithoutExtension());
    }
    if (added == 0) return false;
    c->songs += added;
    for (int i = 0; i < tone::kBands; ++i) c->target[(size_t) i] = sum[(size_t) i] / (float) c->songs;
    c->modified = juce::Time::currentTimeMillis();
    save();
    return true;
}

Curve* Book::find (const juce::String& id)
{
    for (auto& c : user) if (c.id == id) return &c;
    return nullptr;
}

void Book::snapshot (Curve& c)
{
    c.history.push_back ({ juce::Time::currentTimeMillis(), c.target, c.offset, c.songs });
    while (c.history.size() > 20) c.history.erase (c.history.begin());
}

bool Book::remove (const juce::String& id)
{
    const auto before = user.size();
    user.erase (std::remove_if (user.begin(), user.end(), [&] (const Curve& c) { return c.id == id; }), user.end());
    if (user.size() != before) { save(); return true; }
    return false;
}

void Book::setAutoOffset (const juce::String& id, const tone::Bands& off)
{
    autoOffsets[id] = off;
    for (auto& c : autos) if (c.id == id) c.offset = off;
    if (general.id == id) general.offset = off;
    save();
}
} // namespace torna::eqcurves
