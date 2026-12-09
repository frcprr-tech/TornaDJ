// TornaDJ — pantalla completa de verdad en Linux (tapa también la barra superior de GNOME). AGPLv3.
#pragma once
#include <juce_gui_basics/juce_gui_basics.h>

namespace torna
{
/** Pone o quita la pantalla completa. JUCE en Linux solo agranda la ventana al área libre (la barra de
    GNOME sigue encima); aquí además se pide al gestor de ventanas el estado _NET_WM_STATE_FULLSCREEN
    y se ocupa la pantalla entera. */
void setTrueFullScreen (juce::ResizableWindow& w, bool on);
/** ¿Está a pantalla completa de verdad? (en Windows, en modo quiosco) */
bool isTrueFullScreen (juce::ResizableWindow& w);

/** Windows: las ventanas de TornaDJ (ajustes, karaoke, avisos, editores…) quedan siempre encima de la
    ventana principal, como en cualquier programa de Windows. Sin esto, al tocar la ventana principal
    —que ocupa la pantalla entera y tapa la barra de tareas— se iban detrás y parecían no abrirse.
    No se aplica a las que llevan la propiedad «tornaFree» (proyector de vídeo y mini reproductor).
    En Linux no hace nada (el gestor de ventanas ya lo hace). */
void keepToolWindowsAbove (juce::Component& mainWindow);

/** Ventanas de TornaDJ a pantalla completa de verdad (`on` = entrar o salir). */
void childFullScreen (juce::DocumentWindow& w, bool on);
/** Dónde se guardan el tamaño y el lugar de cada ventana (los ajustes del usuario). */
void setWindowStateStore (juce::PropertiesFile* store);
/** El contenido de una ventana de TornaDJ (si se le puso barra de desplazamiento, el de dentro). */
juce::Component* windowContent (juce::ResizableWindow& w);
/** Red de seguridad: cualquier ventana de TornaDJ abierta que aún tenga la barra del sistema pasa a la de TornaDJ. */
void setupOpenToolWindows (juce::Component& mainWindow);

/** Abre una página web o un archivo con el programa de Windows/Linux que corresponda y le deja pasar al
    frente (en Windows, con TornaDJ a pantalla completa, el navegador se abría detrás y no se veía). */
bool openExternal (const juce::String& urlOrPath);

/** «Mostrar en la carpeta»: abre la carpeta con el archivo SELECCIONADO y al frente. En Windows, el Explorador
    (que con TornaDJ a pantalla completa se abría detrás); en Linux, el gestor de archivos por D-Bus
    (Archivos/Nautilus, Dolphin, Nemo, Caja…); si no responde, abre la carpeta sin seleccionar. No bloquea. */
void revealInFileManager (const juce::File& file);
}
