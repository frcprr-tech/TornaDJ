// TornaDJ — lo poco que depende del sistema operativo (Linux / Windows), en un solo sitio.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <juce_core/juce_core.h>

namespace torna::platform
{
int processId();
/** Baja la prioridad del hilo actual (en Windows: «por debajo de lo normal» o «la más baja»). */
void lowerThreadPriority (int niceLevel);
/** Segundos de CPU gastados por TornaDJ (usuario + sistema) desde que arrancó. */
double processCpuSeconds();
/** Memoria de TornaDJ, total y libre del equipo, en kB (0 si no se sabe). */
juce::int64 processMemoryKb();
juce::int64 totalMemoryKb();
juce::int64 availableMemoryKb();
/** Busca un programa externo: junto a TornaDJ, en las rutas habituales del sistema y en el PATH.
    En Windows también en System32 (curl.exe y tar.exe vienen con Windows 10 y 11) y en Archivos de programa. */
juce::File findProgram (const juce::String& name, const juce::StringArray& extraWindowsDirs = {});

/** Windows: prepara el entorno que heredan los programas que lanza TornaDJ (Python, Demucs, Whisper…):
    la carpeta de TornaDJ en el PATH (ahí está ffmpeg.exe), Python en UTF-8 (si no, las tildes y las eñes
    salían mal o el programa fallaba) y un núcleo libre para el sonido. En Linux no hace nada. */
void prepareChildEnvironment();

/** Tarjetas gráficas que ve el sistema (Windows). 'softwareOnly' es true si solo hay el «Microsoft Basic Render Driver»
    (Windows sin el controlador de la tarjeta: todo se dibuja con el procesador y Direct2D va muy lento). */
juce::StringArray graphicsAdapters (bool& softwareOnly);

/** Para el registro de bloqueos: identifica el hilo actual (llamar desde el hilo de la interfaz). */
void* captureCurrentThread();
/** Pila del hilo capturado en este momento (en Windows: «TornaDJ.exe+0x…», se traduce con TornaDJ.map).
    En Linux devuelve vacío (allí los bloqueos se investigan con gdb). */
juce::String sampleThreadStack (void* thread);
} // namespace torna::platform
