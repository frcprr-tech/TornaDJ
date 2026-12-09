// TornaDJ — presets de controladoras (traduce las asignaciones libres de Mixxx)
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ControllerPresets.h"
#include "../net/Http.h"
#include "../library/Library.h"

namespace torna::presets
{
namespace
{
int parseNumber (const juce::String& s)
{
    const auto t = s.trim().toLowerCase();
    return t.startsWith ("0x") ? t.substring (2).getHexValue32() : t.getIntValue();
}

int deckOfGroup (const juce::String& g)
{
    for (int d = 1; d <= 4; ++d)
        if (g.contains ("[Channel" + juce::String (d) + "]")) return d - 1;
    return -1;
}

/** Traducción directa de los controles de Mixxx. */
juce::String translate (const juce::String& group, const juce::String& key, int& deck)
{
    deck = deckOfGroup (group);
    const auto k = key.trim();
    if (group == "[Master]" || group == "[Mixer]")
    {
        deck = -1;
        if (k == "crossfader") return "crossfader";
        if (k == "gain") return "master";
        if (k == "headMix") return "cue_mix";
        if (k == "headGain") return "head_vol";
        return {};
    }
    if (deck < 0) return {};
    if (group.startsWith ("[EqualizerRack1_"))
    {
        if (k == "parameter3") return "eq_high";
        if (k == "parameter2") return "eq_mid";
        if (k == "parameter1") return "eq_low";
        return {};
    }
    if (group.startsWith ("[QuickEffectRack1_")) return k == "super1" ? "filter" : juce::String();
    if (! group.startsWith ("[Channel")) return {};
    if (k == "play") return "play";
    if (k == "cue_default" || k == "cue_cdj") return "cue";
    if (k == "sync_enabled" || k == "beatsync" || k == "beatsync_tempo") return "sync";
    if (k == "beatloop_activate" || k == "beatloop_4_toggle" || k == "beatloop_4_activate" || k == "reloop_toggle") return "loop";
    if (k == "loop_halve") return "loop_halve";
    if (k == "loop_double") return "loop_double";
    for (int i = 1; i <= 4; ++i) if (k == "hotcue_" + juce::String (i) + "_activate") return "hot" + juce::String (i);
    if (k == "keylock") return "keylock";
    if (k == "pfl") return "pfl";
    if (k == "volume") return "volume";
    if (k == "pregain") return "gain";
    if (k == "rate") return "pitch";
    if (k == "jog") return "jog";
    if (k == "filterHigh") return "eq_high";
    if (k == "filterMid") return "eq_mid";
    if (k == "filterLow") return "eq_low";
    return {};
}

/** Funciones de script: solo si el nombre deja claro qué hacen. */
juce::String guessScript (const juce::String& key)
{
    const auto k = key.fromLastOccurrenceOf (".", false, false).toLowerCase();
    if ((k.contains ("wheel") || k.contains ("jog") || k.contains ("platter")) && ! k.contains ("touch") && ! k.contains ("button")) return "jog";
    if (k.contains ("hotcue") || k.contains ("pad") || k.contains ("sampler") || k.contains ("shift") || k.contains ("loop") || k.contains ("fx")) return {};
    if (k.contains ("play")) return "play";
    if (k == "cue" || k.endsWith ("cue") || k.contains ("cuebutton") || k.contains ("cue_")) return "cue";
    if (k.contains ("sync")) return "sync";
    if (k.contains ("pfl") || k.contains ("headphone")) return "pfl";
    if (k.contains ("volume")) return "volume";
    if (k.contains ("pitch") || k.contains ("rate") || k.contains ("tempo")) return "pitch";
    if (k.contains ("crossfader")) return "crossfader";
    return {};
}
} // namespace

juce::String prettyName (const juce::String& fileName)
{
    auto n = fileName.upToFirstOccurrenceOf (".midi.xml", false, true).upToFirstOccurrenceOf (".xml", false, true);
    n = n.replaceCharacters ("-_", "  ");
    while (n.contains ("  ")) n = n.replace ("  ", " ");
    return n.trim();
}

Preset parseMixxx (const juce::String& text, const juce::String& fileName)
{
    Preset p;
    p.file = fileName;
    auto xml = juce::XmlDocument::parse (text);
    if (xml == nullptr) return p;
    if (auto* info = xml->getChildByName ("info"))
    {
        if (auto* n = info->getChildByName ("name")) p.name = n->getAllSubText().trim();
        if (auto* a = info->getChildByName ("author")) p.author = a->getAllSubText().trim();
        if (auto* d = info->getChildByName ("description")) p.description = d->getAllSubText().trim().substring (0, 300);
    }
    if (p.name.isEmpty()) p.name = prettyName (fileName);
    auto* controller = xml->getChildByName ("controller");
    auto* controls = controller != nullptr ? controller->getChildByName ("controls") : nullptr;
    if (controls == nullptr) return p;
    for (auto* c : controls->getChildWithTagNameIterator ("control"))
    {
        auto get = [c] (const char* t) { auto* e = c->getChildByName (t); return e != nullptr ? e->getAllSubText().trim() : juce::String(); };
        const auto group = get ("group"), key = get ("key");
        const int status = parseNumber (get ("status")), midino = parseNumber (get ("midino"));
        const int kind = (status >> 4) & 0xf;
        bool script = false, invert = false, lsb = false;
        if (auto* o = c->getChildByName ("options"))
        {
            script = o->getChildByName ("script-binding") != nullptr || o->getChildByName ("Script-Binding") != nullptr;
            invert = o->getChildByName ("invert") != nullptr || o->getChildByName ("Invert") != nullptr;
            lsb = o->getChildByName ("fourteen-bit-lsb") != nullptr;
        }
        if (lsb || kind == 0x8) continue;                 // la parte baja de 14 bits y las «nota suelta» duplicadas
        if (kind != 0x9 && kind != 0xB) { ++p.skipped; continue; }
        Entry e;
        juce::String action = script ? guessScript (key) : translate (group, key, e.deck);
        if (script)
        {
            e.deck = deckOfGroup (group);
            if (action == "crossfader") e.deck = -1;
            else if (e.deck < 0) action.clear();
        }
        if (action.isEmpty()) { ++p.skipped; continue; }
        e.action = action;
        e.channel = status & 0xf;
        e.type = kind == 0xB ? 1 : 0;
        e.number = midino & 0x7f;
        e.invert = invert;
        e.fromScript = script;
        // la misma acción para el mismo control no se repite
        const bool dup = std::any_of (p.entries.begin(), p.entries.end(), [&] (const Entry& x)
            { return x.deck == e.deck && x.action == e.action && x.channel == e.channel && x.type == e.type && x.number == e.number; });
        if (! dup) p.entries.push_back (e);
    }
    return p;
}

juce::String toTornaJson (const Preset& p)
{
    auto* root = new juce::DynamicObject();
    root->setProperty ("formato", "tornadj-controladora-1");
    root->setProperty ("nombre", p.name);
    root->setProperty ("autor", p.author);
    juce::Array<juce::var> arr;
    for (auto& e : p.entries)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("plato", e.deck); o->setProperty ("accion", e.action);
        o->setProperty ("canal", e.channel); o->setProperty ("tipo", e.type); o->setProperty ("numero", e.number);
        if (e.invert) o->setProperty ("invertir", true);
        arr.add (juce::var (o));
    }
    root->setProperty ("controles", arr);
    return juce::JSON::toString (juce::var (root));
}

