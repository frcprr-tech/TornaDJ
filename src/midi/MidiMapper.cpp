#include "MidiMapper.h"
#include <juce_events/juce_events.h>

namespace torna
{
namespace
{
juce::String U (const char* s) { return juce::String::fromUTF8 (s); }
enum Ids
{
    Play = 0, Cue, Sync, Loop, LoopHalf, LoopDouble, Hot1, Hot2, Hot3, Hot4, Keylock, Pfl, FxOn,
    Volume = 20, Gain, EqHigh, EqMid, EqLow, Filter, Pitch, FxMix,
    Jog = 30,
    Crossfader = 40, Master, CueMix, HeadVol
};
}

struct KeyId { const char* key; int id; };
const KeyId kKeys[] = {
    { "play", Play }, { "cue", Cue }, { "sync", Sync }, { "loop", Loop }, { "loop_halve", LoopHalf }, { "loop_double", LoopDouble },
    { "hot1", Hot1 }, { "hot2", Hot2 }, { "hot3", Hot3 }, { "hot4", Hot4 }, { "keylock", Keylock }, { "pfl", Pfl }, { "fx", FxOn },
    { "volume", Volume }, { "gain", Gain }, { "eq_high", EqHigh }, { "eq_mid", EqMid }, { "eq_low", EqLow }, { "filter", Filter },
    { "pitch", Pitch }, { "fx_mix", FxMix }, { "jog", Jog },
    { "crossfader", Crossfader }, { "master", Master }, { "cue_mix", CueMix }, { "head_vol", HeadVol } };

MidiMapper::MidiMapper (AudioEngine& e) : engine (e)
{
    // orden fijo: A, B, controles generales, C, D (así los mapeos guardados con 2 platos siguen valiendo)
    auto addDeck = [this] (int d)
    {
        const juce::String L = " " + juce::String (deckLetter (d));
        auto add = [&] (const juce::String& n, Kind k, int id) { list.push_back ({ n + L, d, k, id }); };
        add (U ("Play / pausa"), Kind::Button, Play);
        add ("CUE", Kind::Button, Cue);
        add ("SYNC", Kind::Button, Sync);
        add ("Loop (activar / quitar)", Kind::Button, Loop);
        add (U ("Loop más corto"), Kind::Button, LoopHalf);
        add (U ("Loop más largo"), Kind::Button, LoopDouble);
        for (int i = 0; i < 4; ++i) add ("Hot cue " + juce::String (i + 1), Kind::Button, Hot1 + i);
        add ("Key lock", Kind::Button, Keylock);
        add ("CUE auriculares", Kind::Button, Pfl);
        add ("Efecto ON", Kind::Button, FxOn);
        add ("Volumen", Kind::Absolute, Volume);
        add ("Gain", Kind::Absolute, Gain);
        add ("Agudos", Kind::Absolute, EqHigh);
        add ("Medios", Kind::Absolute, EqMid);
        add ("Graves", Kind::Absolute, EqLow);
        add ("Filtro", Kind::Absolute, Filter);
        add ("Pitch", Kind::Absolute, Pitch);
        add ("Mezcla del efecto", Kind::Absolute, FxMix);
        add ("Jog (rueda)", Kind::Relative, Jog);
    };
    addDeck (0); addDeck (1);
    list.push_back ({ "Crossfader", -1, Kind::Absolute, Crossfader });
    list.push_back ({ "Volumen master", -1, Kind::Absolute, Master });
    list.push_back ({ U ("Auriculares: cue/master"), -1, Kind::Absolute, CueMix });
    list.push_back ({ "Volumen auriculares", -1, Kind::Absolute, HeadVol });
    addDeck (2); addDeck (3);
    bindings.resize (list.size());
    rebuildLookup();
}

juce::String MidiMapper::describe (int a) const
{
    const auto b = bindings[(size_t) a];
    if (b.type < 0) return U ("—");
    return (b.type == 0 ? "Nota " : "CC ") + juce::String (b.number) + "  (canal " + juce::String (b.channel + 1) + ")";
}

int MidiMapper::applyPreset (const presets::Preset& pr, bool replaceAll)
{
    if (replaceAll) for (auto& b : bindings) b = {};
    int applied = 0;
    for (auto& e : pr.entries)
    {
        int id = -1;
        for (auto& k : kKeys) if (e.action == k.key) id = k.id;
        if (id < 0) continue;
        for (size_t i = 0; i < list.size(); ++i)
            if (list[i].id == id && list[i].deck == e.deck)
            {
                // un mismo control solo tiene una acción
                for (auto& b : bindings) if (b.channel == e.channel && b.type == e.type && b.number == e.number) b = {};
                if (bindings[i].type >= 0 && ! replaceAll) break;   // ya estaba asignada a mano: se respeta
                bindings[i] = { e.channel, e.type, e.number, e.invert };
                ++applied;
                break;
            }
    }
    for (auto& j : jogCentered) j.store (0);
    rebuildLookup();
    return applied;
}

presets::Preset MidiMapper::currentAsPreset (const juce::String& name) const
{
    presets::Preset p;
    p.name = name;
    for (size_t i = 0; i < list.size(); ++i)
    {
        const auto& b = bindings[i];
        if (b.type < 0) continue;
        for (auto& k : kKeys)
            if (k.id == list[i].id) { p.entries.push_back ({ list[i].deck, k.key, b.channel, b.type, b.number, b.invert, false }); break; }
    }
    return p;
}

void MidiMapper::clear (int a) { bindings[(size_t) a] = {}; rebuildLookup(); }
void MidiMapper::clearAll() { for (auto& b : bindings) b = {}; rebuildLookup(); }

void MidiMapper::learn (int a, std::function<void()> cb)
{
    learnCallback = std::move (cb);
    learning.store (a);
}

void MidiMapper::rebuildLookup()
{
    const juce::SpinLock::ScopedLockType sl (lookupLock);
    lookup.fill (-1);
    for (size_t i = 0; i < bindings.size(); ++i)
    {
        const auto& b = bindings[i];
        if (b.type >= 0) lookup[(size_t) ((b.channel * 2 + b.type) * 128 + b.number)] = (int) i;
    }
}

juce::String MidiMapper::toString() const
{
    juce::StringArray lines;
    for (size_t i = 0; i < bindings.size(); ++i)
        if (bindings[i].type >= 0)
            lines.add (juce::String ((int) i) + "=" + juce::String (bindings[i].channel) + "," + juce::String (bindings[i].type) + "," + juce::String (bindings[i].number)
                       + (bindings[i].invert ? ",1" : ""));
    return lines.joinIntoString (";");
}

void MidiMapper::fromString (const juce::String& s)
{
    for (auto& b : bindings) b = {};
    for (const auto& item : juce::StringArray::fromTokens (s, ";", ""))
    {
        const int a = item.upToFirstOccurrenceOf ("=", false, false).getIntValue();
        const auto v = juce::StringArray::fromTokens (item.fromFirstOccurrenceOf ("=", false, false), ",", "");
        if (a >= 0 && a < (int) bindings.size() && v.size() >= 3)
            bindings[(size_t) a] = { juce::jlimit (0, 15, v[0].getIntValue()), juce::jlimit (0, 1, v[1].getIntValue()), juce::jlimit (0, 127, v[2].getIntValue()),
                                     v.size() >= 4 && v[3].getIntValue() == 1 };
    }
    rebuildLookup();
}

void MidiMapper::handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage& m)
{
    int type = -1, number = 0, value = 0;
    bool noteOn = false, noteOff = false;
    if (m.isNoteOn()) { type = 0; number = m.getNoteNumber(); value = m.getVelocity(); noteOn = true; }
    else if (m.isNoteOff()) { type = 0; number = m.getNoteNumber(); value = 0; noteOff = true; }
    else if (m.isController()) { type = 1; number = m.getControllerNumber(); value = m.getControllerValue(); }
    else return;
    const int channel = m.getChannel() - 1;

    if (onActivity) juce::MessageManager::callAsync ([this] { if (onActivity) onActivity(); });

    const int learnIdx = learning.load();
    if (learnIdx >= 0 && (noteOn || (type == 1 && value > 0)))
    {
        int expected = learnIdx;
        if (learning.compare_exchange_strong (expected, -1))
        {
            juce::MessageManager::callAsync ([this, learnIdx, channel, type, number]
            {
                // una misma tecla/control solo puede tener una acción
                for (auto& b : bindings) if (b.channel == channel && b.type == type && b.number == number) b = {};
                bindings[(size_t) learnIdx] = { channel, type, number };
                rebuildLookup();
                if (learnCallback) learnCallback();
            });
        }
        return;
    }

    int idx;
    {
        const juce::SpinLock::ScopedLockType sl (lookupLock);
        idx = lookup[(size_t) ((channel * 2 + type) * 128 + number)];
    }
    if (idx >= 0 && bindings[(size_t) idx].invert && (type == 1 || list[(size_t) idx].kind != Kind::Button)) value = 127 - value;
    if (idx >= 0) trigger (list[(size_t) idx], value, noteOn || (type == 1 && value >= 64), noteOff || (type == 1 && value < 64) || (noteOn && value == 0));
}

