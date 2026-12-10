// TornaDJ — atajos de teclado: una sola tabla para la ayuda (F1), Ctrl+K, los globos de ayuda y el manual.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <juce_core/juce_core.h>
#include <vector>

namespace torna
{
struct Shortcut
{
    const char* keys;    // como se escribe en pantalla
    const char* group;   // Plato A, Plato B, Mezcla, Automix, Vista, Programa
    const char* what;
};

/** Todos los atajos. Las letras solas no funcionan mientras escribes en un buscador (ahí escriben). */
inline const std::vector<Shortcut>& shortcuts()
{
    static const std::vector<Shortcut> list {
        { "Q",            "Plato A", "Play / pausa" },
        { "W",            "Plato A", "CUE (mantener pulsada para escuchar desde el punto)" },
        { "E",            "Plato A", "SYNC: igualar tempo y golpes con el otro plato (otra vez antes de 3 s: deshacer)" },
        { "R",            "Plato A", "Loop del largo elegido (activar / quitar)" },
        { "A / S",        "Plato A", "Tempo −0,1 % / +0,1 % (con Mayús: tempo a 0 %)" },
        { "D",            "Plato A", "Auriculares (CUE del mezclador) encendido / apagado" },
        { "1 2 3 4",      "Plato A", "Hot cues 1-4 (Mayús + número: borrarlo)" },
        { "P",            "Plato B", "Play / pausa" },
        { "O",            "Plato B", "CUE (mantener pulsada para escuchar desde el punto)" },
        { "I",            "Plato B", "SYNC (otra vez antes de 3 s: deshacer)" },
        { "U",            "Plato B", "Loop del largo elegido (activar / quitar)" },
        { "K / L",        "Plato B", "Tempo −0,1 % / +0,1 % (con Mayús: tempo a 0 %)" },
        { "J",            "Plato B", "Auriculares (CUE del mezclador) encendido / apagado" },
        { "7 8 9 0",      "Plato B", "Hot cues 1-4 (Mayús + número: borrarlo)" },
        { "Z / M",        "Plato B", "Con 4 platos: Z cambia A↔C y M cambia B↔D" },
        { "← / →",        "Mezcla",  "Crossfader a la izquierda / derecha" },
        { "↓",            "Mezcla",  "Crossfader al centro" },
        { "Ctrl+← / Ctrl+→", "Mezcla", "Cargar la canción elegida en la lista en el plato A / B" },
        { "Espacio",      "Mezcla",  "Pausar / seguir la música que suena (sin buscar en qué plato)" },
        { "Ctrl+R",       "Mezcla",  "Grabar la mezcla (REC) / parar" },
        { "Ctrl+M",       "Automix", "Encender / apagar el automix" },
        { "Ctrl+N",       "Automix", "Saltar a la siguiente canción (mezcla corta de 3 s)" },
        { "Ctrl+B",       "Automix", "Volver a la canción anterior (o al principio de la que suena)" },
        { "Ctrl+L",       "Vídeo",   "Letra en el vídeo: mostrar / ocultar" },
        { "Alt+← / Alt+→", "Vídeo",   "Letra de la canción que suena 50 ms antes / después (se guarda)" },
        { "Ctrl+J",       "Vídeo",   "Modo karaoke (letra y sin voz): encender / apagar" },
        { "Ctrl+1 … Ctrl+5", "Vista", "Vistas: 1 Clásica · 2 Pro · 3 Karaoke · 4 Escenario · 5 Táctil" },
        { "Ctrl+6",       "Vista",   "Mi vista (la que creaste con el editor)" },
        { "Ctrl+E",       "Vista",   "Editor de vista: mover y cambiar el tamaño de los paneles" },
        { "F11",          "Vista",   "Pantalla completa / ventana" },
        { "Ctrl+K",       "Programa", "Buscar una canción o cualquier acción (paleta de comandos)" },
        { "Ctrl+F",       "Programa", "Ir al buscador de la biblioteca" },
        { "Supr",         "Programa", "Quitar de la biblioteca (en una lista tuya: de la lista)" },
        { "Mayús+Supr",   "Programa", "Eliminar del disco (a la papelera; pregunta antes)" },
        { "Ctrl+,",       "Programa", "Ajustes" },
        { "Ctrl+I",       "Programa", "Actividad: tareas en segundo plano y avisos" },
        { "Ctrl+T",       "Programa", "Lista de comprobación antes del evento" },
        { "F1",           "Programa", "Ayuda rápida con todos los atajos" },
        { "Esc",          "Programa", "Cerrar la ayuda, la búsqueda o salir de la pantalla completa" },
        { "⏯ ⏭ ⏮",        "Programa", "Teclas multimedia del teclado: pausa/sigue, siguiente y anterior del automix" },
    };
    return list;
}

/** Texto de atajo de una acción (para los globos de ayuda): "" si no tiene. */
inline juce::String shortcutFor (const char* group, const char* whatStartsWith)
{
    for (const auto& s : shortcuts())
        if (juce::String (s.group) == group && juce::String::fromUTF8 (s.what).startsWith (juce::String::fromUTF8 (whatStartsWith)))
            return juce::String::fromUTF8 (s.keys);
    return {};
}
} // namespace torna
