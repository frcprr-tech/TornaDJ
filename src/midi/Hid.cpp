// TornaDJ — controladoras HID
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "midi/Hid.h"
#if JUCE_LINUX
 #include <fcntl.h>
 #include <unistd.h>
 #include <poll.h>
#endif

namespace torna
{
bool HidBridge::isDjVendor (int v)
{
    // Native Instruments, Pioneer/AlphaTheta, inMusic (Denon, Numark), Hercules, Reloop, Allen & Heath, Roland, Akai
    for (int x : { 0x17cc, 0x2b73, 0x08e4, 0x15e4, 0x06f8, 0x200c, 0x22f0, 0x0582, 0x09e8 }) if (v == x) return true;
    return false;
}

std::vector<HidBridge::Device> HidBridge::list()
{
    std::vector<Device> out;
#if JUCE_LINUX
    for (const auto& it : juce::RangedDirectoryIterator (juce::File ("/sys/class/hidraw"), false, "hidraw*", juce::File::findDirectories | juce::File::findFiles))
    {
        const auto ue = it.getFile().getChildFile ("device/uevent").loadFileAsString();
        Device d;
        d.path = "/dev/" + it.getFile().getFileName();
        for (auto& line : juce::StringArray::fromLines (ue))
        {
            if (line.startsWith ("HID_NAME=")) d.name = line.fromFirstOccurrenceOf ("=", false, false);
            if (line.startsWith ("HID_ID="))
            {
                auto p = juce::StringArray::fromTokens (line.fromFirstOccurrenceOf ("=", false, false), ":", "");
                if (p.size() == 3) { d.vendor = p[1].getHexValue32(); d.product = p[2].getHexValue32(); }
            }
        }
        const auto lower = d.name.toLowerCase();
        if (lower.contains ("keyboard") || lower.contains ("mouse") || lower.contains ("touchpad") || lower.contains ("teclado")) continue;
        out.push_back (d);
    }
    std::sort (out.begin(), out.end(), [] (const Device& a, const Device& b) { return isDjVendor (a.vendor) > isDjVendor (b.vendor); });
#endif
    return out;
}

bool HidBridge::descriptorUsesReportIds (const std::vector<juce::uint8>& d)
{
    // recorre los elementos del descriptor HID buscando «Report ID» (0x85)
    size_t i = 0;
    while (i < d.size())
    {
        const juce::uint8 p = d[i];
        if (p == 0xFE) { if (i + 1 >= d.size()) break; i += 3 + d[i + 1]; continue; }   // elemento largo
        const int sz = (p & 3) == 3 ? 4 : (p & 3);
        if ((p & 0xFC) == 0x84) return true;
        i += 1 + (size_t) sz;
    }
    return false;
}

HidBridge::HidBridge (MidiMapper& m) : juce::Thread ("TornaDJ HID"), mapper (m)
{
    emit = [this] (const juce::MidiMessage& msg) { mapper.handleIncomingMidiMessage (nullptr, msg); };
}

HidBridge::~HidBridge() { close(); }

bool HidBridge::open (const juce::String& p, juce::String& error)
{
    close();
#if JUCE_LINUX
    fd = ::open (p.toRawUTF8(), O_RDONLY | O_NONBLOCK);
    if (fd < 0)
    {
        error = errno == EACCES ? juce::String::fromUTF8 ("Sin permiso para leer el aparato: instala el paquete de TornaDJ (trae la regla udev) o ejecuta «sudo chmod a+r ") + p + "»"
                                : juce::String::fromUTF8 ("No se pudo abrir ") + p;
        return false;
    }
    path = p; last.clear();
    {
        juce::MemoryBlock mb;
        juce::File ("/sys/class/hidraw/" + juce::File (p).getFileName() + "/device/report_descriptor").loadFileAsData (mb);
        std::vector<juce::uint8> desc ((const juce::uint8*) mb.getData(), (const juce::uint8*) mb.getData() + mb.getSize());
        numbered = descriptorUsesReportIds (desc);
    }
    startThread();
    return true;
#else
    juce::ignoreUnused (p);
    error = juce::String::fromUTF8 ("Las controladoras HID solo funcionan en Linux por ahora");
    return false;
#endif
}

void HidBridge::close()
{
    signalThreadShouldExit();
    stopThread (1000);
#if JUCE_LINUX
    if (fd >= 0) ::close (fd);
#endif
    fd = -1; path = {};
}

void HidBridge::run()
{
#if JUCE_LINUX
    std::array<juce::uint8, 1024> buf {};
    while (! threadShouldExit())
    {
        pollfd pf { fd, POLLIN, 0 };
        const int r = ::poll (&pf, 1, 50);
        const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
        if (r > 0 && (pf.revents & POLLIN))
        {
            const auto n = ::read (fd, buf.data(), buf.size());
            if (n > 0) feed (buf.data(), (int) n, now);
        }
        else if (r > 0 && (pf.revents & (POLLERR | POLLHUP))) break;   // desconectada
        tick (now);
    }
#endif
}

void HidBridge::feed (const juce::uint8* d, int size, double now)
{
    ++reports;
    if (size <= 0) return;
    size = juce::jmin (size, 64);
    // reportes numerados: el primer byte dice qué reporte es; cada número se compara con su anterior
    const int id = numbered ? (d[0] & 0x0f) : 0;
    auto& prev = last[id];
    if ((int) prev.size() != size)
    {
        prev.assign (d, d + size);
        for (int i = 0; i < size; ++i) lo[(size_t) (id * 64 + i)] = hi[(size_t) (id * 64 + i)] = d[i];
        return;
    }
    const bool learning = mapper.learningAction() >= 0;
    for (int i = numbered ? 1 : 0; i < size; ++i)
    {
        const juce::uint8 a = prev[(size_t) i], b = d[i];
        if (a == b) continue;
        const int key = id * 64 + i;   // la «dirección» del control: número de reporte y byte
        auto& L = lo[(size_t) key]; auto& H = hi[(size_t) key];
        L = juce::jmin (L, b); H = juce::jmax (H, b);
        if (learning)
        {
            const juce::ScopedLock sl (learnLock);
            if (learnStart < 0) learnStart = now;
            for (int bit = 0; bit < 8; ++bit) if (((a ^ b) >> bit) & 1) ++bitFlips[key * 8 + bit];
            ++byteChanges[key];
            byteValues[key].insert (b);
            continue;
        }
        // botones
        for (int bit = 0; bit < 8; ++bit)
            if (((a ^ b) >> bit) & 1)
            {
                const int idx = key * 8 + bit;
                if (idx >= 1024) continue;
                const bool on = (b >> bit) & 1;
                emit (on ? juce::MidiMessage::noteOn (kNoteChannel + 1 + idx / 128, idx % 128, (juce::uint8) 127)
                         : juce::MidiMessage::noteOff (kNoteChannel + 1 + idx / 128, idx % 128));
            }
        if (key < 512)
        {
            // fader / perilla: rango calibrado con lo que se ha visto
            const int range = juce::jmax (1, H - L);
            const int v = range < 8 ? b / 2 : juce::jlimit (0, 127, (b - L) * 127 / range);
            emit (juce::MidiMessage::controllerEvent (kAbsChannel + 1 + key / 128, key % 128, v));
            // rueda: diferencia con vuelta (255 → 0 es +1)
            int delta = (int) b - (int) a;
            if (delta > 127) delta -= 256; else if (delta < -128) delta += 256;
            emit (juce::MidiMessage::controllerEvent (kRelChannel + 1 + key / 128, key % 128, juce::jlimit (1, 127, 64 + delta)));
        }
    }
    prev.assign (d, d + size);
}

void HidBridge::tick (double now)
{
    int msgType = -1, number = 0, channel = 0;
    {
        const juce::ScopedLock sl (learnLock);
        const int act = mapper.learningAction();
        if (act < 0) { learnStart = -1; bitFlips.clear(); byteChanges.clear(); byteValues.clear(); return; }
        if (learnStart < 0 || now - learnStart < 0.4) return;
        const auto kind = mapper.actions()[(size_t) act].kind;
        if (kind == MidiMapper::Kind::Button)
        {
            int best = -1, n = 0;
            for (auto& [k, c] : bitFlips) if (c > n) { n = c; best = k; }
            if (best >= 0 && best < 1024) { msgType = 0; channel = kNoteChannel + best / 128; number = best % 128; }
        }
        else
        {
            int best = -1; size_t n = 0;
            for (auto& [k, vals] : byteValues) if (k < 512 && (vals.size() > n || (kind == MidiMapper::Kind::Relative && vals.size() == n && byteChanges[k] > byteChanges[best]))) { n = vals.size(); best = k; }
            if (best >= 0) { msgType = 1; number = best % 128; channel = (kind == MidiMapper::Kind::Relative ? kRelChannel : kAbsChannel) + best / 128; }
        }
        learnStart = -1; bitFlips.clear(); byteChanges.clear(); byteValues.clear();
    }
    if (msgType == 0) emit (juce::MidiMessage::noteOn (channel + 1, number, (juce::uint8) 127));
    else if (msgType == 1) emit (juce::MidiMessage::controllerEvent (channel + 1, number, 100));
}
} // namespace torna