void MidiMapper::sendFeedback (juce::MidiOutput* out)
{
    if (out == nullptr) return;
    if (lastLed.size() != list.size()) lastLed.assign (list.size(), -1);
    for (size_t i = 0; i < list.size(); ++i)
    {
        const auto& a = list[i];
        const auto& b = bindings[i];
        if (b.type < 0 || a.kind != Kind::Button || a.deck < 0) continue;
        auto& st = engine.state (a.deck);
        auto& p = engine.params (a.deck);
        bool on = false;
        switch (a.id)
        {
            case Play: on = st.playing.load(); break;
            case Cue: on = st.atCue.load(); break;
            case Loop: on = st.loopActive.load(); break;
            case Hot1: case Hot2: case Hot3: case Hot4: on = st.hotcues[(size_t) (a.id - Hot1)].load() >= 0; break;
            case Keylock: on = p.keylock.load(); break;
            case Pfl: on = p.pfl.load(); break;
            case FxOn: on = p.fxOn.load(); break;
            default: continue;
        }
        const int v = on ? 127 : 0;
        if (lastLed[i] == v) continue;
        lastLed[i] = v;
        out->sendMessageNow (b.type == 0 ? juce::MidiMessage::noteOn (b.channel + 1, b.number, (juce::uint8) v)
                                         : juce::MidiMessage::controllerEvent (b.channel + 1, b.number, v));
    }
}

