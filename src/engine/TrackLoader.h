#pragma once

#include "TrackData.h"
#include <functional>
#include <memory>

namespace torna
{
class Library;

/**
    Carga canciones en segundo plano: decodifica, calcula la forma de onda y el análisis
    (o lo recupera de la biblioteca) y entrega el resultado en el hilo de mensajes.
    Si se pide otra canción para el mismo plato mientras tanto, la anterior se descarta.
*/
class TrackLoader : private juce::Thread
{
public:
    using Callback = std::function<void (int deck, TrackData::Ptr track, juce::String error)>;

    TrackLoader (Library& lib, Callback cb);
    ~TrackLoader() override;

    void load (int deck, const juce::File& file);
    bool isBusy (int deck) const { return busy[(size_t) deck].load(); }

private:
    void run() override;

    struct Request { int deck; juce::File file; int generation; };
    Library& library;
    Callback callback;
    juce::CriticalSection lock;
    std::vector<Request> queue;
    std::array<std::atomic<int>, kNumDecks> generation {};
    std::array<std::atomic<bool>, kNumDecks> busy {};
    std::atomic<bool> cancelCurrent { false };
    juce::WaitableEvent wake;
    juce::AudioFormatManager formats;
    std::shared_ptr<bool> aliveToken = std::make_shared<bool> (true);
};
} // namespace torna
