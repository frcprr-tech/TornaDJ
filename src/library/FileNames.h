// TornaDJ — nombres de archivo con codificación antigua (Latin-1 / Windows-1252)
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <juce_core/juce_core.h>

namespace torna::filenames
{
/** Archivos y carpetas cuyo nombre no es UTF-8 válido (típico de música copiada de Windows o de
    memorias antiguas). Ningún programa de Linux puede abrirlos por su nombre correcto: TornaDJ
    los veía como «no se encuentra el archivo». Devuelve las rutas en bruto (bytes). */
std::vector<std::string> findBadNames (const juce::File& folder, bool recursive, int limit = 100000);

/** Renombra cada uno a UTF-8 (interpretando los bytes como Windows-1252, que incluye Latin-1).
    No sobrescribe nada: si el nombre nuevo ya existe, lo deja como está. Devuelve cuántos reparó. */
int repair (const std::vector<std::string>& rawPaths, juce::StringArray& problems);

/** Convierte un nombre en bruto a texto legible (para mostrarlo antes de reparar). */
juce::String readable (const std::string& raw);
} // namespace torna::filenames
