// TornaDJ — luces al ritmo: DMX por Art-Net, sACN (E1.31) o interfaz USB Enttec, y WLED
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "../engine/Common.h"
#include <functional>

namespace torna::lights
{
/** Color de luz (0-1 por canal); no depende de la parte gráfica de JUCE. */
struct Rgb
{
    float r = 0, g = 0, b = 0;
    static Rgb hsv (float h, float s, float v);
    Rgb scaled (float k) const { return { r * k, g * k, b * k }; }
    juce::uint32 argb() const { auto c = [] (float x) { return (juce::uint32) juce::jlimit (0, 255, (int) std::lround (x * 255.0f)); }; return 0xff000000u | (c (r) << 16) | (c (g) << 8) | c (b); }
};

/** Tipo de aparato DMX (cuántos canales usa y qué significa cada uno). */
enum class Kind { RGB = 0, RGBW, DimmerRGB, Dimmer, RGBDimmerStrobe, Count };
int channelsOf (Kind k);
juce::String kindName (Kind k);

struct Fixture
{
    juce::String name;
    int address = 1;          // primer canal DMX (1-512)
    Kind kind = Kind::RGB;
};

enum class Mode { Auto = 0, Pulse, Chase, Rainbow, Strobe, Static, Blackout, Count };
juce::String modeName (Mode m);

/** Lo que pasa en la música en este instante (lo calcula la interfaz a partir del motor). */
struct Music
{
    bool playing = false;
    double bpm = 0, beats = 0;      // tiempos desde el principio (con fracción)
    float energy = 5;               // 1-10
    float level = 0;                // 0-1, nivel del master
    int section = -1;               // parte de la canción (Section::Kind) o -1
};

struct Look
{
    std::array<uint8_t, 512> dmx {};
    std::vector<Rgb> colours;    // un color por aparato (vista previa)
};

/** Decide los colores y la intensidad de cada aparato. */
class Designer
{
public:
    Mode mode = Mode::Auto;
    float master = 1.0f;                  // 0-1
    Rgb staticColour { 1.0f, 0.54f, 0.0f };
    bool strobeOnDrop = true;
    Look render (const std::vector<Fixture>& fixtures, const Music& m, double seconds);
};

/** Salidas: paquetes listos para enviar (separados para poder probarlos). */
juce::MemoryBlock artNetPacket (const std::array<uint8_t, 512>& dmx, int universe, uint8_t sequence);
juce::MemoryBlock sacnPacket (const std::array<uint8_t, 512>& dmx, int universe, uint8_t sequence, const uint8_t cid[16]);
juce::MemoryBlock enttecProPacket (const std::array<uint8_t, 512>& dmx);

enum class Output { ArtNet = 0, Sacn, EnttecUsb, Count };

/** Hilo que envía 40 imágenes por segundo a la salida elegida. */
class Sender : private juce::Thread
{
public:
    Sender() : juce::Thread ("TornaDJ luces") {}
    ~Sender() override { stop(); }
    std::function<Music()> music;                  // se llama desde el hilo de luces: solo atómicos
    bool start (Output o, const juce::String& target, int universe, juce::String& error);
    void stop();
    bool isRunning() const { return isThreadRunning(); }
    void setFixtures (const std::vector<Fixture>& f) { const juce::ScopedLock sl (lock); fixtures = f; }
    Designer& designer() { return design; }
    /** Última imagen enviada (para la vista previa). */
    std::vector<Rgb> preview() const { const juce::ScopedLock sl (lock); return last; }
    std::atomic<int> framesSent { 0 };
private:
    void run() override;
    juce::CriticalSection lock;
    std::vector<Fixture> fixtures;
    std::vector<Rgb> last;
    Designer design;
    Output output = Output::ArtNet;
    juce::String target;
    int universe = 0;
    std::unique_ptr<juce::DatagramSocket> udp;
    int serialFd = -1;
    uint8_t seq = 0;
    uint8_t cid[16] {};
};
} // namespace torna::lights
