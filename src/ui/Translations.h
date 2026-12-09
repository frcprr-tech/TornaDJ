#pragma once

#include <juce_core/juce_core.h>

namespace torna
{
/** Traducción al español de los textos internos de JUCE (selector de audio y explorador de archivos). */
inline void installSpanishTranslations()
{
    static const char* text = R"TXT(language: Español
countries: es mx co ar cl pe ve ec uy py bo cr pa do gt hn sv ni cu pr

"Audio device type:" = "Sistema de audio:"
"Device:" = "Dispositivo:"
"Output:" = "Salida:"
"Input:" = "Entrada:"
"Sample rate:" = "Frecuencia de muestreo:"
"Audio buffer size:" = "Tamaño del búfer:"
"Active output channels:" = "Canales de salida activos:"
"Active input channels:" = "Canales de entrada activos:"
"Active MIDI inputs:" = "Entradas MIDI activas:"
"No MIDI inputs available" = "No hay entradas MIDI disponibles"
"MIDI Output:" = "Salida MIDI:"
"(no audio output channels found)" = "(no se encontraron canales de salida)"
"(no audio input channels found)" = "(no se encontraron canales de entrada)"
"Control Panel" = "Panel de control"
"Opens the device's own control panel" = "Abre el panel de control propio del dispositivo"
"Reset Device" = "Reiniciar dispositivo"
"Resets the audio interface - sometimes needed after changing a device's properties in its custom control panel" = "Reinicia la tarjeta de sonido (a veces es necesario tras cambiar sus propiedades en su panel de control)"
"Test" = "Probar"
"Plays a test tone" = "Reproduce un tono de prueba"
"Show advanced settings..." = "Mostrar ajustes avanzados..."
"Error when trying to open audio device!" = "¡Error al abrir la tarjeta de sonido!"
"Bluetooth MIDI" = "MIDI por Bluetooth"
"Scan for bluetooth MIDI devices" = "Buscar dispositivos MIDI por Bluetooth"
"none" = "ninguno"
"OK" = "Aceptar"
"Cancel" = "Cancelar"
"Open" = "Abrir"
"Save" = "Guardar"
"Choose" = "Elegir"
"Overwrite" = "Sobrescribir"
"File already exists" = "El archivo ya existe"
"Are you sure you want to overwrite it?" = "¿Seguro que quieres sobrescribirlo?"
"There's already a file called: FLNM" = "Ya existe un archivo llamado: FLNM"
"Create Folder" = "Crear carpeta"
"New Folder" = "Carpeta nueva"
"Please enter the name for the folder" = "Escribe el nombre de la carpeta"
"Couldn't create the folder!" = "¡No se pudo crear la carpeta!"
"Choose a new directory" = "Elige una carpeta"
"Choose a new file" = "Elige un archivo"
"Go up to parent directory" = "Subir a la carpeta superior"
"Add a folder..." = "Añadir una carpeta..."
"Change folder..." = "Cambiar de carpeta..."
"change..." = "cambiar..."
"file:" = "archivo:"
"Home folder" = "Carpeta personal"
"Desktop" = "Escritorio"
"Documents" = "Documentos"
"Music" = "Música"
"Pictures" = "Imágenes"
"Hard Drive" = "Disco duro"
"CD/DVD drive" = "Unidad de CD/DVD"
"(no recently selected files)" = "(no hay archivos recientes)"
)TXT";
    juce::LocalisedStrings::setCurrentMappings (new juce::LocalisedStrings (juce::String::fromUTF8 (text), false));
}
} // namespace torna
