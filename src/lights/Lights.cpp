// TornaDJ — luces al ritmo
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Lights.h"
#include "../engine/Structure.h"
#if JUCE_LINUX || JUCE_MAC
 #include <fcntl.h>
 #include <termios.h>
 #include <unistd.h>
#endif

namespace torna::lights
{
Rgb Rgb::hsv (float h, float sat, float v)
{
    h = h - std::floor (h);
    const float i = std::floor (h * 6.0f), f = h * 6.0f - i;
    const float p = v * (1 - sat), q = v * (1 - f * sat), t = v * (1 - (1 - f) * sat);
    switch ((int) i % 6)
    {
        case 0: return { v, t, p }; case 1: return { q, v, p }; case 2: return { p, v, t };
        case 3: return { p, q, v }; case 4: return { t, p, v }; default: return { v, p, q };
    }
}

int channelsOf (Kind k)
{
    switch (k) { case Kind::RGB: return 3; case Kind::RGBW: return 4; case Kind::DimmerRGB: return 4; case Kind::Dimmer: return 1; case Kind::RGBDimmerStrobe: return 5; default: return 3; }
}

juce::String kindName (Kind k)
{
    switch (k)
    {
        case Kind::RGB: return juce::String::fromUTF8 ("RGB (3 canales: rojo, verde, azul) · tiras WLED, focos LED");
        case Kind::RGBW: return juce::String::fromUTF8 ("RGBW (4 canales: rojo, verde, azul, blanco)");
        case Kind::DimmerRGB: return juce::String::fromUTF8 ("Intensidad + RGB (4 canales) · muchos par LED");
        case Kind::Dimmer: return juce::String::fromUTF8 ("Intensidad (1 canal) · dimmer, cabezas sencillas");
        case Kind::RGBDimmerStrobe: return juce::String::fromUTF8 ("RGB + intensidad + estrobo (5 canales)");
        default: return {};
    }
}

juce::String modeName (Mode m)
{
    static const char* n[] = { "Automático (sigue la música)", "Pulso en cada golpe", "Persecución", "Arcoíris", "Estrobo", "Color fijo", "Apagado" };
    return juce::String::fromUTF8 (n[juce::jlimit (0, (int) Mode::Count - 1, (int) m)]);
}

Look Designer::render (const std::vector<Fixture>& fx, const Music& m, double t)
{
    Look look;
    const int n = (int) fx.size();
    const double beats = m.playing && m.bpm > 0 ? m.beats : t * 0.5;     // sin música: respiración lenta
    const double beatFrac = beats - std::floor (beats);
    const int beatIdx = (int) std::floor (beats);
    const int bar = (int) std::floor (beats / 4.0);
    const float e = juce::jlimit (1.0f, 10.0f, m.energy);
    const bool drop = m.section == Section::Chorus;
    const bool calm = m.section == Section::Break || m.section == Section::Intro || m.section == Section::Outro;
    for (int i = 0; i < n; ++i)
    {
        Rgb c;
        float level = 1.0f;
        float strobe = 0.0f;
        switch (this->mode)
        {
            case Mode::Blackout: c = {}; level = 0; break;
            case Mode::Static: c = staticColour; level = 1.0f; break;
            case Mode::Rainbow: c = Rgb::hsv ((float) std::fmod (beats * 0.05 + (double) i / juce::jmax (1, n), 1.0), 1.0f, 1.0f); break;
            case Mode::Pulse:
                c = Rgb::hsv ((float) std::fmod (bar * 0.17, 1.0), 1.0f, 1.0f);
                level = 0.15f + 0.85f * (float) std::exp (-beatFrac * 6.0);
                break;
            case Mode::Chase:
                c = Rgb::hsv ((float) std::fmod (bar * 0.23 + 0.5, 1.0), 1.0f, 1.0f);
                level = (n > 0 && (beatIdx % juce::jmax (1, n)) == i) ? 1.0f : 0.08f;
                break;
            case Mode::Strobe:
                c = { 1.0f, 1.0f, 1.0f };
                level = std::fmod (beats * 4.0, 1.0) < 0.25 ? 1.0f : 0.0f;
                strobe = 1.0f;
                break;
            case Mode::Auto:
            default:
            {
                // la energía elige la paleta: cálida y lenta cuando es suave, saturada y cambiante cuando sube
                const float hueBase = e < 4.5f ? 0.08f + 0.05f * (float) std::sin (t * 0.2)      // ámbar
                                    : e < 7.0f ? (float) std::fmod (0.55 + bar * 0.12, 1.0)        // cian / violeta, cambia por compás
                                               : (float) std::fmod (bar * 0.31 + i * 0.5 / juce::jmax (1, n), 1.0);
                const float hue = (float) std::fmod (hueBase + (e >= 7.0f ? 0.0 : (double) i * 0.04), 1.0);
                c = Rgb::hsv (hue, e < 4.5f ? 0.75f : 1.0f, 1.0f);
                const float base = calm ? 0.25f : 0.3f + 0.04f * e;
                const float pulse = m.playing ? (float) std::exp (-beatFrac * (3.0 + e * 0.5)) : 0.0f;
                level = juce::jlimit (0.0f, 1.0f, base + (1.0f - base) * pulse * (calm ? 0.3f : 1.0f));
                if (e >= 7.0f && n > 1 && ! calm) level *= ((beatIdx + i) % 2 == 0) ? 1.0f : 0.55f;   // alternan izquierda/derecha
                if (drop && strobeOnDrop && m.playing && beatFrac < 0.12 && (beatIdx % 4) == 0) { c = { 1.0f, 1.0f, 1.0f }; level = 1.0f; }
                break;
            }
        }
        level = juce::jlimit (0.0f, 1.0f, level * master);
        look.colours.push_back (c.scaled (level));
        // al universo DMX
        const auto& f = fx[(size_t) i];
        const int a = juce::jlimit (1, 512, f.address) - 1;
        auto put = [&] (int ch, float v) { if (a + ch < 512) look.dmx[(size_t) (a + ch)] = (uint8_t) juce::jlimit (0, 255, (int) std::lround (v * 255.0f)); };
        const float r = c.r, gr = c.g, b = c.b;
        switch (f.kind)
        {
            case Kind::RGB: put (0, r * level); put (1, gr * level); put (2, b * level); break;
            case Kind::RGBW:
            {
                const float w = std::min ({ r, gr, b });   // el blanco se saca a su propio LED
                put (0, (r - w) * level); put (1, (gr - w) * level); put (2, (b - w) * level); put (3, w * level);
                break;
            }
            case Kind::DimmerRGB: put (0, level); put (1, r); put (2, gr); put (3, b); break;
            case Kind::Dimmer: put (0, level * (0.3f * c.r + 0.59f * c.g + 0.11f * c.b)); break;
            case Kind::RGBDimmerStrobe: put (0, r); put (1, gr); put (2, b); put (3, level); put (4, strobe > 0 ? 0.8f : 0.0f); break;
            default: break;
        }
    }
    return look;
}

// ------------------------------------------------------------------------------------------------
juce::MemoryBlock artNetPacket (const std::array<uint8_t, 512>& dmx, int universe, uint8_t sequence)
{
    juce::MemoryOutputStream o;
    o.write ("Art-Net", 8);                              // con el cero final
    o.writeByte (0x00); o.writeByte (0x50);              // OpDmx (0x5000, little endian)
    o.writeByte (0); o.writeByte (14);                   // versión del protocolo
    o.writeByte ((char) sequence); o.writeByte (0);      // secuencia, físico
    o.writeByte ((char) (universe & 0xff)); o.writeByte ((char) ((universe >> 8) & 0x7f));
    o.writeByte (0x02); o.writeByte (0x00);              // 512 canales (big endian)
    o.write (dmx.data(), 512);
    return o.getMemoryBlock();
}

juce::MemoryBlock sacnPacket (const std::array<uint8_t, 512>& dmx, int universe, uint8_t sequence, const uint8_t cid[16])
{
    juce::MemoryOutputStream o;
    auto be16 = [&] (int v) { o.writeByte ((char) ((v >> 8) & 0xff)); o.writeByte ((char) (v & 0xff)); };
    auto be32 = [&] (juce::uint32 v) { be16 ((int) (v >> 16)); be16 ((int) (v & 0xffff)); };
    const int total = 638;
    // capa raíz
    be16 (0x0010); be16 (0x0000);
    o.write ("ASC-E1.17\0\0\0", 12);
    be16 (0x7000 | (total - 16)); be32 (0x00000004); o.write (cid, 16);
    // capa de trama
    be16 (0x7000 | (total - 38)); be32 (0x00000002);
    char name[64] {}; std::strncpy (name, "TornaDJ", 63); o.write (name, 64);
    o.writeByte (100); be16 (0); o.writeByte ((char) sequence); o.writeByte (0); be16 (universe);
    // capa DMP
    be16 (0x7000 | (total - 115)); o.writeByte ((char) 0x02); o.writeByte ((char) 0xa1); be16 (0x0000); be16 (0x0001); be16 (513);
    o.writeByte (0);                                     // código de inicio
    o.write (dmx.data(), 512);
    return o.getMemoryBlock();
}

juce::MemoryBlock enttecProPacket (const std::array<uint8_t, 512>& dmx)
{
    juce::MemoryOutputStream o;
    o.writeByte ((char) 0x7e); o.writeByte (6);          // «enviar DMX»
    o.writeByte ((char) (513 & 0xff)); o.writeByte ((char) (513 >> 8));
    o.writeByte (0);
    o.write (dmx.data(), 512);
    o.writeByte ((char) 0xe7);
    return o.getMemoryBlock();
}

// ------------------------------------------------------------------------------------------------
bool Sender::start (Output o, const juce::String& t, int uni, juce::String& error)
{
    stop();
    output = o; target = t.trim(); universe = juce::jlimit (0, 32767, uni);
    for (auto& b : cid) b = (uint8_t) juce::Random::getSystemRandom().nextInt (256);
    if (o == Output::EnttecUsb)
    {
#if JUCE_LINUX || JUCE_MAC
        const auto dev = target.isEmpty() ? juce::String ("/dev/ttyUSB0") : target;
        serialFd = ::open (dev.toRawUTF8(), O_RDWR | O_NOCTTY | O_NONBLOCK);
        if (serialFd < 0) { error = juce::String::fromUTF8 ("no se pudo abrir ") + dev + juce::String::fromUTF8 (" (¿conectada? ¿tu usuario está en el grupo dialout?)"); return false; }
        termios tio {};
        tcgetattr (serialFd, &tio); cfmakeraw (&tio); cfsetospeed (&tio, B115200); cfsetispeed (&tio, B115200);
        tcsetattr (serialFd, TCSANOW, &tio);
#else
        error = "no disponible"; return false;
#endif
    }
    else
    {
        udp = std::make_unique<juce::DatagramSocket> (true);
        if (! udp->bindToPort (0)) { error = juce::String::fromUTF8 ("no se pudo abrir la red"); udp.reset(); return false; }
    }
    startThread();
    return true;
}

void Sender::stop()
{
    signalThreadShouldExit();
    stopThread (2000);
    // al apagar se mandan las luces a negro
    if (udp != nullptr || serialFd >= 0)
    {
        std::array<uint8_t, 512> zero {};
        if (output == Output::ArtNet && udp) { auto p = artNetPacket (zero, universe, ++seq); udp->write (target.isEmpty() ? "255.255.255.255" : target, 6454, p.getData(), (int) p.getSize()); }
        if (output == Output::Sacn && udp) { auto p = sacnPacket (zero, universe, ++seq, cid); udp->write (target.isEmpty() ? "239.255." + juce::String ((universe >> 8) & 0xff) + "." + juce::String (universe & 0xff) : target, 5568, p.getData(), (int) p.getSize()); }
    }
    udp.reset();
#if JUCE_LINUX || JUCE_MAC
    if (serialFd >= 0) { ::close (serialFd); serialFd = -1; }
#endif
}

void Sender::run()
{
    const double t0 = juce::Time::getMillisecondCounterHiRes() * 0.001;
    while (! threadShouldExit())
    {
        const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
        Music m;
        if (music) m = music();
        std::vector<Fixture> fx;
        { const juce::ScopedLock sl (lock); fx = fixtures; }
        auto look = design.render (fx, m, now - t0);
        { const juce::ScopedLock sl (lock); last = look.colours; }
        juce::MemoryBlock p;
        if (output == Output::ArtNet) p = artNetPacket (look.dmx, universe, ++seq);
        else if (output == Output::Sacn) p = sacnPacket (look.dmx, universe, ++seq, cid);
        else p = enttecProPacket (look.dmx);
        if (udp != nullptr)
        {
            const auto host = target.isNotEmpty() ? target
                            : (output == Output::ArtNet ? juce::String ("255.255.255.255") : "239.255." + juce::String ((universe >> 8) & 0xff) + "." + juce::String (universe & 0xff));
            udp->write (host, output == Output::ArtNet ? 6454 : 5568, p.getData(), (int) p.getSize());
        }
#if JUCE_LINUX || JUCE_MAC
        else if (serialFd >= 0) { const auto w = ::write (serialFd, p.getData(), p.getSize()); juce::ignoreUnused (w); }
#endif
        ++framesSent;
        const double next = now + 1.0 / 40.0;
        while (! threadShouldExit() && juce::Time::getMillisecondCounterHiRes() * 0.001 < next) juce::Thread::sleep (2);
    }
}
} // namespace torna::lights
