#pragma once

#include "../engine/Common.h"

namespace torna::presets
{
/**
    Presets de controladoras: TornaDJ entiende las asignaciones libres de Mixxx (.midi.xml, más de
    doscientas controladoras de Pioneer, Hercules, Numark, Reloop, Denon, Behringer, Traktor…) y las
    traduce a sus propias acciones. Las asignaciones que en Mixxx dependen de un programa (script)
    se traducen cuando el nombre de la función deja claro qué hacen (jog, play, cue…).
*/
struct Entry
{
    int deck = -1;              // 0-3, o -1 para controles generales
    juce::String action;        // play, cue, sync, loop, loop_halve, loop_double, hot1-hot4, keylock, pfl, fx,
                                // volume, gain, eq_high, eq_mid, eq_low, filter, pitch, fx_mix, jog,
                                // crossfader, master, cue_mix, head_vol
    int channel = 0, type = 0, number = 0;   // type 0 = nota, 1 = CC
    bool invert = false;
    bool fromScript = false;
};

struct Preset
{
    juce::String name, author, description, file;
    std::vector<Entry> entries;
    int skipped = 0;            // controles que TornaDJ no tiene (efectos avanzados, biblioteca, samplers…)
};

/** Lee un .midi.xml de Mixxx. */
Preset parseMixxx (const juce::String& xmlText, const juce::String& fileName = {});
/** Exporta / importa la asignación propia de TornaDJ (para compartirla). */
juce::String toTornaJson (const Preset&);
Preset fromTornaJson (const juce::String&);

/** Presets que hay en este equipo (Mixxx instalado, Flatpak, ~/.mixxx y los descargados por TornaDJ). */
struct Available { juce::String name; juce::File file; juce::String url; bool local = true; };
std::vector<Available> localPresets();
/** Carpeta de los presets descargados. */
juce::File downloadDirectory();
/** Catálogo en línea (repositorio libre de Mixxx en GitHub). Bloquea. */
std::vector<Available> onlineCatalogue (juce::String& error);
/** Nombre legible a partir del nombre de archivo («Pioneer-DDJ-400.midi.xml» → «Pioneer DDJ 400»). */
juce::String prettyName (const juce::String& fileName);
/** Puntuación de parecido entre el nombre de una controladora conectada y un preset. */
int matchScore (const juce::String& deviceName, const juce::String& presetName);
} // namespace torna::presets
