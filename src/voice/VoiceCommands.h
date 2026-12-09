#pragma once

#include "../engine/Common.h"

namespace torna::voice
{
/** Órdenes que entiende el control por voz. */
struct Command
{
    enum Kind
    {
        None, Next, MixNow, Play, Pause, VolumeUp, VolumeDown, AutomixOn, AutomixOff, PlaySong,
        MoreEnergy, LessEnergy, KeepEnergy, RecordStart, RecordStop, WhatsPlaying, Jingle, MicOn, MicOff, Sampler,
        Help
    };
    Kind kind = None;
    juce::String arg;          // canción que se pide, nombre del jingle o del pad
    juce::String heard;        // lo que se oyó (sin la palabra de activación)
};

/** Quita tildes, signos y mayúsculas («¡Súbele!» → «subele»). */
juce::String normalize (const juce::String& s);

/** Interpreta una frase. Si requireWake, solo vale si empieza (o contiene) la palabra de activación. */
Command parse (const juce::String& text, const juce::String& wakeWord, bool requireWake);

/** Descripción en español de la orden (para el aviso en pantalla). */
juce::String describe (const Command& c);

/** Lista de frases de ejemplo (para el manual y la ventana). */
juce::StringArray examples();

/** Convierte audio flotante a 16 kHz mono en 16 bits (lo que necesita el reconocedor). */
class Resampler16k
{
public:
    void setInputRate (double sr) { ratio = sr / 16000.0; }
    void process (const float* in, int n, juce::MemoryOutputStream& out);
private:
    double ratio = 3.0, phase = 0.0;
    float last = 0.0f;
    float lp = 0.0f;
};
} // namespace torna::voice
