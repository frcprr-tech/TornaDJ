// TornaDJ — marcas de letra y stems de IA en las listas
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Ui.h"
#include "engine/Lyrics.h"
#include "engine/StemSeparator.h"

namespace torna
{
int MediaMarks::get (const juce::String& path)
{
    {
        const juce::ScopedLock sl (lock);
        if (auto it = cache.find (path); it != cache.end()) return it->second;
    }
    const juce::File f (path);
    const int m = (Lyrics::existsFor (f) ? Lyrics : 0) | (stems::hasDemucsCache (f) ? HqStems : 0);
    const juce::ScopedLock sl (lock);
    cache[path] = m;
    return m;
}

juce::Colour MediaMarks::colourFor (int m, juce::Colour normal)
{
    if ((m & Lyrics) && (m & HqStems)) return juce::Colour (0xffff7ab8);   // lista para karaoke
    if (m & Lyrics) return juce::Colour (0xffffc857);
    if (m & HqStems) return juce::Colour (0xffb08cff);
    return normal;
}

void MediaMarks::drawBadges (juce::Graphics& g, int m, juce::Rectangle<int> area)
{
    // pastillas pequeñas a la derecha: «LETRA» y «IA»
    auto r = area.reduced (0, juce::jmax (2, area.getHeight() / 2 - 8));
    g.setFont (uiFont (9.5f, true));
    auto pill = [&] (const juce::String& t, juce::Colour c)
    {
        const int w = juce::GlyphArrangement::getStringWidthInt (uiFont (9.5f, true), t) + 10;
        auto b = r.removeFromRight (w).toFloat();
        r.removeFromRight (4);
        g.setColour (c.withAlpha (0.18f)); g.fillRoundedRectangle (b, 4.0f);
        g.setColour (c); g.drawRoundedRectangle (b.reduced (0.5f), 4.0f, 1.0f);
        g.drawText (t, b, juce::Justification::centred);
    };
    if (m & HqStems) pill ("IA", juce::Colour (0xffb08cff));
    if (m & Lyrics) pill ("LETRA", juce::Colour (0xffffc857));
}
} // namespace torna
