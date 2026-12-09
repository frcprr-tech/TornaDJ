// TornaDJ — tema claro, oscuro o automático
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Theme.h"
#include "TornaLookAndFeel.h"

namespace torna::theme
{
int mode (juce::PropertiesFile& settings) { return juce::jlimit (0, 2, settings.getIntValue ("theme", 0)); }

bool desktopPrefersLight (bool& known)
{
    known = false;
    juce::ChildProcess p;
    if (p.start (juce::StringArray { "gsettings", "get", "org.gnome.desktop.interface", "color-scheme" }))
    {
        const auto out = p.readAllProcessOutput().trim();
        p.waitForProcessToFinish (2000);
        if (out.contains ("prefer-dark")) { known = true; return false; }
        if (out.contains ("prefer-light")) { known = true; return true; }
    }
    // KDE y otros: el nombre del tema GTK suele decirlo
    const auto gtk = juce::SystemStats::getEnvironmentVariable ("GTK_THEME", {});
    if (gtk.isNotEmpty()) { known = true; return ! gtk.containsIgnoreCase ("dark"); }
    return false;
}

bool wantLight (int m, bool desktopLight, bool desktopKnown, int hour)
{
    if (m == 0) return false;
    if (m == 1) return true;
    if (desktopKnown) return desktopLight;
    return hour >= 7 && hour < 19;
}

void remap (juce::Component& c, const std::map<juce::uint32, juce::uint32>& map)
{
    auto& props = c.getProperties();
    bool changed = false;
    for (int i = 0; i < props.size(); ++i)
    {
        const auto name = props.getName (i).toString();
        if (! name.startsWith ("jcclr_") && name != "accent") continue;
        const auto old = (juce::uint32) (juce::int64) props.getValueAt (i);
        const auto it = map.find (old | 0xff000000u);
        if (it == map.end()) continue;
        const juce::uint32 now = (it->second & 0x00ffffffu) | (old & 0xff000000u);   // misma transparencia
        if (name == "accent") props.set (props.getName (i), (juce::int64) now);
        else props.set (props.getName (i), (int) now);
        changed = true;
    }
    if (changed) c.colourChanged();
    // el texto ya escrito en un TextEditor guarda su color: sin esto quedaban «rastros» del tema anterior
    if (auto* te = dynamic_cast<juce::TextEditor*> (&c)) te->applyColourToAllText (te->findColour (juce::TextEditor::textColourId), true);
    c.repaint();
    for (auto* child : c.getChildren()) remap (*child, map);
}

void apply (bool light)
{
    if (light == colours::light) return;
    // correspondencia por color opaco (los colores con transparencia conservan la suya)
    std::map<juce::uint32, juce::uint32> map;
    for (const auto& [from, to] : colours::applyPalette (light)) map[from | 0xff000000u] = to;
    if (auto* lnf = dynamic_cast<TornaLookAndFeel*> (&juce::LookAndFeel::getDefaultLookAndFeel())) lnf->refreshColours();
    auto& d = juce::Desktop::getInstance();
    for (int i = 0; i < d.getNumComponents(); ++i)
        if (auto* c = d.getComponent (i))
        {
            remap (*c, map);
            c->sendLookAndFeelChange();
            c->repaint();
        }
}
} // namespace torna::theme
