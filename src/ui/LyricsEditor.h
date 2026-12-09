// TornaDJ — escribir o corregir la letra de una canción (LRC o texto normal)
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Ui.h"

namespace torna::lyricsedit
{
/** Convierte el texto escrito en LRC: las líneas con [mm:ss.xx] se dejan como están; si ninguna lleva tiempo,
    se reparten a lo largo de la canción (del 8 % al 95 % de 'duration'). Las líneas vacías se ignoran. */
juce::String toLrc (const juce::String& text, double duration);
/** Dónde se guarda: el .lrc junto a la canción si ya existe; si no, la carpeta de letras de TornaDJ. */
juce::File targetFor (const juce::File& song);
/** Abre el editor. 'saved' se llama tras guardar (para refrescar marcas y el vídeo). */
void open (AppContext& ctx, const juce::File& song, double duration, std::function<void (const juce::File&)> saved);
}
