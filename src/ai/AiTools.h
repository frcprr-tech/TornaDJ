#pragma once

#include "../engine/TrackData.h"
#include <functional>

namespace torna::aitools
{
/**
    Herramientas de IA libres que funcionan SIN Internet una vez instaladas, cada una en su entorno
    privado de Python (con un Python 3.12 propio de TornaDJ, así no depende de la versión del sistema):
     - Letras: faster-whisper (Whisper de OpenAI, licencia MIT) transcribe la voz separada.
     - Voces: Piper (MIT) lee textos con voces naturales en español.
*/
juce::File home();                       // ~/.local/share/TornaDJ/ia
juce::File sharedPython();               // ia/python/bin/python3
juce::File envPython (const juce::String& env);   // ia/<env>/bin/python3
bool lyricsInstalled();
bool piperInstalled();
juce::File helperScript (const juce::String& name);
void writeHelpers();

// --- letras ---
/** Voz de la canción (el stem de voz si está separado; si no, la mezcla) en mono a 16 kHz. */
bool writeVocalsWav (const TrackData& t, const juce::File& out, const StemSet* stemsOverride = nullptr);
/** Transcribe con Whisper y escribe un .lrc sincronizado línea a línea. Bloquea. */
bool transcribe (const juce::File& wav, const juce::File& outLrc, const juce::String& language, const juce::String& model,
                 const std::atomic<bool>& cancel, std::function<void (float)> progress, juce::String& error,
                 const juce::StringArray& helperOverride = {});

// --- voces ---
struct Voice { juce::String id, name, url; };
std::vector<Voice> voices();
juce::File voiceFile (const juce::String& id);
bool voiceInstalled (const juce::String& id);
bool isKokoro (const juce::String& id);   // voz Kokoro (todas comparten un modelo de ~330 MB)
/** Descarga una voz (unos 60 MB). Bloquea. */
bool downloadVoice (const juce::String& id, juce::String& error);
/** Lee un texto con Piper y deja un WAV. Bloquea. */
bool speak (const juce::String& voiceId, const juce::String& text, const juce::File& outWav, juce::String& error);
} // namespace torna::aitools
