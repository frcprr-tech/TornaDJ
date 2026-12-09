// TornaDJ — pasar un CD a la biblioteca (ventana). AGPLv3.
#pragma once
#include "Ui.h"

namespace torna
{
/** Lee el CD, lo identifica en MusicBrainz, lo ripea con cdparanoia, lo comprueba con AccurateRip
    y lo guarda en Música/Artista/Álbum con etiquetas y carátula. */
class RipWindow : public juce::DocumentWindow
{
public:
    explicit RipWindow (AppContext& c);
    ~RipWindow() override;
    void closeButtonPressed() override;
    /** Lee el índice del CD ahora (para la prueba). */
    void readDisc();
    /** Empieza a ripear con los datos de la ventana (para la prueba). */
    void startRip();
private:
    class Content;
    Content* content = nullptr;
};
} // namespace torna
