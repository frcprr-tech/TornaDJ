#pragma once

#include "Common.h"
#include <functional>

namespace torna::components
{
/**
    Gestión de los componentes externos libres que usa TornaDJ, sin que el usuario tenga que
    buscarlos: FFmpeg (formatos y vídeo; lo instala el gestor de paquetes junto con TornaDJ) y
    Demucs (stems de alta calidad; se instala desde la propia aplicación en un entorno privado
    en ~/.local/share/TornaDJ/demucs, sin tocar el sistema, y se actualiza con un botón).
*/
juce::File demucsHome();                 // carpeta del entorno privado
juce::File demucsExecutable();           // ejecutable del entorno privado (o del sistema)
juce::String demucsVersion();            // "" si no está instalado (en el hilo de la interfaz: lo último conocido, sin esperar)
/** Vuelve a averiguar las versiones en segundo plano y luego llama a 'done' en el hilo de la interfaz. */
void refreshVersionsAsync (std::function<void()> done);
juce::String ffmpegVersion();            // "" si no está instalado
bool useExistingDemucs (const juce::File& demucsProgram);   // instalación hecha por el usuario
void forgetExistingDemucs();
juce::String manualInstructions();
juce::String pythonStandaloneUrl();

/** Gestor de paquetes del sistema detectado (apt, dnf, zypper, pacman) o "" si no hay. */
juce::String packageManager();

/**
    Tareas largas en segundo plano (instalar, actualizar, desinstalar). El registro y el progreso
    se entregan en el hilo de mensajes.
*/
/** Explica en castellano por qué falló «ollama pull» (IPv6 sin salida, disco lleno, modelo desconocido…). */
juce::String ollamaPullError (const juce::String& output);

class Installer : private juce::Thread
{
public:
    enum class Task { InstallDemucs, UpdateDemucs, RemoveDemucs, InstallFfmpeg, UpdateFfmpeg, InstallBurnTools, InstallSpeech, InstallFingerprint, InstallVoice, RemoveVoice,
                      InstallLyricsAi, RemoveLyricsAi, InstallPiper, RemovePiper, DownloadVoice, InstallOllama, PullOllamaModel };
    using Log = std::function<void (const juce::String& line)>;
    using Done = std::function<void (bool ok, const juce::String& summary)>;

    Installer() : juce::Thread ("TornaDJ componentes") {}
    ~Installer() override { cancel(); stopThread (5000); }

    bool start (Task t, Log log, Done done);
    /** Voz de Piper que descarga la tarea DownloadVoice (o InstallPiper). */
    juce::String voiceToDownload = "es_MX-claude-high";
    /** Modelo de Ollama que descarga PullOllamaModel. */
    juce::String ollamaModel = "qwen2.5:3b";
    bool isBusy() const { return isThreadRunning(); }
    void cancel() { cancelled.store (true); }

private:
    void run() override;
    bool runCommand (const juce::StringArray& args, const juce::String& title);
    bool ensureSharedPython();
    juce::String failure;   // por qué falló el último paso (para el aviso final)
    bool makeEnv (const juce::File& envDir, const juce::StringArray& packages, const juce::String& what);
    void post (const juce::String& line);

    Task task = Task::InstallDemucs;
    Log onLog;
    Done onDone;
    std::atomic<bool> cancelled { false };
    juce::String tail;
    std::shared_ptr<bool> alive = std::make_shared<bool> (true);
};
/** Instalador compartido por toda la aplicación (sigue trabajando aunque se cierre la ventana de ajustes). */
Installer& sharedInstaller();
void shutdown();
} // namespace torna::components
