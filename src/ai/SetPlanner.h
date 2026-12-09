#pragma once

#include "../library/Library.h"

namespace torna::setplan
{
/** Un tramo del set: cuánto dura, cómo va la energía y qué géneros. */
struct Segment
{
    double minutes = 30;
    float energyFrom = 5, energyTo = 5;      // 1-10
    juce::StringArray genres;                 // vacío = cualquiera
    double bpmMin = 0, bpmMax = 0;
    juce::String label;
};

struct Plan
{
    juce::String title;
    std::vector<Segment> segments;
    juce::StringArray exclude;               // géneros o palabras que no deben sonar («despecho»)
    juce::StringArray artists;               // artistas que se quieren
    int yearFrom = 0, yearTo = 0;
    bool harmonic = true;
    juce::String source;                     // «IA local (modelo)» o «intérprete propio»
    double totalMinutes() const { double t = 0; for (auto& s : segments) t += s.minutes; return t; }
};

/** Intérprete propio en español (no necesita IA): duración, tipo de evento, géneros, «nada de…», «sube», «termina suave»… */
Plan parseSpanish (const juce::String& request, const juce::StringArray& libraryGenres = {});

/** Lo que se le pide a la IA local: que devuelva el plan en JSON (nunca nombres de canciones). */
juce::String promptFor (const juce::String& request, const juce::StringArray& libraryGenres);
/** Plan a partir de la respuesta JSON de la IA (tolerante con campos que falten). */
Plan fromJson (const juce::var& v);

/** Una canción elegida para el set. */
struct Pick
{
    LibEntry e;
    double at = 0;            // minuto en el que entra
    float energy = 0;
    juce::String why;
};

/**
    Construye el set con TU biblioteca (nunca inventa canciones): sigue la curva de energía,
    respeta géneros y exclusiones, encadena tonos compatibles y tempos cercanos, evita repetir
    artista seguido y prefiere tus favoritas y mejor valoradas. «notes» explica lo que no se pudo cumplir.
*/
std::vector<Pick> build (const std::vector<LibEntry>& library, const Plan& plan, juce::StringArray& notes, int seed = 1);

/** Pide el plan a Ollama (IA local). Devuelve false si no está o no responde. Bloquea. */
/** Nombres de los modelos en la respuesta de /api/tags. */
juce::StringArray ollamaModelNames (const juce::var& tags);
bool ollamaHasModel (const juce::StringArray& names, const juce::String& model);
bool askOllama (const juce::String& url, const juce::String& model, const juce::String& request,
                const juce::StringArray& libraryGenres, Plan& out, juce::String& error);

juce::String normalize (const juce::String&);
/** Grupo de un género («Reguetón», «reggaeton», «Urbano» → «reggaeton»). Sin grupo conocido: el género normalizado. */
juce::String genreGroup (const juce::String& genre);
} // namespace torna::setplan
