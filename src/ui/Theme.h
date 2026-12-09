// TornaDJ — tema claro (modo día), oscuro o automático. AGPLv3.
#pragma once
#include "Ui.h"

namespace torna::theme
{
/** 0 oscuro · 1 claro (modo día) · 2 automático (como el escritorio; si no lo dice, claro de 7:00 a 19:00). */
int mode (juce::PropertiesFile& settings);
/** ¿Qué prefiere el escritorio? `known` = false si no lo dice (bloquea unos ms: ejecuta gsettings). */
bool desktopPrefersLight (bool& known);
/** ¿Toca el tema claro ahora con ese modo? (`desktopLight`/`desktopKnown`: lo que dijo el escritorio). */
bool wantLight (int mode, bool desktopLight, bool desktopKnown, int hour);
/** Cambia los colores de todo: los que se usarán desde ahora y los de todas las ventanas ya abiertas. */
void apply (bool light);
/** Recolorea un componente y sus hijos con la correspondencia antiguo → nuevo (solo el color, se conserva la transparencia). */
void remap (juce::Component& c, const std::map<juce::uint32, juce::uint32>& map);
} // namespace torna::theme
