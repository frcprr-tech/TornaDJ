#pragma once

#include "Library.h"
#include <functional>

namespace torna::exporter
{
using Progress = std::function<void (const juce::String& message)>;
using Done = std::function<void (bool ok, const juce::String& summary)>;

/**
    Copia una lista a una memoria USB o a cualquier carpeta: "<destino>/<lista>/01 - Artista - Título.ext"
    y crea "<lista>.m3u8" con rutas relativas, que abren VirtualDJ, Rekordbox, Serato, Mixxx, VLC,
    reproductores de coche, etc. Comprueba antes el espacio libre.
*/
void toFolder (const juce::String& listName, const std::vector<LibEntry>& tracks, const juce::File& destination,
               Progress progress, Done done);

enum class CdMode { Audio, Data, Mp3 };

/** Grabadoras ópticas encontradas (/dev/sr0…). */
juce::StringArray opticalDrives();

/** ¿Están las herramientas libres de grabación (cdrskin o wodim, y xorriso)? */
juce::String missingBurnTools (CdMode mode);

/**
    Graba un CD:
     - Audio: CD de audio estándar (hasta 80 min), una pista por canción, sin silencios entre pistas.
     - Datos: CD/DVD con los archivos originales (MP3, FLAC…) y la lista .m3u8.
     - Mp3: todas convertidas a MP3 de 192 kbps (unas 150 canciones en un CD de 700 MB; los equipos
       de sonido y del coche con «MP3» lo leen), con su lista .m3u8.
*/
void burnCd (CdMode mode, const juce::String& listName, const std::vector<LibEntry>& tracks, const juce::String& device,
             Progress progress, Done done);
/** Dónde cortar una mezcla larga (una sola grabación) en pistas de CD, en segundos (la primera, 0).
    1) Si al lado hay un .cue (TornaDJ lo escribe al grabar con REC, con cada canción), se usan sus marcas.
    2) Si no, se busca un corte cada 'everyMinutes' minutos en el momento más tranquilo (menos energía)
       de ±40 s alrededor: así no se parte un golpe ni una frase a la mitad.
    Las marcas se redondean a fotogramas de CD (1/75 s) y no se dejan pistas de menos de 4 s. */
std::vector<double> mixTrackPoints (const juce::File& recording, double totalSeconds, double everyMinutes = 5.0,
                                    juce::StringArray* titles = nullptr, juce::String* howFound = nullptr);
/** Lee las marcas INDEX 01 de un .cue (en segundos). */
std::vector<double> readCuePoints (const juce::String& cueText, juce::StringArray* titles = nullptr);
/** Graba la mezcla como CD de audio sin silencios entre pistas, con las pistas de mixTrackPoints. */
void burnMixCd (const juce::File& recording, const juce::String& device, double everyMinutes, Progress progress, Done done);
} // namespace torna::exporter
