// TornaDJ — karaoke completo: cola de cantantes, tono para cada uno, puntuación con el micrófono
// y grabación de cada actuación.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Ui.h"
#include "engine/Pitch.h"

namespace torna
{

class KaraokeWindow : public juce::DocumentWindow
{
public:
    struct Hooks
    {
        std::function<juce::File()> selectedSong;                              // la seleccionada en la biblioteca
        std::function<int (const juce::File&, float keyShift)> startSong;      // la carga y la hace sonar; devuelve el plato
        std::function<void (bool)> karaokeMode;                                 // letras + sin voz
        std::function<void (const juce::String&)> showText;                     // texto en el vídeo
        std::function<void (bool start)> record;                                // grabar la actuación
        std::function<bool()> enableMic;
        /** Pantalla entre canciones (cuando no suena nada): fondo + los próximos cantantes. */
        std::function<void (const juce::Image& background, const juce::StringArray& next, bool on)> breakScreen;
    };
    KaraokeWindow (AppContext& c, Hooks h);
    ~KaraokeWindow() override;
    void closeButtonPressed() override { setVisible (false); }
    /** Pide el nombre del cantante para esta canción (desde el clic derecho de la biblioteca). */
    void signUp (const juce::File& song);
private:
    class Content;
    Hooks hooks;
};
}
