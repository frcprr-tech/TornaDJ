// TornaDJ — mandar canciones y carpetas a la papelera del sistema (Linux y Windows)
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <juce_core/juce_core.h>

namespace torna::trash
{
/** Los archivos que acompañan a una canción y se van con ella: su portada («canción.jpg/.png»), su letra
    («canción.lrc»), su índice de pistas («canción.cue») y la licencia de la música libre («canción.licencia.txt»).
    Si en la carpeta queda otra canción con el mismo nombre (por ejemplo «canción.flac» junto a «canción.mp3»)
    y no se borra también, los acompañantes se quedan: son de las dos. */
juce::Array<juce::File> companions (const juce::File& song, const juce::StringArray& alsoGoing = {});

/** Si en esa unidad hay papelera. En Windows, las memorias USB, las tarjetas y las unidades de red no tienen:
    lo que se «borra» ahí desaparece para siempre. En Linux siempre se puede (la de tu carpeta personal). */
bool hasTrash (const juce::File& f);

/** Manda un archivo o una carpeta a la papelera del sistema, para poder recuperarlo desde ahí («Restaurar»).
    Linux: «gio trash» (la papelera del escritorio) y, si no está, la papelera estándar de tu carpeta personal
    (~/.local/share/Trash, con su ficha de «ruta original»). Windows: la Papelera de reciclaje.
    Devuelve false (y el motivo) si no se pudo: entonces el archivo sigue en su sitio. */
bool moveToTrash (const juce::File& f, juce::String& error);

/** Si la ruta está dentro de una papelera (la de Linux, la de un disco externo o la Papelera de reciclaje de Windows):
    lo que se mandó ahí no vuelve a entrar en la biblioteca aunque vigiles tu carpeta personal entera. */
bool isInTrash (const juce::String& path);

/** Borra para siempre (solo cuando la persona lo confirmó porque no hay papelera). */
bool deleteForever (const juce::File& f);

/** Carpetas que nunca se mandan enteras a la papelera desde TornaDJ (tu carpeta personal, Música, Escritorio,
    Documentos, Descargas, Vídeos, Imágenes, la raíz de un disco): demasiado para un clic. */
bool isProtectedFolder (const juce::File& folder);
} // namespace torna::trash
