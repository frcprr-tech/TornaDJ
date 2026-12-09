#pragma once

#include "TrackData.h"

namespace torna::analyzer
{
/** Decodifica un archivo completo a estéreo flotante. Devuelve false (y un mensaje) si falla. */
/** Cómo se decodificó la última canción en este hilo: «librerías de FFmpeg», «ffmpeg (programa aparte)» o «JUCE». */
juce::String lastDecodeMethod();

bool decodeFile (juce::AudioFormatManager& formats, const juce::File& file,
                 juce::AudioBuffer<float>& out, double& sampleRate, juce::String& error,
                 const std::atomic<bool>* cancel = nullptr);

/** Forma de onda resumida en 3 bandas (graves / medios / agudos). */
std::vector<WaveBin> computeWave (const juce::AudioBuffer<float>& audio, double sampleRate, double binsPerSecond);

/** Tempo y rejilla: devuelve false si no hay un ritmo claro. */
bool detectBeat (const float* mono, int64_t n, double sampleRate, double& bpm, double& firstBeat);

/** Rejilla variable: sigue cada golpe por la canción. Devuelve true (y los golpes) solo si el tempo cambia de verdad. */
bool detectVariableGrid (const float* mono, int64_t n, double sampleRate, double bpm, double firstBeat, std::vector<double>& beats);

/** Tonalidad por cromagrama + perfiles tonales. Devuelve 0-23 o -1. */
int detectKey (const float* mono, int64_t n, double sampleRate);

/** Ganancia sugerida (dB) para que todas las canciones suenen a un nivel parecido. */
float suggestGainDb (const float* mono, int64_t n, double sampleRate);
/** Sonoridad integrada (EBU R128 / ITU-R BS.1770-4, ponderación K y doble puerta), pico y balance tonal. */
struct Loudness { float lufs = -70.0f, peakDb = -100.0f, toneLow = 0.0f, toneHigh = 0.0f; bool valid = false; };
Loudness measureLoudness (const juce::AudioBuffer<float>& audio, double sampleRate);
/** Sonoridad de referencia: -14 LUFS (la de Spotify/YouTube); con la ganancia queda margen para el limitador. */
constexpr float kTargetLufs = -14.0f;
float gainForLoudness (const Loudness& l);
/** Dónde empieza y termina de verdad la música (sin el silencio, pero sin cortar colas suaves ni intros en piano). */
void soundBounds (const juce::AudioBuffer<float>& audio, double sampleRate, float& start, float& end);

/** Ejecuta todos los análisis (menos la forma de onda). */
float estimateEnergy (double bpm, float gainDb);
TrackAnalysis analyze (const juce::AudioBuffer<float>& audio, double sampleRate);

/** Mezcla a mono (útil para los análisis). */
std::vector<float> toMono (const juce::AudioBuffer<float>& audio);
} // namespace torna::analyzer
