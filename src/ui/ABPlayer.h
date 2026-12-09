// TornaDJ — comparar antes y después: un reproductor que cambia entre el original (A), el procesado (B) y «lo que
// se quitó» (C) en el mismo instante y con el volumen igualado (si no, el que suena más fuerte siempre parece
// mejor). Incluye la prueba ciega ABX para comprobar si la diferencia se oye de verdad.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Ui.h"

namespace torna
{
class ABPlayer : public juce::Component, private juce::Timer
{
public:
    explicit ABPlayer (AppContext& c);
    ~ABPlayer() override;

    /** Pone el audio a comparar (se copia). C puede estar vacío. */
    void setAudio (juce::AudioBuffer<float> a, double rateA, juce::AudioBuffer<float> b, double rateB,
                   juce::AudioBuffer<float> c = {}, double rateC = 0,
                   const juce::String& labelA = {}, const juce::String& labelB = {}, const juce::String& labelC = {},
                   const std::array<float, 3>* knownLufs = nullptr);
    /** Sonoridad de A, B y C (para igualarlas). Tarda: llamarla en segundo plano y pasar el resultado a setAudio,
        así la ventana no se congela con canciones enteras. */
    static std::array<float, 3> measureLufs (const juce::AudioBuffer<float>& a, double rateA, const juce::AudioBuffer<float>& b, double rateB,
                                             const juce::AudioBuffer<float>& c = {}, double rateC = 0);
    void clear();
    bool hasAudio() const { return au != nullptr; }
    void stop();
    /** Vuelve a calcular la igualación de volumen (si cambió algo). */
    void select (int which);
    double position() const;
    void setLoop (double t0, double t1);
    /** Barra espaciadora: A ↔ B. */
    bool keyPressed (const juce::KeyPress& k) override;

    void paint (juce::Graphics& g) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    std::function<void (double)> onPosition;
    void setPlaceholder (const juce::String& t) { placeholder = t; repaint(); }   // para que otra vista dibuje el cursor

private:
    void timerCallback() override;
    void updateGains();
    void startAbx();
    void abxAnswer (int saidX);
    juce::Rectangle<int> barArea() const;

    AppContext& ctx;
    std::unique_ptr<AudioEngine::Audition> au;
    juce::TextButton play, btnA, btnB, btnC, abx, abxA, abxB, abxPlayX, abxIsA, abxIsB, abxEnd;
    juce::ToggleButton matchLevel { juce::String::fromUTF8 ("Volumen igualado") };
    juce::ComboBox route;
    juce::Slider volume;
    juce::String labels[3];
    float lufs[3] { 0, 0, 0 };
    bool abxOn = false;
    int abxX = 0, abxTrials = 0, abxRight = 0, abxListening = 0;
    juce::String abxText, placeholder;
    double loop0 = -1, loop1 = -1, dragStart = -1;
};
} // namespace torna
