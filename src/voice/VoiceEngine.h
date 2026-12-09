#pragma once

#include "VoiceCommands.h"
#include "../engine/AudioEngine.h"
#include <functional>

namespace torna::voice
{
/** Carpeta del reconocedor de voz (entorno de Python con Vosk y el modelo en español). */
juce::File home();
juce::File pythonProgram();
juce::File modelDirectory();
juce::File helperScript();
bool installed();
/** Escribe (o actualiza) el pequeño programa que hace de puente con Vosk. */
bool writeHelper();
/** Dirección del modelo pequeño en español (≈ 40 MB, libre). */
juce::String modelUrl();

/**
    Escucha el micrófono (sin sacarlo nunca por los altavoces) y lo pasa al reconocedor libre Vosk,
    que funciona sin Internet. Entrega cada frase reconocida en el hilo de mensajes.
    El reconocedor corre en un proceso aparte conectado por un socket local.
*/
class Listener : private juce::Thread
{
public:
    explicit Listener (AudioEngine& e) : juce::Thread ("TornaDJ voz"), engine (e) {}
    ~Listener() override { stop(); }

    std::function<void (const juce::String& text)> onText;      // frase terminada
    std::function<void (const juce::String& text)> onPartial;   // mientras hablas
    std::function<void (const juce::String& status, bool error)> onStatus;

    /** Arranca. helperOverride (pruebas): otro programa que hable el mismo protocolo. */
    bool start (const juce::StringArray& helperOverride = {});
    void stop();
    bool isRunning() const { return isThreadRunning(); }
    std::atomic<float> level { 0 };

private:
    void run() override;
    void status (const juce::String& s, bool err = false);
    AudioEngine& engine;
    std::unique_ptr<AudioEngine::MasterTap> tap;
    juce::StringArray command;
    std::unique_ptr<juce::ChildProcess> proc;
    std::shared_ptr<bool> alive = std::make_shared<bool> (true);
};
} // namespace torna::voice
