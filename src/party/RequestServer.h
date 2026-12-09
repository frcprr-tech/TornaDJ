// TornaDJ — peticiones del público desde el celular: una pequeña página web en la red local
// (sin Internet, sin instalar nada) donde los invitados buscan en tu biblioteca y piden o votan canciones.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <juce_core/juce_core.h>
#include <vector>
#include <map>
#include <set>
#include <functional>

namespace torna
{
class RequestServer : private juce::Thread
{
public:
    struct Song { juce::String path, title, artist; double duration = 0; };
    struct Request
    {
        int id = 0;
        juce::String path, title, artist, who, note, requester;
        int votes = 1;
        int status = 0;            // 0 pendiente, 1 aceptada, 2 rechazada, 3 ya sonó
        juce::int64 when = 0;
        std::set<juce::String> voters;
    };

    RequestServer() : juce::Thread ("TornaDJ peticiones") {}
    ~RequestServer() override { stop(); }

    bool start (int port);
    void stop();
    bool isRunning() const { return isThreadRunning(); }
    int getPort() const { return port; }
    /** Dirección para el código QR, con la IP del equipo en la red local. */
    juce::String url() const;
    static juce::String localAddress();
    /** Todas las direcciones de red local, la más probable primero (para mostrar «si no abre, prueba…»). */
    static juce::StringArray localAddresses();

    void setLibrary (std::vector<Song> songs);
    void setNowPlaying (const juce::String& s) { const juce::ScopedLock sl (lock); nowPlaying = s; }
    void setEventName (const juce::String& s) { const juce::ScopedLock sl (lock); eventName = s; }

    std::vector<Request> requests() const { const juce::ScopedLock sl (lock); return reqs; }
    void setStatus (int id, int status);
    void clearHandled();
    std::atomic<int> changes { 0 };       // aumenta con cada petición o voto (para refrescar la pantalla)
    std::atomic<int> maxPerPerson { 3 };

    /** Otras páginas en el mismo servidor (el control remoto del DJ en /dj). Vacío = no es suya. */
    std::function<juce::String (const juce::String& path, const juce::StringPairArray& q, const juce::String& ip, juce::String& type)> extra;
    /** Búsqueda en catálogos de música libre para los invitados (Song.path = «libre:…»). Vacío = desactivada. */
    std::function<std::vector<Song> (const juce::String& query)> freeSearch;
    std::atomic<bool> allowFree { true };
    /** Respuesta HTTP para una ruta (pública para las pruebas). */
    juce::String handle (const juce::String& method, const juce::String& target, const juce::String& clientIp, juce::String& contentType);

private:
    void run() override;
    juce::StreamingSocket listener;
    int port = 0;
    mutable juce::CriticalSection lock;
    std::vector<Song> library;
    std::vector<Request> reqs;
    std::map<juce::String, Song> freeSongs;              // id «L…» → canción de música libre encontrada
    std::map<juce::String, juce::int64> freeLastAsk;     // IP → última búsqueda (para no saturar los catálogos)
    int nextId = 1;
    juce::String nowPlaying, eventName;
};
} // namespace torna
