#pragma once

#include "engine/AudioEngine.h"
#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_data_structures/juce_data_structures.h>
#include <functional>
#include "midi/ControllerPresets.h"

namespace torna
{
/**
    Controladoras MIDI con "aprender": el usuario elige una acción, mueve un control de su
    controladora y queda asignado. Los mensajes llegan en el hilo MIDI y se convierten en
    comandos del motor o en parámetros atómicos, sin pasar por la interfaz (latencia mínima).
*/
class MidiMapper : public juce::MidiInputCallback
{
public:
    enum class Kind { Button, Absolute, Relative };
    struct Action
    {
        juce::String name;
        int deck;          // -1 = global
        Kind kind;
        int id;            // identificador interno
    };
    struct Binding { int channel = -1, type = -1, number = -1; bool invert = false; };   // type 0 = nota, 1 = CC

    explicit MidiMapper (AudioEngine& e);

    const std::vector<Action>& actions() const { return list; }
    Binding binding (int action) const { return bindings[(size_t) action]; }
    juce::String describe (int action) const;
    void clear (int action);
    void clearAll();

    /** Empieza a esperar un control para la acción indicada; avisa en el hilo de mensajes. */
    void learn (int action, std::function<void()> onLearned);
    void cancelLearn() { learning.store (-1); }
    int learningAction() const { return learning.load(); }

    /** Aplica un preset de controladora. Devuelve cuántas acciones quedaron asignadas. */
    int applyPreset (const presets::Preset& p, bool replaceAll);
    /** La asignación actual como preset (para exportarla y compartirla). */
    presets::Preset currentAsPreset (const juce::String& name) const;

    juce::String toString() const;
    void fromString (const juce::String&);

    std::function<void()> onActivity;   // parpadeo del indicador MIDI (hilo de mensajes)

    void handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage&) override;

    /** Enciende/apaga las luces (LED) de la controladora según el estado (hilo de mensajes). */
    void sendFeedback (juce::MidiOutput* out);

private:
    void rebuildLookup();
    void trigger (const Action& a, int value, bool isNoteOn, bool isNoteOff);

    AudioEngine& engine;
    std::vector<Action> list;
    std::vector<Binding> bindings;
    juce::SpinLock lookupLock;
    std::array<int, 16 * 2 * 128> lookup {};
    std::atomic<int> learning { -1 };
    std::function<void()> learnCallback;
    std::vector<int> lastLed;
    std::array<std::atomic<int>, 8> jogCentered {};   // ruedas que envían 64 ± n (en vez de complemento a dos)
};
} // namespace torna
