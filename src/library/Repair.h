// TornaDJ — «Intentar reparar» desde la salud de las canciones: decide qué herramienta sirve para cada problema,
// prepara la versión reparada (sin tocar el original), la guarda al lado y aparta el original en un lugar seguro
// para poder volver atrás. Lo que no tiene arreglo se dice con claridad y con qué hacer en su lugar.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Health.h"
#include "Library.h"
#include "../engine/Restore.h"

namespace torna::repair
{
/** Qué se puede hacer con una canción (cada parte se puede apagar en la ventana). */
struct Plan
{
    bool tags = false;          // letras dañadas en las etiquetas
    bool declick = false;       // chasquidos
    bool decrackle = false;     // crepitado (muchos chasquidos seguidos)
    bool declip = false;        // saturación
    bool dc = false;            // desvío de continua (se guarda corregido)
    bool invertRight = false;   // canal invertido
    bool fillSilentChannel = false;   // un canal no suena: se copia el otro
    float clickSens = 50;       // 0-100
    float crackle = 40;         // 0-100
    juce::StringArray can;      // lo que se va a arreglar (en palabras)
    juce::StringArray cannot;   // lo que no tiene arreglo, con qué hacer en su lugar

    bool audio() const { return declick || decrackle || declip || dc || invertRight || fillSilentChannel; }
    bool any() const { return audio() || tags; }
};

/** Plan a partir del informe de salud guardado y de los datos de la canción. */
Plan plan (const health::Report& r, const LibEntry& e);

/** Ajustes del taller de restauración para un plan (sin igualar volumen: la canción conserva su nivel). */
restore::Settings settingsFor (const Plan& p);

/** Aplica el plan al audio (estéreo). `removed` recibe lo quitado. Devuelve false si se canceló. */
bool apply (juce::AudioBuffer<float>& audio, double sampleRate, const Plan& p, restore::Report& rep,
            juce::AudioBuffer<float>* removed = nullptr, restore::Progress progress = {}, restore::Cancel cancel = {});

/** Etiquetas corregidas (vacío si no hay nada que cambiar). */
juce::StringPairArray fixedTags (const LibEntry& e);

/** Dónde se guarda la reparada: al lado del original, «nombre (reparada).ext», sin pisar nada. */
juce::File destinationFor (const juce::File& source);
/** Carpeta donde se apartan los originales (fuera de tus carpetas de música, para que no vuelvan a entrar). */
juce::File originalsFolder();

/** Un arreglo hecho, para poder volver atrás. */
struct Record { juce::String original, backup, repaired; juce::int64 when = 0; };
std::vector<Record> records();
bool findRecord (const juce::String& repairedPath, Record& out);

/**
    Repara un archivo de principio a fin: decodifica, aplica el plan, guarda la reparada al lado, mueve el original
    a originalsFolder() y cambia la ruta en la biblioteca (con sus puntos, listas y valoración). Si el plan solo
    toca etiquetas, se corrigen en el mismo archivo (el sonido no cambia). Bloquea: llamar desde un hilo.
    `newPath` recibe la ruta que queda en uso.
*/
bool repairFile (Library& lib, const LibEntry& e, const Plan& p, juce::String& newPath, juce::String& error,
                 restore::Report* rep = nullptr, const std::atomic<bool>* cancel = nullptr);

/** Guarda una reparada ya calculada (la que se escuchó en la ventana). Bloquea. */
bool commit (Library& lib, const LibEntry& e, const Plan& p, const juce::AudioBuffer<float>& repaired, double sampleRate,
             juce::String& newPath, juce::String& error);

/** Vuelve al original: lo devuelve a su sitio, cambia la ruta en la biblioteca y manda la reparada a la papelera. */
bool undo (Library& lib, const juce::String& repairedPath, juce::String& restoredPath, juce::String& error);
} // namespace torna::repair