Preset fromTornaJson (const juce::String& text)
{
    Preset p;
    const auto v = juce::JSON::parse (text);
    p.name = v["nombre"].toString(); p.author = v["autor"].toString();
    if (auto* arr = v["controles"].getArray())
        for (auto& o : *arr)
        {
            Entry e;
            e.deck = (int) o["plato"]; e.action = o["accion"].toString();
            e.channel = juce::jlimit (0, 15, (int) o["canal"]); e.type = juce::jlimit (0, 1, (int) o["tipo"]); e.number = juce::jlimit (0, 127, (int) o["numero"]);
            e.invert = (bool) o["invertir"];
            if (e.action.isNotEmpty()) p.entries.push_back (e);
        }
    return p;
}

juce::File downloadDirectory() { return Library::dataDirectory().getChildFile ("controladoras"); }

std::vector<Available> localPresets()
{
    std::vector<Available> out;
    const auto home = juce::File::getSpecialLocation (juce::File::userHomeDirectory);
    const juce::Array<juce::File> dirs { juce::File ("/usr/share/mixxx/controllers"), juce::File ("/usr/local/share/mixxx/controllers"),
        juce::File ("/var/lib/flatpak/app/org.mixxx.Mixxx/current/active/files/share/mixxx/controllers"),
        home.getChildFile (".local/share/flatpak/app/org.mixxx.Mixxx/current/active/files/share/mixxx/controllers"),
        home.getChildFile (".mixxx/controllers"), home.getChildFile (".var/app/org.mixxx.Mixxx/.mixxx/controllers"),
        downloadDirectory() };
    for (auto& d : dirs)
    {
        if (! d.isDirectory()) continue;
        for (const auto& it : juce::RangedDirectoryIterator (d, false, "*.midi.xml", juce::File::findFiles))
            if (std::none_of (out.begin(), out.end(), [&] (const Available& a) { return a.file.getFileName() == it.getFile().getFileName(); }))
                out.push_back ({ prettyName (it.getFile().getFileName()), it.getFile(), {}, true });
    }
    std::sort (out.begin(), out.end(), [] (auto& a, auto& b) { return a.name.compareIgnoreCase (b.name) < 0; });
    return out;
}

