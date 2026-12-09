#pragma once

#include "Ui.h"

namespace torna
{
/** Ondas desplazables de los dos platos, una sobre otra, con rejilla de tiempos. */
class WaveformView : public juce::Component
{
public:
    explicit WaveformView (AppContext& c) : ctx (c) { setOpaque (true); }

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    double secondsVisible = 8.0;

private:
    void paintLane (juce::Graphics&, int deck, juce::Rectangle<int> area);
    void paintContent (juce::Graphics&);
    juce::Image buffer;
    /** Carriles: A y B (o A, B, C y D en el modo de 4 platos). */
    std::vector<int> laneDecks() const { return ctx.fourDecks ? std::vector<int> { 0, 1, 2, 3 } : std::vector<int> { 0, 1 }; }
    AppContext& ctx;
    int dragDeck = -1;
    float lastX = 0;
};

/** Dibuja columnas de forma de onda en 3 capas (graves oscuros, medios, agudos claros). */
void drawWaveColumn (juce::Graphics& g, const WaveBin& b, float x, float w, float midY, float halfH, juce::Colour c, float alpha);
} // namespace torna
