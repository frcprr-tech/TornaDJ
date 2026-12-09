#pragma once

#include "Common.h"

namespace torna
{
/** Parte de una canción: intro, estrofa, subida, coro/drop, puente u outro. */
struct Section
{
    enum Kind { Intro = 0, Verse, Build, Chorus, Break, Outro, Count };
    double start = 0, end = 0;   // segundos
    int kind = Verse;
};

namespace structure
{
/**
    Estructura por frases musicales. Con el tempo y la rejilla se mide cada compás (volumen, graves,
    agudos); las frases de 8 compases que suenan parecido se agrupan en una parte, y cada parte se
    nombra por su energía y su lugar: lo suave del principio es la intro, lo más fuerte el coro o el
    drop, lo suave entre partes fuertes el puente, la subida antes de un coro, y lo del final el outro.
*/
std::vector<Section> detect (const float* mono, int64_t n, double sampleRate, double bpm, double firstBeat);

juce::String name (int kind);
juce::String encode (const std::vector<Section>&);
std::vector<Section> decode (const juce::String&);

/**
    Dónde empezar a mezclar para hacerlo «en frase»: al empezar el outro, o en el último cambio de
    frase (cada 8 compases) que deja terminar la mezcla antes del final. Devuelve -1 si no hay rejilla.
    Tiempos en segundos de la canción.
*/
double phraseMixStart (const std::vector<Section>& s, double bpm, double firstBeat, double endAt, double fadeSeconds);
/** Primer comienzo de compás en o después de «t». */
double nextDownbeat (double bpm, double firstBeat, double t);
} // namespace structure
} // namespace torna
