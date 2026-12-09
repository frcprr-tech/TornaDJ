// TornaDJ — DVS en modo absoluto: lee la posición grabada en el disco de control.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Common.h"
#include <vector>

namespace torna
{
/**
    Los discos de control llevan, además del tono, un número que avanza con cada ciclo: una
    secuencia pseudoaleatoria (LFSR) cuyos bits se graban como la amplitud de cada ciclo del tono.
    Reconociendo los últimos N bits se sabe en qué ciclo exacto está la aguja, es decir, en qué
    segundo del disco: así funciona «dejar caer la aguja» en otra parte de la canción.
    Los datos de cada formato siguen la documentación pública del proyecto libre xwax.
*/
struct TimecodeFormat
{
    const char* id;
    const char* name;
    int resolution;          // ciclos por segundo a 33⅓ rpm (= frecuencia del tono)
    int bits;
    juce::uint32 seed, taps;
    int length, safe;        // ciclos grabados y último ciclo fiable
};

const std::vector<TimecodeFormat>& timecodeFormats();
int timecodeFormatIndex (const juce::String& id);

/** Un paso adelante / atrás de la secuencia. */
juce::uint32 timecodeFwd (juce::uint32 code, const TimecodeFormat& f);
juce::uint32 timecodeRev (juce::uint32 code, const TimecodeFormat& f);

/** Tabla «número → ciclo» de un formato (2^bits enteros: de 4 a 32 MB). Se crea fuera del hilo de audio. */
struct TimecodeLut
{
    int format = -1;
    std::vector<juce::int32> table;
    int collisions = 0;      // si es > 0, los datos del formato no forman una secuencia única
    static std::unique_ptr<TimecodeLut> build (int format);
    int lookup (juce::uint32 code) const { return code < table.size() ? table[code] : -1; }
};

/** Lector de posición en tiempo real (sin memoria dinámica). Prueba solo las cuatro formas de cablear el disco. */
class TimecodePosition
{
public:
    void reset();
    /** forwards: sentido físico del disco (lo da el lector de velocidad). Devuelve la posición en segundos del disco o -1. */
    double process (const float* L, const float* R, int n, double sampleRate, bool forwards, const TimecodeLut* lut, float speedFactor);
    int validBits() const { return best >= 0 ? v[(size_t) best].valid : 0; }
private:
    struct Variant
    {
        bool swap = false, polarity = false;
        bool secPositive = false, init = false;
        float ref = 0.0f;
        juce::uint32 bitstream = 0, timecode = 0;
        int valid = 0;
        double sinceBit = 0;   // muestras desde el último bit
    };
    std::array<Variant, 4> v {};
    int best = -1;
    float hpPrevL = 0, hpPrevR = 0, hpL = 0, hpR = 0;
};
} // namespace torna
