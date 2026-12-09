#include "TrackLoader.h"
#include "ToneEq.h"
#include "Analyzer.h"
#include "TagReader.h"
#include "../library/Library.h"
#include "../library/Health.h"
#include <juce_events/juce_events.h>

namespace torna
{
TrackLoader::TrackLoader (Library& lib, Callback cb)
    : juce::Thread ("TornaDJ carga"), library (lib), callback (std::move (cb))
{
    formats.registerBasicFormats();
    startThread (juce::Thread::Priority::high);
}

TrackLoader::~TrackLoader()
{
    signalThreadShouldExit();
    cancelCurrent.store (true);
    wake.signal();
    stopThread (5000);
}

void TrackLoader::load (int deck, const juce::File& file)
{
    const int gen = ++generation[(size_t) deck];
    {
        const juce::ScopedLock sl (lock);
        queue.erase (std::remove_if (queue.begin(), queue.end(), [deck] (const Request& r) { return r.deck == deck; }), queue.end());
        queue.push_back ({ deck, file, gen });
    }
    busy[(size_t) deck].store (true);
    wake.signal();
}

void TrackLoader::run()
{
    backgroundPriority (3);   // por debajo del audio, por encima del análisis en segundo plano
    while (! threadShouldExit())
    {
        Request req { -1, {}, 0 };
        {
            const juce::ScopedLock sl (lock);
            if (! queue.empty()) { req = queue.front(); queue.erase (queue.begin()); }
        }
        if (req.deck < 0) { wake.wait (500); continue; }

        auto stale = [&] { return threadShouldExit() || generation[(size_t) req.deck].load() != req.generation; };
        TrackData::Ptr t = new TrackData();
        juce::String error;
        t->file = req.file;

        // tiempos de cada etapa (van a rendimiento.log: «la canción tarda en cargar» se puede medir en el equipo del usuario)
        const double t0 = juce::Time::getMillisecondCounterHiRes();
        double tDecode = 0, tWave = 0, tAnalysis = 0;
        bool analysedNow = false;
        bool ok = analyzer::decodeFile (formats, req.file, t->audio, t->sampleRate, error, &cancelCurrent);
        const juce::String method = analyzer::lastDecodeMethod();
        tDecode = juce::Time::getMillisecondCounterHiRes() - t0;
        if (ok && ! stale())
        {
            t->numSamples = t->audio.getNumSamples();
            t->wavePerSecond = 150.0;
            const double w0 = juce::Time::getMillisecondCounterHiRes();
            t->wave = analyzer::computeWave (t->audio, t->sampleRate, t->wavePerSecond);
            tWave = juce::Time::getMillisecondCounterHiRes() - w0;
            const double a0 = juce::Time::getMillisecondCounterHiRes();

            LibEntry e = library.describe (req.file, formats);   // conserva valoración, cues y favorita
            if (! e.analyzed && ! stale())
            {
                e.analysis = analyzer::analyze (t->audio, t->sampleRate);
                e.analyzed = true;
                analysedNow = true;
            }
            if (e.analysis.sections.empty() && e.analysis.bpm > 0 && ! stale())
            {
                // análisis de antes de la versión 4.5: la estructura se calcula ahora (tarda un instante)
                const auto mono = analyzer::toMono (t->audio);
                e.analysis.sections = structure::detect (mono.data(), (int64_t) mono.size(), t->sampleRate, e.analysis.bpm, e.analysis.firstBeat);
            }
            e.duration = t->durationSeconds();
            // dónde empieza y acaba el sonido (el automix lo usa): ahora, mientras el audio está en coma flotante
            if (e.analysis.endSound <= 0 && t->numSamples > 0 && ! stale())
            {
                float s0 = 0, s1 = 0;
                analyzer::soundBounds (t->audio, t->sampleRate, s0, s1);
                e.analysis.startSound = s0; e.analysis.endSound = s1;
            }
            tAnalysis = juce::Time::getMillisecondCounterHiRes() - a0;
            if (! e.analysis.hasBands && ! stale())
            {
                // canciones analizadas antes de la 5.0.11: su balance por octavas se mide ahora (unos 100 ms)
                tone::Bands b {};
                if (tone::measureBands (t->audio, t->sampleRate, b)) { std::copy (b.begin(), b.end(), e.analysis.bands.begin()); e.analysis.hasBands = true; }
            }
            library.store (e);
            t->title = e.title; t->artist = e.artist;
            t->analysis = e.analysis;
            t->cues = e.cues;
            // salud del archivo: arreglos al sonar (canal invertido, desvío de continua), sin tocar el archivo
            if (e.health >= 0 && e.healthInfo.isNotEmpty() && t->audio.getNumChannels() > 1)
            {
                const auto rep = health::decode (e.healthInfo);
                if (rep.invertChannel) t->audio.applyGain (1, 0, t->audio.getNumSamples(), -1.0f);
                if (rep.dcL != 0 || rep.dcR != 0)
                    for (int c = 0; c < 2; ++c)
                    {
                        const float dc = c == 0 ? rep.dcL : rep.dcR;
                        auto* x = t->audio.getWritePointer (c);
                        for (int i = 0; i < t->audio.getNumSamples(); ++i) x[i] -= dc;
                    }
                t->healthFixed = rep.invertChannel || rep.dcL != 0 || rep.dcR != 0;
            }
            if (TrackData::compactInMemory().load() && ! stale()) t->makeCompact();
        }

        if (stale()) continue;
        {
            const auto ms = [] (double v) { return juce::String (juce::roundToInt (v)) + " ms"; };
            t->loadTiming = juce::String::fromUTF8 ("Carga de «") + req.file.getFileName() + juce::String::fromUTF8 ("»: ")
                            + ms (juce::Time::getMillisecondCounterHiRes() - t0)
                            + juce::String::fromUTF8 (" en total · abrir y decodificar ") + ms (tDecode) + " (" + method + ")"
                            + juce::String::fromUTF8 (" · onda ") + ms (tWave)
                            + juce::String::fromUTF8 (" · análisis y biblioteca ") + ms (tAnalysis)
                            + (analysedNow ? juce::String::fromUTF8 (" (analizada ahora)") : juce::String::fromUTF8 (" (análisis ya guardado)"))
                            + (ok ? juce::String() : juce::String::fromUTF8 (" · ERROR: ") + error);
        }
        busy[(size_t) req.deck].store (false);
        const int deck = req.deck, gen = req.generation;
        auto* self = this;
        std::weak_ptr<bool> alive = aliveToken;
        juce::MessageManager::callAsync ([self, alive, deck, gen, t, ok, error]
        {
            if (alive.lock() != nullptr && self->generation[(size_t) deck].load() == gen)
                self->callback (deck, ok ? t : nullptr, error);
        });
    }
}
} // namespace torna
