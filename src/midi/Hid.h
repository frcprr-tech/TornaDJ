// TornaDJ — controladoras HID (las que no hablan MIDI: Traktor Kontrol, algunas Pioneer, Hercules…)
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "midi/MidiMapper.h"
#include <map>
#include <set>

namespace torna
{
/**
    Puente HID → MIDI virtual. Cada reporte HID es una fila de bytes; TornaDJ compara cada reporte
    con el anterior y convierte los cambios en mensajes MIDI internos que entiende la asignación
    normal (con «Aprender»):
      · cada bit que cambia (botones)                 → nota, canales 9-16 (número = byte·8 + bit)
      · cada byte que cambia (faders, perillas)       → CC absoluto, canales 9-12 (rango calibrado solo)
      · cada byte como contador (ruedas jog, encoders) → CC relativo 64 ± n, canales 13-16
    Con reportes numerados, la dirección es número·64 + byte: los botones caben en los reportes 0-1
    y los faders y ruedas en los 0-7 (lo habitual en las controladoras DJ).
    Al aprender, TornaDJ observa el movimiento un instante y elige el control que más cambió del
    tipo que necesita la acción (botón, fader o rueda).
*/
class HidBridge : private juce::Thread
{
public:
    struct Device { juce::String path, name; int vendor = 0, product = 0; };
    static std::vector<Device> list();
    static bool isDjVendor (int vendor);

    explicit HidBridge (MidiMapper& m);
    ~HidBridge() override;

    bool open (const juce::String& path, juce::String& error);
    void close();
    bool isOpen() const { return fd >= 0; }
    juce::String currentPath() const { return path; }
    std::atomic<int> reports { 0 };
    bool numbered = false;   // el aparato antepone el número de reporte (se lee de su descriptor)
    static bool descriptorUsesReportIds (const std::vector<juce::uint8>& descriptor);

    /** Procesa un reporte (lo usa el hilo lector; también las pruebas). */
    void feed (const juce::uint8* data, int size, double nowSeconds);
    /** Llamar de vez en cuando (también lo hace el hilo): cierra el aprendizaje pendiente. */
    void tick (double nowSeconds);
    std::function<void (const juce::MidiMessage&)> emit;   // de serie: al MidiMapper

    static constexpr int kNoteChannel = 8, kAbsChannel = 8, kRelChannel = 12;   // 0-15 (notas y CC no se mezclan)

private:
    void run() override;
    MidiMapper& mapper;
    int fd = -1;
    juce::String path;
    std::map<int, std::vector<juce::uint8>> last;   // último reporte de cada número
    std::array<juce::uint8, 1024> lo {}, hi {};
    // aprendizaje: cuántos cambios tuvo cada bit / byte desde el primer movimiento
    double learnStart = -1;
    std::map<int, int> bitFlips, byteChanges;
    std::map<int, std::set<int>> byteValues;
    juce::CriticalSection learnLock;
};
} // namespace torna
