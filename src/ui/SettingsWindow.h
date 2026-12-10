#pragma once

#include "Ui.h"

namespace torna
{
/** Abre la ventana de ajustes (audio, mezcla/auriculares, MIDI, acerca de). */
void showSettingsWindow (AppContext& ctx, juce::Component* parent, int initialTab = 0);
/** Abre Ajustes en una sección y página (8, 0 = Biblioteca › Quitadas de la biblioteca). */
void showSettingsAt (AppContext& ctx, juce::Component* parent, int section, int page = 0);
/** Cierra la ventana de ajustes (al salir de TornaDJ). */
void closeSettingsWindow();
/** Los accesos directos de Ajustes (título, orden): la revisión automática comprueba que cada uno abre algo. */
std::vector<std::pair<juce::String, juce::String>> settingsLauncherCommands (AppContext& ctx);

/** Aplica los ajustes guardados al motor (al arrancar). */
void applySavedSettings (AppContext& ctx);

/** Restaurar la configuración original (sin tocar biblioteca, listas, historial, grabaciones ni Demucs). */
bool restoreDefaultSettings (juce::ApplicationProperties& props);
bool undoRestoreSettings (juce::ApplicationProperties& props);
void relaunchApplication();
} // namespace torna
