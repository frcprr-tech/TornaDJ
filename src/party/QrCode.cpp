// TornaDJ — generador de códigos QR
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "QrCode.h"

namespace torna::qr
{
namespace
{
struct VersionInfo { int total, ecc, blocks, align; };
// corrección L: codewords totales, de corrección por bloque, nº de bloques, posición del 2º patrón de alineación
const VersionInfo kVersions[7] = { {}, { 26, 7, 1, 0 }, { 44, 10, 1, 18 }, { 70, 15, 1, 22 }, { 100, 20, 1, 26 }, { 134, 26, 1, 30 }, { 172, 18, 2, 34 } };

int gfMul (int x, int y)
{
    int z = 0;
    for (int i = 7; i >= 0; --i) { z = (z << 1) ^ ((z >> 7) * 0x11D); z ^= ((y >> i) & 1) * x; }
    return z & 0xFF;
}

std::vector<int> rsDivisor (int degree)
{
    std::vector<int> r ((size_t) degree, 0);
    r[(size_t) degree - 1] = 1;
    int root = 1;
    for (int i = 0; i < degree; ++i)
    {
        for (int j = 0; j < degree; ++j)
        {
            r[(size_t) j] = gfMul (r[(size_t) j], root);
            if (j + 1 < degree) r[(size_t) j] ^= r[(size_t) j + 1];
        }
        root = gfMul (root, 0x02);
    }
    return r;
}

std::vector<int> rsRemainder (const std::vector<int>& data, const std::vector<int>& div)
{
    std::vector<int> r (div.size(), 0);
    for (int b : data)
    {
        const int f = b ^ r[0];
        r.erase (r.begin()); r.push_back (0);
        for (size_t i = 0; i < r.size(); ++i) r[i] ^= gfMul (div[i], f);
    }
    return r;
}

struct Matrix
{
    int n;
    std::vector<std::vector<bool>> mod, fn;
    explicit Matrix (int size) : n (size), mod ((size_t) size, std::vector<bool> ((size_t) size)), fn ((size_t) size, std::vector<bool> ((size_t) size)) {}
    void setFn (int x, int y, bool dark) { mod[(size_t) y][(size_t) x] = dark; fn[(size_t) y][(size_t) x] = true; }
};

void drawFinder (Matrix& m, int cx, int cy)
{
    for (int dy = -4; dy <= 4; ++dy)
        for (int dx = -4; dx <= 4; ++dx)
        {
            const int x = cx + dx, y = cy + dy;
            if (x < 0 || y < 0 || x >= m.n || y >= m.n) continue;
            const int d = std::max (std::abs (dx), std::abs (dy));
            m.setFn (x, y, d != 2 && d != 4);
        }
}

void drawAlign (Matrix& m, int cx, int cy)
{
    for (int dy = -2; dy <= 2; ++dy)
        for (int dx = -2; dx <= 2; ++dx)
            m.setFn (cx + dx, cy + dy, std::max (std::abs (dx), std::abs (dy)) != 1);
}

void drawFormat (Matrix& m, int mask)
{
    const int data = (1 << 3) | mask;   // L = 01
    int rem = data;
    for (int i = 0; i < 10; ++i) rem = (rem << 1) ^ ((rem >> 9) * 0x537);
    const int bits = ((data << 10) | rem) ^ 0x5412;
    auto bit = [bits] (int i) { return ((bits >> i) & 1) != 0; };
    for (int i = 0; i <= 5; ++i) m.setFn (8, i, bit (i));
    m.setFn (8, 7, bit (6)); m.setFn (8, 8, bit (7)); m.setFn (7, 8, bit (8));
    for (int i = 9; i < 15; ++i) m.setFn (14 - i, 8, bit (i));
    for (int i = 0; i < 8; ++i) m.setFn (m.n - 1 - i, 8, bit (i));
    for (int i = 8; i < 15; ++i) m.setFn (8, m.n - 15 + i, bit (i));
    m.setFn (8, m.n - 8, true);
}

bool maskBit (int mask, int x, int y)
{
    switch (mask)
    {
        case 0: return (x + y) % 2 == 0;
        case 1: return y % 2 == 0;
        case 2: return x % 3 == 0;
        case 3: return (x + y) % 3 == 0;
        case 4: return (x / 3 + y / 2) % 2 == 0;
        case 5: return x * y % 2 + x * y % 3 == 0;
        case 6: return (x * y % 2 + x * y % 3) % 2 == 0;
        default: return ((x + y) % 2 + x * y % 3) % 2 == 0;
    }
}

int penalty (const Matrix& m)
{
    int p = 0, dark = 0;
    for (int pass = 0; pass < 2; ++pass)
        for (int a = 0; a < m.n; ++a)
        {
            int run = 1;
            for (int b = 1; b < m.n; ++b)
            {
                const bool c = pass == 0 ? m.mod[(size_t) a][(size_t) b] : m.mod[(size_t) b][(size_t) a];
                const bool prev = pass == 0 ? m.mod[(size_t) a][(size_t) b - 1] : m.mod[(size_t) b - 1][(size_t) a];
                if (c == prev) { if (++run == 5) p += 3; else if (run > 5) ++p; }
                else run = 1;
            }
        }
    for (int y = 0; y + 1 < m.n; ++y)
        for (int x = 0; x + 1 < m.n; ++x)
        {
            const bool c = m.mod[(size_t) y][(size_t) x];
            if (c == m.mod[(size_t) y][(size_t) x + 1] && c == m.mod[(size_t) y + 1][(size_t) x] && c == m.mod[(size_t) y + 1][(size_t) x + 1]) p += 3;
        }
    for (auto& row : m.mod) for (bool b : row) dark += b ? 1 : 0;
    const int total = m.n * m.n;
    p += (std::abs (dark * 20 - total * 10) + total - 1) / total * 10;
    return p;
}
} // namespace

std::vector<std::vector<bool>> encode (const juce::String& text)
{
    const auto utf8 = text.toStdString();
    int ver = 0;
    for (int v = 1; v <= 6; ++v)
    {
        const auto& vi = kVersions[v];
        const int dataBytes = vi.total - vi.ecc * vi.blocks;
        if ((int) utf8.size() + 2 <= dataBytes) { ver = v; break; }
    }
    if (ver == 0) return {};
    const auto& vi = kVersions[ver];
    const int dataBytes = vi.total - vi.ecc * vi.blocks;

    // flujo de bits: modo byte (0100), longitud (8 bits), datos, terminador y relleno
    std::vector<bool> bits;
    auto put = [&bits] (int val, int len) { for (int i = len - 1; i >= 0; --i) bits.push_back (((val >> i) & 1) != 0); };
    put (4, 4); put ((int) utf8.size(), 8);
    for (unsigned char c : utf8) put (c, 8);
    put (0, std::min (4, dataBytes * 8 - (int) bits.size()));
    while (bits.size() % 8) bits.push_back (false);
    std::vector<int> data;
    for (size_t i = 0; i < bits.size(); i += 8) { int b = 0; for (int k = 0; k < 8; ++k) b = (b << 1) | (bits[i + (size_t) k] ? 1 : 0); data.push_back (b); }
    for (int pad = 0xEC; (int) data.size() < dataBytes; pad ^= 0xEC ^ 0x11) data.push_back (pad);

    // bloques y corrección de errores Reed-Solomon, intercalados
    const int perBlock = dataBytes / vi.blocks;
    const auto div = rsDivisor (vi.ecc);
    std::vector<std::vector<int>> dataBlocks, eccBlocks;
    for (int b = 0; b < vi.blocks; ++b)
    {
        std::vector<int> d (data.begin() + b * perBlock, data.begin() + (b + 1) * perBlock);
        eccBlocks.push_back (rsRemainder (d, div));
        dataBlocks.push_back (d);
    }
    std::vector<int> all;
    for (int i = 0; i < perBlock; ++i) for (auto& d : dataBlocks) all.push_back (d[(size_t) i]);
    for (int i = 0; i < vi.ecc; ++i) for (auto& e : eccBlocks) all.push_back (e[(size_t) i]);

    // patrones fijos
    const int n = 17 + 4 * ver;
    Matrix m (n);
    for (int i = 0; i < n; ++i) { m.setFn (6, i, i % 2 == 0); m.setFn (i, 6, i % 2 == 0); }
    drawFinder (m, 3, 3); drawFinder (m, n - 4, 3); drawFinder (m, 3, n - 4);
    if (vi.align > 0) drawAlign (m, vi.align, vi.align);
    drawFormat (m, 0);   // reserva las zonas de formato

    // datos en zigzag desde la esquina inferior derecha
    size_t idx = 0;
    for (int right = n - 1; right >= 1; right -= 2)
    {
        if (right == 6) right = 5;
        for (int vert = 0; vert < n; ++vert)
            for (int j = 0; j < 2; ++j)
            {
                const int x = right - j;
                const bool upward = ((right + 1) & 2) == 0;
                const int y = upward ? n - 1 - vert : vert;
                if (! m.fn[(size_t) y][(size_t) x] && idx < all.size() * 8)
                {
                    m.mod[(size_t) y][(size_t) x] = ((all[idx >> 3] >> (7 - (int) (idx & 7))) & 1) != 0;
                    ++idx;
                }
            }
    }

    // máscara con menor penalización
    int best = 0, bestPenalty = 1 << 30;
    for (int mask = 0; mask < 8; ++mask)
    {
        Matrix t = m;
        for (int y = 0; y < n; ++y) for (int x = 0; x < n; ++x)
            if (! t.fn[(size_t) y][(size_t) x] && maskBit (mask, x, y)) t.mod[(size_t) y][(size_t) x] = ! t.mod[(size_t) y][(size_t) x];
        drawFormat (t, mask);
        const int p = penalty (t);
        if (p < bestPenalty) { bestPenalty = p; best = mask; }
    }
    for (int y = 0; y < n; ++y) for (int x = 0; x < n; ++x)
        if (! m.fn[(size_t) y][(size_t) x] && maskBit (best, x, y)) m.mod[(size_t) y][(size_t) x] = ! m.mod[(size_t) y][(size_t) x];
    drawFormat (m, best);
    return m.mod;
}

juce::Image toImage (const std::vector<std::vector<bool>>& m, int px)
{
    const int n = (int) m.size(), size = (n + 8) * px;
    juce::Image img (juce::Image::RGB, size, size, false);
    juce::Graphics g (img);
    g.fillAll (juce::Colours::white);
    g.setColour (juce::Colours::black);
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x)
            if (m[(size_t) y][(size_t) x]) g.fillRect ((x + 4) * px, (y + 4) * px, px, px);
    return img;
}
} // namespace torna::qr
