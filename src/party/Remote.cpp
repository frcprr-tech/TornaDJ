// TornaDJ — control remoto desde el celular
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Remote.h"
#include <juce_events/juce_events.h>

namespace torna
{
extern const char* remotePageHtml;

RemoteControl::RemoteControl() { newPin(); }

void RemoteControl::newPin()
{
    const juce::ScopedLock sl (lock);
    pin = juce::String (1000 + juce::Random::getSystemRandom().nextInt (9000));
    failures.clear();
}

juce::String RemoteControl::handle (const juce::String& path, const juce::StringPairArray& q, const juce::String& ip, juce::String& type)
{
    if (path == "/dj" || path == "/dj/")
    {
        type = "text/html; charset=utf-8";
        return juce::String::fromUTF8 (remotePageHtml);
    }
    if (! path.startsWith ("/api/dj/")) return {};
    type = "application/json; charset=utf-8";
    const juce::ScopedLock sl (lock);
    const auto now = juce::Time::currentTimeMillis();
    auto& f = failures[ip];
    if (f.second > now) return "{\"error\":\"bloqueado\",\"espera\":" + juce::String ((int) ((f.second - now) / 1000)) + "}";
    if (q["pin"] != pin)
    {
        if (++f.first >= 5) { f.first = 0; f.second = now + 60000; }   // 5 intentos: un minuto de espera
        return "{\"error\":\"pin\"}";
    }
    f.first = 0;
    lastAccessSeconds.store ((int) (juce::Time::getMillisecondCounter() / 1000));
    const auto action = path.fromFirstOccurrenceOf ("/api/dj/", false, false);
    if (action == "buscar")
    {
        auto fn = onSearch;
        if (! fn) return "[]";
        const juce::ScopedUnlock ul (lock);   // la música libre tarda: no se bloquea el resto del control
        return juce::JSON::toString (fn (q["q"].substring (0, 80), q["libre"] == "1"), true);
    }
    if (action != "estado")
    {
        static const juce::StringArray known { "play", "siguiente", "volumen", "crossfader", "mic", "jingle", "pad", "automix", "grabar", "energia", "agregar", "cola" };
        if (! known.contains (action)) return "{\"error\":\"accion\"}";
        const auto arg = q["a"];
        if (onCommand) juce::MessageManager::callAsync ([fn = onCommand, action, arg] { fn (action, arg); });
        return "{\"ok\":true}";
    }
    auto* o = new juce::DynamicObject();
    o->setProperty ("suena", state.now); o->setProperty ("artista", state.artist); o->setProperty ("luego", state.next);
    o->setProperty ("plato", state.deck); o->setProperty ("sonando", state.playing); o->setProperty ("automix", state.automix);
    o->setProperty ("mic", state.mic); o->setProperty ("grabando", state.recording);
    o->setProperty ("master", state.master); o->setProperty ("crossfader", state.crossfader);
    o->setProperty ("quedan", (int) state.remaining); o->setProperty ("bpm", state.bpm);
    o->setProperty ("cola", state.queueSongs); o->setProperty ("colaSeg", (int) state.queueSeconds);
    o->setProperty ("colaFin", state.queueEnds); o->setProperty ("aviso", state.warning);
    juce::Array<juce::var> j, p;
    for (auto& s : state.jingles) j.add (s);
    for (auto& s : state.pads) p.add (s);
    o->setProperty ("jingles", j); o->setProperty ("pads", p);
    juce::Array<juce::var> up;
    for (auto& s : state.upcoming) up.add (s);
    o->setProperty ("proximas", up);
    juce::Array<juce::var> full;
    for (auto& it : state.queue)
    {
        auto* q = new juce::DynamicObject();
        q->setProperty ("t", it.title); q->setProperty ("a", it.artist); q->setProperty ("d", (int) it.duration);
        q->setProperty ("h", it.startsAt); q->setProperty ("suena", it.playingNow); q->setProperty ("salta", it.skipped);
        q->setProperty ("i", it.index); q->setProperty ("k", it.key);
        full.add (juce::var (q));
    }
    o->setProperty ("colaLista", full); o->setProperty ("colaSonadas", state.queuePlayed);
    return juce::JSON::toString (juce::var (o), true);
}
} // namespace torna
