// TornaDJ — el sonido de otra aplicación (Spotify, el navegador, YouTube…) como un plato más.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <juce_core/juce_core.h>
#include <vector>

namespace torna::appaudio
{
/**
    En Linux con PipeWire o PulseAudio: TornaDJ crea una salida virtual «TornaDJ entrada», lleva allí
    el sonido de la aplicación elegida (deja de oírse directamente) y lo recibe en un plato como si
    fuera una radio. Sin forma de onda ni BPM (es sonido en directo), pero con EQ, filtro, efectos,
    crossfader y grabación. Al devolverla, la aplicación vuelve a sonar por los altavoces.
*/
struct App { int id = -1; juce::String name, media, binary; };

/** Aplicaciones que están sonando ahora (excepto TornaDJ). */
std::vector<App> playing();
/** Interpreta la salida de «pactl list sink-inputs» (separado para las pruebas). */
std::vector<App> parsePactl (const juce::String& text);
/** Prepara la salida virtual y lleva allí la aplicación. Devuelve la fuente para FFmpeg («pulse:…») o vacío. */
juce::String capture (const App& a, juce::String& error);
/** Devuelve todas las aplicaciones capturadas a la salida normal y quita la salida virtual. */
void releaseAll();
constexpr const char* kSinkName = "tornadj_entrada";
bool available();
} // namespace torna::appaudio
