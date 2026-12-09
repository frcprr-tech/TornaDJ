// TornaDJ — karaoke CD+G (MP3+G). SPDX-License-Identifier: AGPL-3.0-or-later
#include "Cdg.h"

namespace torna::video
{
juce::File CdgPlayer::companionFor (const juce::File& audio)
{
    for (auto ext : { ".cdg", ".CDG", ".Cdg" })
        if (auto f = audio.withFileExtension (ext); f.existsAsFile()) return f;
    return {};
}

bool CdgPlayer::load (const juce::File& cdgFile)
{
    juce::MemoryBlock mb;
    if (! cdgFile.loadFileAsData (mb) || mb.getSize() < 24 * 300) return false;   // menos de 1 s: no es un .cdg
    data.assign ((const unsigned char*) mb.getData(), (const unsigned char*) mb.getData() + mb.getSize());
    // ¿hay paquetes CD+G (orden 9) de verdad?
    int cdgPackets = 0;
    for (size_t i = 0; i + 24 <= data.size() && i < 24 * 3000; i += 24) if ((data[i] & 0x3F) == 0x09) ++cdgPackets;
    if (cdgPackets == 0) { data.clear(); return false; }
    reset();
    return true;
}

void CdgPlayer::reset()
{
    pixels.fill (0);
    for (auto& c : palette) c = juce::PixelARGB (255, 0, 0, 0);
    next = 0;
    hOffset = vOffset = 0;
    dirty = true;
}

juce::Image CdgPlayer::render (double seconds)
{
    const size_t total = data.size() / 24;
    const size_t target = (size_t) juce::jlimit (0.0, (double) total, seconds * 300.0);
    if (target < next) reset();   // se saltó hacia atrás: desde el principio
    while (next < target) { apply (&data[next * 24]); ++next; }
    if (dirty || ! image.isValid())
    {
        // imagen nueva cada vez que cambia: quien dibuja la anterior puede seguir usándola sin que cambie debajo
        juce::Image fresh (juce::Image::ARGB, kW, kH, false, juce::SoftwareImageType());
        {
        juce::Image::BitmapData bd (fresh, juce::Image::BitmapData::writeOnly);
        for (int y = 0; y < kH; ++y)
            for (int x = 0; x < kW; ++x)
            {
                // los desplazamientos finos (0-5 px en horizontal, 0-11 en vertical) mueven lo que se ve
                const int sx = juce::jlimit (0, kW - 1, x + hOffset), sy = juce::jlimit (0, kH - 1, y + vOffset);
                *(juce::PixelARGB*) bd.getPixelPointer (x, y) = palette[(size_t) pixels[(size_t) (sy * kW + sx)] & 15];
            }
        }
        image = fresh;
        dirty = false;
    }
    return image;
}

void CdgPlayer::apply (const unsigned char* p)
{
    if ((p[0] & 0x3F) != 0x09) return;   // no es un paquete de gráficos
    const int instr = p[1] & 0x3F;
    unsigned char d[16];
    for (int i = 0; i < 16; ++i) d[i] = (unsigned char) (p[4 + i] & 0x3F);
    switch (instr)
    {
        case 1:   // llenar la pantalla de un color
            if ((d[1] & 0x0F) == 0) { pixels.fill ((unsigned char) (d[0] & 0x0F)); dirty = true; }
            break;
        case 2:   // color del borde (6 px a los lados, 12 arriba y abajo)
        {
            const auto c = (unsigned char) (d[0] & 0x0F);
            for (int y = 0; y < kH; ++y)
                for (int x = 0; x < kW; ++x)
                    if (x < 6 || x >= kW - 6 || y < 12 || y >= kH - 12) pixels[(size_t) (y * kW + x)] = c;
            dirty = true;
            break;
        }
        case 6:  tile (d, false); break;
        case 38: tile (d, true); break;
        case 20: scroll (d, false); break;
        case 24: scroll (d, true); break;
        case 30: case 31:   // paleta: 8 colores de 12 bits (4 por componente)
            for (int i = 0; i < 8; ++i)
            {
                const int a = d[i * 2], b = d[i * 2 + 1];
                const int r = (a >> 2) & 0x0F, g = ((a & 0x03) << 2) | ((b >> 4) & 0x03), bl = b & 0x0F;
                palette[(size_t) (i + (instr == 31 ? 8 : 0))] = juce::PixelARGB (255, (juce::uint8) (r * 17), (juce::uint8) (g * 17), (juce::uint8) (bl * 17));
            }
            dirty = true;
            break;
        default: break;   // 28 (color transparente) y otros: no hacen falta para verlo
    }
}

void CdgPlayer::tile (const unsigned char* d, bool xorMode)
{
    const int c0 = d[0] & 0x0F, c1 = d[1] & 0x0F;
    const int row = d[2] & 0x1F, col = d[3] & 0x3F;
    const int x0 = col * 6, y0 = row * 12;
    if (x0 + 6 > kW || y0 + 12 > kH) return;
    for (int r = 0; r < 12; ++r)
    {
        const int bits = d[4 + r];
        for (int i = 0; i < 6; ++i)
        {
            const int c = (bits >> (5 - i)) & 1 ? c1 : c0;
            auto& px = pixels[(size_t) ((y0 + r) * kW + x0 + i)];
            px = (unsigned char) (xorMode ? (px ^ c) : c);
        }
    }
    dirty = true;
}

void CdgPlayer::scroll (const unsigned char* d, bool copy)
{
    const auto fill = (unsigned char) (d[0] & 0x0F);
    const int hs = d[1] & 0x3F, vs = d[2] & 0x3F;
    const int hCmd = (hs & 0x30) >> 4, vCmd = (vs & 0x30) >> 4;
    hOffset = juce::jmin (5, hs & 0x07);
    vOffset = juce::jmin (11, vs & 0x0F);
    const int dx = hCmd == 1 ? 6 : hCmd == 2 ? -6 : 0;
    const int dy = vCmd == 1 ? 12 : vCmd == 2 ? -12 : 0;
    if (dx != 0 || dy != 0)
    {
        std::array<unsigned char, kW * kH> out {};
        for (int y = 0; y < kH; ++y)
            for (int x = 0; x < kW; ++x)
            {
                int sx = x - dx, sy = y - dy;
                const bool outside = sx < 0 || sx >= kW || sy < 0 || sy >= kH;
                if (outside && ! copy) { out[(size_t) (y * kW + x)] = fill; continue; }
                sx = (sx + kW) % kW; sy = (sy + kH) % kH;   // «copiar»: lo que sale por un lado entra por el otro
                out[(size_t) (y * kW + x)] = pixels[(size_t) (sy * kW + sx)];
            }
        pixels = out;
    }
    dirty = true;
}
} // namespace torna::video
