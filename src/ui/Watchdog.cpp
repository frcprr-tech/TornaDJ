// TornaDJ — vigilante de rendimiento. AGPLv3.
#include "Watchdog.h"
#include "../engine/AppAudio.h"
#include "engine/Platform.h"
#include <iostream>

namespace torna
{
namespace
{
juce::int64 rssKb() { return platform::processMemoryKb(); }
double cpuSeconds() { return platform::processCpuSeconds(); }
}

Watchdog::Watchdog (const juce::File& f, juce::AudioDeviceManager& d) : juce::Thread ("TornaDJ vigilante"), log (f), devices (d)
{
    beat();
    uiThread = platform::captureCurrentThread();   // se crea en el hilo de la interfaz
    log.getParentDirectory().createDirectory();
    if (log.getSize() > 1024 * 1024) log.moveFileTo (log.withFileExtension ("log.1"));
    write ("--- TornaDJ " + juce::String (TORNADJ_VERSION) + " · " + juce::SystemStats::getOperatingSystemName() + " · "
           + juce::SystemStats::getCpuModel() + " (" + juce::String (juce::SystemStats::getNumCpus()) + " hilos) · "
           + juce::String (juce::SystemStats::getMemorySizeInMegabytes()) + " MB de RAM");
    // ¿la vez anterior se cerró bien? Mientras TornaDJ está abierto existe la marca «registro-abierto»;
    // al cerrarse bien se borra. Si sigue ahí, TornaDJ se cayó (o se apagó el equipo) y se anota.
    const auto mark = log.getSiblingFile ("registro-abierto");
    if (mark.existsAsFile())
        write (juce::String::fromUTF8 ("CIERRE INESPERADO: la vez anterior TornaDJ no se cerró bien (se cayó, se forzó el cierre o se apagó el equipo). "
                                       "Última señal: ") + mark.getLastModificationTime().formatted ("%Y-%m-%d %H:%M:%S")
               + juce::String::fromUTF8 (". En Linux, «coredumpctl list | grep -i torna» dice si fue una caída."));
    mark.replaceWithText (juce::String (TORNADJ_VERSION));
    startThread (juce::Thread::Priority::low);
}

Watchdog::~Watchdog()
{
    stopThread (2000);
    write (juce::String::fromUTF8 ("TornaDJ se cerró bien"));
    log.getSiblingFile ("registro-abierto").deleteFile();
}

void LoadStages::mark (const char* stage)
{
    const double now = juce::Time::getMillisecondCounterHiRes();
    const double ms = now - last;
    last = now;
    if (ms < 80.0) return;
    const auto line = juce::String::fromUTF8 ("carga lenta «") + name + "»: " + juce::String::fromUTF8 (stage) + " " + juce::String ((int) ms) + " ms";
    if (juce::SystemStats::getEnvironmentVariable ("TORNADJ_LOADPROFILE", {}).isNotEmpty()) std::cout << line << std::endl;
    if (wd != nullptr) wd->note (line);
}

void Watchdog::setContext (const juce::String& what) { const juce::ScopedLock sl (lock); context = what; }

void Watchdog::write (const juce::String& line)
{
    log.appendText (juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H:%M:%S  ") + line + "\n", false, false, "\n");
}

void Watchdog::run()
{
    bool inStall = false;
    double stallStart = 0;
    int lastXruns = -1;
    double nextMinute = juce::Time::getMillisecondCounterHiRes() + 60000.0;
    int lateSum = 0, lateLines = 0;
    float lateWorst = 0;
    double lateSince = 0, lastAppsCheck = -1.0e9;
    double lastCpu = cpuSeconds(), lastCpuAt = juce::Time::getMillisecondCounterHiRes();
    while (! threadShouldExit())
    {
        wait (50);   // cada 50 ms: así se ven también los tirones cortos (los platos que «se paran» un momento)
        const double now = juce::Time::getMillisecondCounterHiRes();
        const double age = now - lastBeat.load();
        if (! inStall && age > 250.0) { inStall = true; stallStart = lastBeat.load(); stacks.clear(); }
        // durante el bloqueo, mira qué está haciendo el hilo de la interfaz (Windows y Linux): así se sabe la causa
        // (al principio, y también a los 3 y 8 s: en un congelón largo lo que importa es dónde se quedó)
        static const double at[] = { 230.0, 450.0, 900.0, 3000.0, 8000.0 };
        if (inStall && stacks.size() < 5 && age > at[stacks.size()])
        {
            const auto st = platform::sampleThreadStack (uiThread);
            if (st.isNotEmpty()) stacks.add (st);
        }
        if (inStall && age < 200.0)
        {
            inStall = false;
            ++stalls;
            juce::String ctx; { const juce::ScopedLock sl (lock); ctx = context; }
            const double ms = now - stallStart;
            // de 250 a 500 ms: un «tirón» (se ve como platos u ondas que se paran un instante); más: un bloqueo
            write ((ms < 500.0 ? juce::String::fromUTF8 ("TIRÓN de la interfaz: ") : juce::String ("BLOQUEO de la interfaz: ")) + juce::String ((int) ms) + " ms" + (ctx.isNotEmpty() ? " (mientras: " + ctx + ")" : juce::String())
                   + " · RAM " + juce::String (rssKb() / 1024) + " MB");
            for (auto& st : stacks) write ("   pila: " + st);
            for (auto& st : stacks)
                if (st.contains ("d2d1.dll") || st.contains ("dxgi.dll") || st.contains ("d3d11.dll")) { ++gpuStalls; break; }
        }
        // cortes de audio: la tarjeta cuenta los «xruns» (el audio no llegó a tiempo)
        if (auto* dev = devices.getCurrentAudioDevice())
        {
            const int x = dev->getXRunCount();
            if (x >= 0)
            {
                if (lastXruns >= 0 && x > lastXruns)
                    write ("CORTE de audio (xrun): " + juce::String (x - lastXruns) + " · total " + juce::String (x) + " · búfer "
                           + juce::String (dev->getCurrentBufferSizeSamples()) + " muestras a " + juce::String ((int) dev->getCurrentSampleRate()) + " Hz");
                lastXruns = x;
            }
        }
        // llamadas de audio que llegaron tarde (el sistema de sonido se atrasó: suele oírse como un tropiezo)
        if (auto* eng = engine.load())
        {
            // Se juntan en una línea cada 10 s (antes, una línea cada décima de segundo: cientos de líneas iguales) y,
            // la primera vez, se anota qué otras aplicaciones tienen sonido: un reproductor externo (el navegador,
            // un programa olvidado) que cambia el ritmo de PipeWire es la causa más común de estos tropiezos.
            const int late = eng->lateCallbacks.exchange (0);
            if (late > 0)
            {
                lateSum += late;
                lateWorst = juce::jmax (lateWorst, eng->worstLateMs.exchange (0.0f));
                if (lateSince <= 0) lateSince = now;
            }
            if (lateSum > 0 && (now - lateSince >= 10000.0 || lateLines == 0))
            {
                juce::String ctx; { const juce::ScopedLock sl (lock); ctx = nowPlaying; }
                juce::String others;
               #if JUCE_LINUX
                if (now - lastAppsCheck > 60000.0)
                {
                    lastAppsCheck = now;
                    juce::StringArray names;
                    for (const auto& a : appaudio::playing()) names.addIfNotAlreadyThere (a.name);
                    others = names.isEmpty() ? juce::String::fromUTF8 (" · ninguna otra aplicación con sonido")
                                             : juce::String::fromUTF8 (" · otras aplicaciones con sonido: ") + names.joinIntoString (", ");
                }
               #endif
                const double secs = lateLines == 0 ? 0.0 : (now - lateSince) / 1000.0;
                write (juce::String::fromUTF8 ("AUDIO RETRASADO: ") + juce::String (lateSum) + juce::String::fromUTF8 (" vez/veces")
                       + (secs > 0 ? juce::String::fromUTF8 (" en ") + juce::String ((int) std::round (secs)) + " s" : juce::String())
                       + ", el peor " + juce::String ((int) lateWorst) + " ms (búfer " + juce::String (eng->lastBufferMs.load(), 1) + " ms)"
                       + (ctx.isNotEmpty() ? juce::String::fromUTF8 (" · sonaba «") + ctx + "»" : juce::String()) + others);
                lateSum = 0; lateWorst = 0; lateSince = now; ++lateLines;
            }
            if (lateSum == 0 && lateSince > 0 && now - lateSince > 30000.0) { lateSince = 0; lateLines = 0; }   // se calmó: la próxima vez, aviso inmediato
        }
        if (now >= nextMinute)
        {
            nextMinute = now + 60000.0;
            log.getSiblingFile ("registro-abierto").setLastModificationTime (juce::Time::getCurrentTime());
            const double c = cpuSeconds();
            const double pct = (c - lastCpu) / juce::jmax (0.001, (now - lastCpuAt) / 1000.0) * 100.0 / juce::jmax (1, juce::SystemStats::getNumCpus());
            lastCpu = c; lastCpuAt = now;
            const int frames = beats.exchange (0);
            write ("memoria " + juce::String (rssKb() / 1024) + " MB · CPU " + juce::String (pct, 1) + " % del equipo · interfaz "
                   + juce::String (frames / 60.0, 1) + " fotogramas/s");
            if (log.getSize() > 1024 * 1024) { log.moveFileTo (log.withFileExtension ("log.1")); write ("(registro rotado)"); }
        }
    }
}
}
