// TornaDJ — revisión de la salud de las canciones: descargas y ripeos dañados. AGPLv3.
#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <vector>

namespace torna::health
{
/** Un problema encontrado, con el momento en que se oye (para ir a escucharlo). */
struct Issue
{
    enum Kind { Decode, Truncated, Dropout, LevelDrop, ChannelMute, ChannelInverted, Clipping, Clicks, Skips,
                LowQuality, DcOffset, LowRate, Metadata, VideoHeavy, VideoLowRes,
                FakeLossless, Mojibake, Changed };   // (nuevos al final: los números se guardan en la biblioteca)
    Kind kind = Decode;
    int severity = 1;          // 0 = solo aviso (datos incompletos) · 1 = revisar · 2 = dañada
    double at = -1;            // segundos (-1 = toda la canción)
    juce::String text;         // explicación en palabras
    bool fixableOnPlay = false; // TornaDJ lo corrige al sonar (sin tocar el archivo)
};

struct Report
{
    std::vector<Issue> issues;
    double cutoffHz = 0;       // hasta dónde llegan los agudos
    bool brickwall = false;    // los agudos se cortan «en seco» (huella de un MP3 o un AAC)
    bool invertChannel = false;// al sonar: dar la vuelta al canal derecho
    float dcL = 0, dcR = 0;    // al sonar: quitar este desvío
    /** 0 bien · 1 revisar · 2 dañada */
    int level() const { int l = 0; for (const auto& i : issues) if (! i.fixableOnPlay || i.severity > 1) l = juce::jmax (l, i.severity); return l; }
    juce::String summary() const;
};

/**
    Analiza el sonido ya decodificado (estéreo flotante). `decodeErrors` son los avisos de FFmpeg al leer el
    archivo entero; `headerSeconds` la duración que dice la cabecera (0 = desconocida).
    Pensado para no dar falsas alarmas: los silencios al principio y al final, los cortes musicales con
    caída gradual, el mono de verdad y los finales con fundido no cuentan como problemas.
*/
Report analyse (const juce::AudioBuffer<float>& audio, double sampleRate, const juce::StringArray& decodeErrors, double headerSeconds);

/** «FLAC» o «WAV» que en realidad viene de un MP3 (los agudos cortados en seco). */
void checkLossless (Report& r, const juce::File& f);
/** Letras dañadas por una mala conversión («CanciÃ³n» en vez de «Canción»). */
bool looksMojibake (const juce::String& s);
juce::String fixMojibake (const juce::String& s);
/** Huella del archivo (para notar si cambia sin que nadie lo toque: disco o memoria que falla). Bloquea. */
juce::String fileChecksum (const juce::File& f);

/** Problemas de los datos (sin artista, «Track 01», sin género, sin portada…). */
void checkMetadata (Report& r, const juce::String& title, const juce::String& artist, const juce::String& genre, bool hasCover, const juce::String& fileName);

/** Lee el archivo entero con FFmpeg y devuelve sus avisos de error (vacío = se lee limpio). Bloquea. */
juce::StringArray ffmpegErrors (const juce::File& file, int maxLines = 20);

/** Vídeo: resolución y si es pesado para un equipo sin tarjeta gráfica. */
void checkVideo (Report& r, const juce::File& file);

/** Texto de una línea para guardar en la biblioteca («hn») y volver a mostrarlo sin repetir el análisis. */
juce::String encode (const Report& r);
Report decode (const juce::String& s);

juce::String timeText (double seconds);
} // namespace torna::health