void MidiMapper::trigger (const Action& a, int value, bool press, bool release)
{
    const float v01 = value / 127.0f;
    const float bip = std::abs (value - 64) <= 1 ? 0.0f : juce::jlimit (-1.0f, 1.0f, (value - 64) / 63.0f);
    if (a.deck >= 0)
    {
        auto& p = engine.params (a.deck);
        switch (a.id)
        {
            case Play:       if (press) engine.send (CmdType::TogglePlay, a.deck); break;
            case Cue:        if (press) engine.send (CmdType::CueDown, a.deck); else if (release) engine.send (CmdType::CueUp, a.deck); break;
            case Sync:       if (press) engine.send (CmdType::Sync, a.deck); break;
            case Loop:       if (press) engine.send (CmdType::LoopAuto, a.deck); break;
            case LoopHalf:   if (press) engine.send (CmdType::LoopHalf, a.deck); break;
            case LoopDouble: if (press) engine.send (CmdType::LoopDouble, a.deck); break;
            case Hot1: case Hot2: case Hot3: case Hot4:
                // los pads siguen el modo elegido en el plato (hot cues, redoble, slicer, bucles o sampler)
                if (press) engine.send (CmdType::Pad, a.deck, a.id - Hot1); else if (release) engine.send (CmdType::PadUp, a.deck); break;
            case Keylock: if (press) p.keylock.store (! p.keylock.load()); break;
            case Pfl:     if (press) p.pfl.store (! p.pfl.load()); break;
            case FxOn:    if (press) p.fxOn.store (! p.fxOn.load()); break;
            case Volume:  p.volume.store (v01); break;
            case Gain:    p.gain.store (bip); break;
            case EqHigh:  p.eqHigh.store (bip); break;
            case EqMid:   p.eqMid.store (bip); break;
            case EqLow:   p.eqLow.store (bip); break;
            case Filter:  p.filter.store (bip); break;
            case Pitch:   p.pitch.store (bip * p.pitchRange.load()); break;
            case FxMix:   p.fxMix.store (v01); break;
            case Jog:
            {
                // dos codificaciones habituales: complemento a dos (1, 2… / 127, 126…) o centrada en 64 (65 / 63);
                // cualquier valor cercano a 64 delata la centrada
                auto& centred = jogCentered[(size_t) (a.deck & 7)];
                if (value >= 40 && value <= 88 && value != 64) centred.store (1);
                const int delta = centred.load() ? value - 64 : (value == 64 ? 0 : (value < 64 ? value : value - 128));
                if (delta != 0) engine.send (CmdType::Jog, a.deck, delta);
                break;
            }
            default: break;
        }
        return;
    }
    auto& g = engine.global();
    switch (a.id)
    {
        case Crossfader: g.crossfader.store (v01); break;
        case Master:     g.master.store (v01 * 1.5f); break;
        case CueMix:     g.cueMix.store (v01); break;
        case HeadVol:    g.headVolume.store (v01); break;
        default: break;
    }
}
} // namespace torna
