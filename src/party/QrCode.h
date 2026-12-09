// TornaDJ — generador de códigos QR propio (modo byte, corrección L, versiones 1 a 6: hasta 134 caracteres).
// Basado en la norma ISO/IEC 18004; sin dependencias.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <juce_graphics/juce_graphics.h>
#include <vector>

namespace torna::qr
{
/** Matriz de módulos (true = negro). Vacía si el texto no cabe. */
std::vector<std::vector<bool>> encode (const juce::String& text);
/** Imagen lista para mostrar, con margen blanco de 4 módulos. */
juce::Image toImage (const std::vector<std::vector<bool>>& m, int pixelsPerModule);
}
