// TornaDJ — efectos externos: plugins LV2, VST3 y LADSPA en cada plato y en el master.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Ui.h"
#include <juce_audio_processors/juce_audio_processors.h>

namespace torna
{
class PluginHost : private juce::Timer
{
public:
    static constexpr int kSlots = kNumDecks + 1;   // A, B, C, D y master
    static juce::String slotName (int s) { return s < kNumDecks ? juce::String::fromUTF8 ("Plato ") + deckLetter (s) : juce::String ("Master"); }

    PluginHost (AudioEngine& e, juce::ApplicationProperties& p);
    ~PluginHost() override;

    juce::AudioPluginFormatManager formats;
    juce::KnownPluginList known;

    /** Busca plugins instalados (en el hilo de mensajes, poco a poco: la interfaz no se congela). */
    void scan (std::function<void (const juce::String& now, float progress)> onProgress, std::function<void (int found)> onDone);
    bool isScanning() const { return isTimerRunning(); }
    juce::String searchPaths() const;

    bool insert (int slot, const juce::PluginDescription& d, juce::String& error, const juce::MemoryBlock* state = nullptr);
    void remove (int slot);
    juce::AudioPluginInstance* instance (int slot) const;
    juce::String pluginName (int slot) const;
    void setBypass (int slot, bool b);
    bool isBypassed (int slot) const;
    void openEditor (int slot);
    /** Guarda o restaura qué plugin hay en cada ranura y sus ajustes. */
    void persist();
    void restore();
    /** La tarjeta cambió de frecuencia: se preparan de nuevo. */
    void checkSampleRate();

private:
    struct Slot;
    void timerCallback() override;
    AudioEngine& engine;
    juce::ApplicationProperties& props;
    std::array<std::unique_ptr<Slot>, kSlots> slots;
    std::array<std::unique_ptr<juce::DocumentWindow>, kSlots> editors;
    std::vector<std::unique_ptr<juce::PluginDirectoryScanner>> scanners;
    size_t scanIndex = 0;
    int scannedFiles = 0;
    std::function<void (const juce::String&, float)> progressFn;
    std::function<void (int)> doneFn;
    double preparedRate = 0;
    juce::File listFile() const;
};

/** Ventana: qué plugin va en cada plato y en el master, buscar plugins, abrir su panel. */
class PluginWindow : public juce::DocumentWindow
{
public:
    PluginWindow (AppContext& c, PluginHost& h);
    void closeButtonPressed() override { setVisible (false); }
private:
    class Content;
};
} // namespace torna
