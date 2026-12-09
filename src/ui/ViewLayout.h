// TornaDJ — «Mi vista»: dónde va cada panel (lo arma el usuario arrastrando) y el editor.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Ui.h"
#include <array>

namespace torna
{
/** Posición de cada panel en fracciones (0..1) del área bajo la cabecera. */
struct ViewLayout
{
    enum Panel { Waves = 0, DeckA, Mixer, DeckB, Library, Side, Video, NumPanels };
    struct P { bool on = true; juce::Rectangle<float> r; };
    std::array<P, NumPanels> p;
    bool verticalWaves = false;
    juce::String name { "Mi vista" };

    static juce::String panelName (int i);
    static ViewLayout preset (int which);   // 0 clásica · 1 ondas grandes · 2 karaoke · 3 ondas verticales · 4 solo biblioteca y automix
    static juce::StringArray presetNames();
    juce::var toVar() const;
    static ViewLayout fromVar (const juce::var& v);
    juce::String toJson() const { return juce::JSON::toString (toVar(), true); }
    static ViewLayout fromJson (const juce::String& s) { return fromVar (juce::JSON::parse (s)); }
    /** Paneles que se tapan entre sí (para avisar en el editor). */
    bool overlaps (int i) const;

    /** Carpeta donde se guardan las vistas (archivos .tdjvista, para compartir). */
    static juce::File folder();
    static juce::Array<juce::File> savedViews();
};

/** Editor encima de la ventana: arrastra un panel para moverlo y sus bordes para cambiar el tamaño.
    Cada cambio se ve al instante en los paneles de verdad (detrás). */
class LayoutEditor : public juce::Component
{
public:
    LayoutEditor (AppContext& ctx, const ViewLayout& start, std::function<void (const ViewLayout&)> preview,
                  std::function<void (const ViewLayout&, bool keep)> done);
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    bool keyPressed (const juce::KeyPress&) override;
    /** Área de trabajo (la de los paneles) dentro del editor. */
    void setWorkArea (juce::Rectangle<int> a) { work = a; repaint(); }
    const ViewLayout& layout() const { return lay; }

private:
    AppContext& ctx;
    ViewLayout lay, original;
    std::function<void (const ViewLayout&)> preview;
    std::function<void (const ViewLayout&, bool)> done;
    juce::Rectangle<int> work, bar;
    int dragPanel = -1, dragEdges = 0, hover = -1, hoverEdges = 0;   // bordes: 1 izq · 2 der · 4 arriba · 8 abajo
    juce::Rectangle<float> dragStart;
    std::array<ViewLayout::P, ViewLayout::NumPanels> dragStartAll;   // todos al empezar a arrastrar (para empujar sin acumular)
    juce::ToggleButton magnet;
    juce::ComboBox from;
    std::array<juce::ToggleButton, ViewLayout::NumPanels> shows;
    juce::ToggleButton vertical;
    juce::TextEditor name;
    juce::TextButton save, exportB, importB, cancel;
    std::unique_ptr<juce::FileChooser> chooser;

    juce::Rectangle<float> toScreen (juce::Rectangle<float> f) const;
    int hitTest (juce::Point<int> pt, int& edges) const;
    void changed();
    void syncControls();
    /** Imán: acerca los bordes del panel a los bordes de los demás (y de la ventana) si están cerca. */
    juce::Rectangle<float> magnetize (juce::Rectangle<float> r, int edges) const;
    /** Empuja los paneles que quedan debajo del que se mueve (y encoge si ya no caben). */
    void pushOthers (int moved);
    /** Coloca las ondas en vertical entre los platos (o de nuevo en horizontal encima). */
    void placeWaves (bool verticalWaves);
};
} // namespace torna
