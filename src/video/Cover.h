// TornaDJ — carátulas: leerlas de la canción (o de una imagen al lado) y prepararlas para guardarlas.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <juce_graphics/juce_graphics.h>

namespace torna::ffmpeg
{
/** Carátula de una canción: la interna o, si no tiene, «cancion.jpg», «cover.jpg» o «folder.jpg» al lado. */
juce::Image readCover (const juce::File& f);
/** Prepara una imagen cualquiera como JPEG cuadrado de como mucho 1000 px para usarla de carátula. */
bool makeCoverJpeg (const juce::Image& source, const juce::File& outJpeg);
}
