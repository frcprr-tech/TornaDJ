#pragma once

#include "TrackData.h"

namespace torna::radio
{
/** Emisora de radio por Internet. */
struct Station
{
    juce::String name, url, country, tags, codec, homepage, favicon;
    int bitrate = 0;
    juce::var toVar() const;
    static Station fromVar (const juce::var& v);
};

/** Busca emisoras en el directorio libre radio-browser.info (nombre, género o país). Bloquea. */
std::vector<Station> search (const juce::String& text, const juce::String& countryCode, juce::String& error, int limit = 60);
/** Convierte la respuesta JSON de radio-browser en emisoras (separado para poder probarlo). */
std::vector<Station> parseStations (const juce::var& json);
/** Si la dirección es una lista .pls/.m3u, devuelve la primera dirección de audio que contiene. Bloquea. */
juce::String resolvePlaylistUrl (const juce::String& url);
/** Lee la primera dirección de audio de un texto .pls o .m3u. */
juce::String firstUrlInPlaylist (const juce::String& text);

/**
    Recibe una emisora con ffmpeg (que reconecta solo si se corta) y la deja en un LiveStream que
    el plato lee sin bloqueos. Se crea en el hilo de mensajes; el hilo interno hace todo el trabajo.
*/
class Receiver : private juce::Thread
{
public:
    Receiver (const Station& s, double deviceSampleRate);
    ~Receiver() override;

    void start() { startThread(); }
    std::shared_ptr<LiveStream> stream;
    Station station;
    /** Estado legible («Conectando…», «En el aire», «Reconectando…», error). */
    juce::String status() const { const juce::ScopedLock sl (lock); return statusText; }
    std::atomic<bool> receiving { false };
    std::atomic<juce::int64> framesReceived { 0 };

private:
    void run() override;
    void setStatus (const juce::String& s) { const juce::ScopedLock sl (lock); statusText = s; }
    double sr;
    juce::CriticalSection lock;
    juce::String statusText;
    juce::ChildProcess* current = nullptr;
    juce::CriticalSection procLock;
};
} // namespace torna::radio
