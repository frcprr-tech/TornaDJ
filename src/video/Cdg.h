// TornaDJ — karaoke CD+G (MP3+G): la «cancion.cdg» que acompaña a «cancion.mp3» se dibuja como vídeo.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <juce_graphics/juce_graphics.h>
#include <array>
#include <vector>

namespace torna::video
{
/**
    Intérprete de subcódigos CD+G: 300 paquetes de 24 bytes por segundo que dibujan, en una pantalla de
    300×216 con 16 colores, bloques de 6×12 píxeles (normales y en XOR), rellenos, bordes, desplazamientos
    y la paleta. Para un instante dado se aplican los paquetes hasta ese punto (si se salta hacia atrás,
    se vuelve a empezar desde el principio: son pocos datos y va muy rápido).
*/
class CdgPlayer
{
public:
    static constexpr int kW = 300, kH = 216;
    /** Lee el archivo .cdg entero (unos pocos MB). false si no parece CD+G. */
    bool load (const juce::File& cdgFile);
    /** La pantalla en el segundo «seconds» (imagen de 300×216). */
    juce::Image render (double seconds);
    double durationSeconds() const { return (double) (data.size() / 24) / 300.0; }

    /** El .cdg que acompaña a un audio (mismo nombre, extensión .cdg o .CDG), o un File vacío. */
    static juce::File companionFor (const juce::File& audio);

private:
    void reset();
    void apply (const unsigned char* packet);
    void tile (const unsigned char* d, bool xorMode);
    void scroll (const unsigned char* d, bool copy);

    std::vector<unsigned char> data;
    std::array<unsigned char, kW * kH> pixels {};
    std::array<juce::PixelARGB, 16> palette {};
    size_t next = 0;           // siguiente paquete por aplicar
    int hOffset = 0, vOffset = 0;
    bool dirty = true;
    juce::Image image;
};
} // namespace torna::video