std::vector<Available> onlineCatalogue (juce::String& error)
{
    std::vector<Available> out;
    const auto r = net::get ("https://api.github.com/repos/mixxxdj/mixxx/contents/res/controllers?ref=2.5", { "Accept: application/vnd.github+json" }, 25);
    auto v = r.json();
    if (! r.ok() || v.getArray() == nullptr)
    {
        const auto r2 = net::get ("https://api.github.com/repos/mixxxdj/mixxx/contents/res/controllers", { "Accept: application/vnd.github+json" }, 25);
        v = r2.json();
        if (! r2.ok() || v.getArray() == nullptr) { error = r2.error.isNotEmpty() ? r2.error : juce::String::fromUTF8 ("GitHub no respondió"); return out; }
    }
    for (auto& f : *v.getArray())
    {
        const auto name = f["name"].toString();
        if (! name.endsWith (".midi.xml")) continue;
        out.push_back ({ prettyName (name), downloadDirectory().getChildFile (name), f["download_url"].toString(), false });
    }
    std::sort (out.begin(), out.end(), [] (auto& a, auto& b) { return a.name.compareIgnoreCase (b.name) < 0; });
    return out;
}

int matchScore (const juce::String& device, const juce::String& preset)
{
    auto words = [] (const juce::String& s)
    {
        juce::StringArray w;
        for (auto t : juce::StringArray::fromTokens (s.toLowerCase().replaceCharacters ("-_.()", "     "), " ", ""))
            if (t.length() >= 2 && t != "midi" && t != "usb" && t != "audio" && t != "controller" && t != "dj") w.add (t);
        return w;
    };
    const auto d = words (device), p = words (preset);
    int score = 0;
    for (auto& x : d)
        for (auto& y : p)
            if (x == y) score += x.containsAnyOf ("0123456789") ? 5 : 3;   // los números de modelo valen más
            else if (x.length() >= 4 && (x.contains (y) || y.contains (x))) score += 1;
    return score;
}
} // namespace torna::presets
