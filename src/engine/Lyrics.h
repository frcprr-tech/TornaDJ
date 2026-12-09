// TornaDJ — letras sincronizadas (formato LRC) para el modo karaoke.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <juce_core/juce_core.h>
#include <vector>

namespace torna
{
class Lyrics : public juce::ReferenceCountedObject
{
public:
    using Ptr = juce::ReferenceCountedObjectPtr<Lyrics>;
    struct Word { double time = 0; int charStart = 0; double orig = 0; };
    struct Line
    {
        double time = 0;
        double orig = 0;                    // el tiempo que traía el archivo (antes del ajuste automático)
        juce::String text;
        std::vector<Word> words;            // marcas de palabra <mm:ss.xx> (LRC extendido), si las hay
        std::vector<float> sung;            // actividad de la voz cada 20 ms desde 'time' (acumulada 0..1), si hay stems
    };
    std::vector<Line> lines;          // ordenadas por tiempo
    juce::String source;              // de dónde salió (archivo .lrc, etiqueta, LRCLIB)

    /** Índice de la línea que suena en `seconds` (-1 antes de la primera). */
    int lineAt (double seconds) const;
    /** Cuánto de la línea se ha cantado ya (0..1) en `seconds`, para el barrido de color:
        por palabras si las hay; si no, siguiendo la voz separada (stems); si no, estimando
        la duración por sílabas (unas 4,5 por segundo) en vez de estirarlo hasta la línea siguiente. */
    double sungFraction (int line, double seconds) const;
    /** Convierte «cuánto se cantó» (0..1) en caracteres coloreados, repartido por sílabas y no por letras:
        «ya» y «corazón» no duran lo mismo, y los espacios y signos no cuentan. */
    static double charsForFraction (const juce::String& text, double fraction);
    /** Con la voz separada (muestras de la pista), calcula cuándo se canta dentro de cada línea
        (el barrido se detiene en los silencios) y, si `autoSync`, corrige sola la sincronía:
        primero el desfase general (letras de otra versión, intros más largas…) y luego cada línea
        se engancha al instante en que de verdad empieza a cantarse. Siempre parte de los tiempos
        originales del archivo, así que repetirla no acumula ajustes. */
    void analyseVoice (const int16_t* left, const int16_t* right, juce::int64 numSamples, double sampleRate, bool autoSync = true);
    double autoShift = 0;               // desfase general que encontró el ajuste automático (s; + = la letra iba adelantada)
    int linesSnapped = 0;               // líneas que se engancharon al comienzo real del canto
    bool voiceAnalysed = false;         // se llegó a analizar una voz separada (aunque no fuera fiable)
    bool voiceReliable = false;         // la voz se distingue bien de la música (si no, no se ajusta nada)
    /** Guarda en el archivo .lrc el desfase ([offset:]) para que la letra salga antes (+) o después (−). */
    static bool saveOffset (const juce::String& lrcPath, int offsetMs);
    int offsetMs = 0;                   // el [offset:] que traía el archivo

    /** Interpreta texto LRC: [mm:ss.xx], varias marcas por línea, [offset:±ms] y marcas de palabra <mm:ss.xx>. */
    static Ptr parse (const juce::String& lrc);

    /** Busca la letra de una canción: "cancion.lrc" al lado, o en la carpeta de letras de TornaDJ. */
    static Ptr findFor (const juce::File& audio);
    /** ¿Tiene letra sincronizada guardada (al lado o en la carpeta de letras)? Rápido: solo mira si existe el archivo. */
    static bool existsFor (const juce::File& audio);

    /** Carpeta donde TornaDJ guarda las letras descargadas. */
    static juce::File folder();
    static juce::File cachedFileFor (const juce::File& audio);

    /** Descarga la letra sincronizada de LRCLIB (servicio libre y abierto). Bloquea: llamar desde un hilo. */
    static Ptr download (const juce::File& audio, const juce::String& artist, const juce::String& title, double duration,
                         juce::String& error);
};
} // namespace torna
