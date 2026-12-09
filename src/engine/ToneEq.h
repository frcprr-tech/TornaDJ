// TornaDJ — ecualización por curvas: medir el balance de una canción en 10 bandas de octava, calcular la
// corrección hacia una curva objetivo (la de su género) con límites seguros y aplicarla en tiempo real o al
// guardar un archivo. También el limitador de pico real (true peak) para los archivos procesados.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <array>
#include <cmath>

namespace torna::tone
{
constexpr int kBands = 10;
/** Centros de banda (Hz): 31, 63, 125, 250, 500, 1k, 2k, 4k, 8k y 16k. */
constexpr float kCentres[kBands] = { 31.25f, 62.5f, 125.0f, 250.0f, 500.0f, 1000.0f, 2000.0f, 4000.0f, 8000.0f, 16000.0f };
using Bands = std::array<float, kBands>;

/** Nombre corto de una banda («31», «1k», «16k»). */
juce::String bandName (int i);

/** Balance espectral medio de las partes con música, en dB por banda de octava, relativo a la media de
    250 Hz – 4 kHz (no depende del volumen). Devuelve false si el audio es muy corto o está en silencio. */
bool measureBands (const juce::AudioBuffer<float>& audio, double sampleRate, Bands& out);

/** Cómo se corrige: cuánto acercar (0-1), tope por banda, zona muerta (lo que ya está cerca no se toca) e
    inclinación global de gusto (dB por octava alrededor de 1 kHz: + más brillante, − más cálido). */
struct Settings
{
    float strength = 0.6f;
    float limitDb = 4.0f;
    float deadzoneDb = 1.0f;
    float tiltDb = 0.0f;
};

/** Ganancia de cada banda (dB) para acercar `song` a `target` (+ `offset`, los retoques del usuario). Se
    suaviza entre bandas vecinas para no crear picos y nunca pasa de ±limitDb. */
Bands correction (const Bands& song, const Bands& target, const Bands& offset, const Settings& s);

/** Promedio de varios balances (crear una curva con canciones de referencia). */
Bands average (const std::vector<Bands>& v);

/** Respuesta del ecualizador (dB) en una frecuencia: para dibujar la curva. */
float responseDb (const Bands& gainsDb, float hz, double sampleRate = 48000.0);

/** Ecualizador gráfico estéreo de 10 bandas (filtros de pico, Q≈1,4). Los cambios de ganancia se aplican
    suavemente (sin clics). Sin memoria dinámica: apto para el hilo de audio. */
class GraphicEq
{
public:
    void prepare (double sampleRate);
    void reset();
    /** Ganancias objetivo (dB). Se puede llamar en cada bloque: solo recalcula si cambian. */
    void setTarget (const Bands& db) { target = db; }
    void process (float* L, float* R, int n);
    /** Procesa un búfer entero (archivos). */
    void processBuffer (juce::AudioBuffer<float>& b);
    bool isFlat() const;

private:
    struct Bq { float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0; float zl1 = 0, zl2 = 0, zr1 = 0, zr2 = 0; };
    void design();
    double sr = 48000.0;
    Bands target {}, current {};
    std::array<Bq, kBands> f {};
    bool designed = false;
};

/** Pico real (dBTP) con sobremuestreo ×4: los picos entre muestras que saturan los conversores y el MP3. */
float truePeakDb (const juce::AudioBuffer<float>& b, double sampleRate);

/** Limitador de pico real para archivos: anticipación de 5 ms, ataque suave y liberación de 80 ms. Deja
    todo por debajo de `ceilingDb` (dBTP) sin distorsión audible. */
void truePeakLimit (juce::AudioBuffer<float>& b, double sampleRate, float ceilingDb = -1.0f);
} // namespace torna::tone
