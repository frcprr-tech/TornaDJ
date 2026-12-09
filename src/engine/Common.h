#pragma once

#include <juce_core/juce_core.h>
#include <juce_audio_basics/juce_audio_basics.h>
#if JUCE_LINUX
 #include <sys/resource.h>
 #include <sys/syscall.h>
 #include <unistd.h>
#endif
#include <juce_audio_formats/juce_audio_formats.h>
#include "Platform.h"
#include <atomic>
#include <array>
#include <cmath>
#include <vector>

namespace torna
{
constexpr int kNumDecks   = 4;   // A y B siempre; C y D en el modo de 4 platos
/** Letra del plato (A, B, C, D). */
inline const char* deckLetter (int d) { static const char* l[] = { "A", "B", "C", "D" }; return l[d & 3]; }
constexpr int kNumHotcues = 8;
constexpr int kMaxBlock   = 1024;   // el motor procesa en trozos de como máximo este tamaño

constexpr float kPi = 3.14159265358979323846f;

template <typename T> inline T clampv (T v, T lo, T hi) { return v < lo ? lo : (v > hi ? hi : v); }

inline float dbToGain (float db) { return std::pow (10.0f, db * 0.05f); }
inline float gainToDb (float g)  { return g > 1.0e-9f ? 20.0f * std::log10 (g) : -180.0f; }

/** Evita números desnormalizados en filtros con realimentación. */
inline float undenorm (float x) { return std::abs (x) < 1.0e-20f ? 0.0f : x; }

/** Suavizado exponencial de un parámetro (sin reservas de memoria, apto para tiempo real). */
struct OnePole
{
    float value = 0.0f, target = 0.0f, coef = 0.0f;
    void setTime (double sampleRate, double ms) { coef = (float) std::exp (-1.0 / (sampleRate * ms * 0.001)); }
    void reset (float v) { value = target = v; }
    float next() { value = target + (value - target) * coef; return value; }
    bool isSmoothing() const { return std::abs (value - target) > 1.0e-5f; }
};

/** Máximo atómico (para medidores de nivel que se leen desde la interfaz). */
inline void atomicMax (std::atomic<float>& a, float v)
{
    float old = a.load (std::memory_order_relaxed);
    while (v > old && ! a.compare_exchange_weak (old, v, std::memory_order_relaxed)) {}
}

/** Tamaños de loop en tiempos de compás. */
constexpr std::array<double, 9> kLoopSizes { 0.125, 0.25, 0.5, 1.0, 2.0, 4.0, 8.0, 16.0, 32.0 };
constexpr int kDefaultLoopIndex = 5;

/** Nombre de una tonalidad (0-11 mayores desde Do, 12-23 menores) en notación estándar y Camelot. */
juce::String keyName (int keyIndex);
juce::String keyCamelot (int keyIndex);
} // namespace torna

namespace torna
{
/** Baja la prioridad del hilo actual (nice 0-19) para que el hilo de audio nunca se quede sin CPU.
    En Linux «nice» es por hilo, y los procesos que lance este hilo (ffmpeg, demucs) la heredan.
    Subir la prioridad no requiere permisos de administrador; bajarla de nuevo, sí: por eso solo se usa
    en hilos de trabajo en segundo plano. */
inline void backgroundPriority (int niceLevel)
{
   #if JUCE_LINUX
    const auto tid = (id_t) syscall (SYS_gettid);
    if (getpriority (PRIO_PROCESS, tid) < niceLevel) setpriority (PRIO_PROCESS, tid, niceLevel);
   #else
    platform::lowerThreadPriority (niceLevel);
   #endif
}

/** juce::Thread::launch con prioridad de segundo plano. */
template <typename Fn>
void launchBackground (Fn&& fn, int niceLevel = 12)
{
    juce::Thread::launch ([f = std::forward<Fn> (fn), niceLevel]() mutable { backgroundPriority (niceLevel); f(); });
}
} // namespace torna
