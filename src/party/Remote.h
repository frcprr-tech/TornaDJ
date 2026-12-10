// TornaDJ — control remoto desde el celular (misma red wifi, con PIN)
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <juce_core/juce_core.h>
#include <functional>
#include <map>

namespace torna
{
class RemoteControl
{
public:
    struct State
    {
        juce::String now, artist, next, deck;
        bool playing = false, automix = false, mic = false, recording = false;
        float master = 1.0f, crossfader = 0.5f;
        double remaining = 0, bpm = 0;
        int queueSongs = 0;                 // canciones por sonar en el automix
        double queueSeconds = 0;            // tiempo que queda de cola
        juce::String queueEnds, warning;    // hora a la que se acaba y aviso de «se acaba»
        juce::StringArray jingles, pads;
        juce::StringArray upcoming;         // las próximas de la cola del automix («Título — Artista»)
        /** La cola completa del automix, para verla entera en el celular («Ver la cola»). */
        struct QueueItem
        {
            juce::String title, artist;
            juce::String startsAt;          // hora aproximada a la que empieza (solo con el automix encendido)
            double duration = 0;
            bool playingNow = false;        // la que suena
            bool skipped = false;           // dañada o bloqueada por el horario familiar: el automix la salta
            int index = -1;                 // posición en la cola del automix (para sonarla o moverla desde el celular)
            juce::String key;               // huella de la ruta: comprueba que la cola no cambió entre medias
        };
        std::vector<QueueItem> queue;
        int queuePlayed = 0;                // las que ya sonaron (no se listan)
    };
    RemoteControl();
    juce::String pin;                       // 4 cifras
    void newPin();
    /** Acciones (se ejecutan en el hilo de mensajes): cmd = play, siguiente, volumen, crossfader, mic, jingle, pad, automix, grabar, energia, agregar,
        cola («acción:posición:huella[:posición destino:huella destino]»: sonar, siguiente, mover, quitar). */
    std::function<void (const juce::String& cmd, const juce::String& arg)> onCommand;
    void setState (const State& s) { const juce::ScopedLock sl (lock); state = s; }
    State getState() const { const juce::ScopedLock sl (lock); return state; }
    /** Búsqueda para «Agregar al automix» (se llama en el hilo del servidor; debe ser segura entre hilos). */
    std::function<juce::var (const juce::String& query, bool freeMusic)> onSearch;
    /** Atiende /dj y /api/dj/... (lo llama el servidor de peticiones). Vacío = no es suyo. */
    juce::String handle (const juce::String& path, const juce::StringPairArray& query, const juce::String& clientIp, juce::String& contentType);
    std::atomic<int> lastAccessSeconds { 0 };
private:
    juce::CriticalSection lock;
    State state;
    std::map<juce::String, std::pair<int, juce::int64>> failures;   // IP → intentos fallidos, hasta cuándo bloqueada
};
}
