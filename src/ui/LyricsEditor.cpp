// TornaDJ — escribir o corregir la letra de una canción
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "LyricsEditor.h"
#include "engine/Lyrics.h"

namespace torna::lyricsedit
{
namespace
{
bool hasStamp (const juce::String& line)
{
    auto l = line.trimStart();
    if (! l.startsWithChar ('[')) return false;
    const auto tag = l.substring (1, l.indexOfChar (']'));
    return tag.containsChar (':') && tag.upToFirstOccurrenceOf (":", false, false).trim().containsOnly ("0123456789");
}
juce::String stamp (double t)
{
    const int m = (int) (t / 60.0);
    return "[" + juce::String (m).paddedLeft ('0', 2) + ":" + juce::String (t - m * 60.0, 2).paddedLeft ('0', 5) + "]";
}
} // namespace

juce::String toLrc (const juce::String& text, double duration)
{
    juce::StringArray lines;
    bool anyStamp = false;
    for (auto l : juce::StringArray::fromLines (text))
    {
        l = l.trimEnd();
        if (l.trim().isEmpty()) continue;
        if (hasStamp (l)) anyStamp = true;
        lines.add (l);
    }
    if (anyStamp || lines.isEmpty()) return lines.joinIntoString ("\n") + (lines.isEmpty() ? "" : "\n");
    // sin tiempos: repartidas por la canción (con los stems de IA, TornaDJ engancha cada línea a cuando se canta)
    const double d = duration > 10 ? duration : 180.0;
    const double a = d * 0.08, b = d * 0.95;
    juce::String out;
    for (int i = 0; i < lines.size(); ++i)
        out << stamp (a + (b - a) * i / juce::jmax (1, lines.size())) << lines[i].trim() << "\n";
    return out;
}

juce::File targetFor (const juce::File& song)
{
    for (auto f : { song.withFileExtension ("lrc"), song.withFileExtension ("LRC") })
        if (f.existsAsFile() && f.hasWriteAccess()) return f;
    return Lyrics::cachedFileFor (song);
}

namespace
{
class Editor : public juce::Component
{
public:
    Editor (AppContext& c, const juce::File& s, double d, std::function<void (const juce::File&)> fn)
        : ctx (c), song (s), duration (d), saved (std::move (fn))
    {
        text.setMultiLine (true, true);
        text.setReturnKeyStartsNewLine (true);
        text.setFont (uiFont (15.0f));
        text.setColour (juce::TextEditor::backgroundColourId, colours::well);
        juce::String current;
        if (auto l = Lyrics::findFor (song); l != nullptr && juce::File::isAbsolutePath (l->source) && juce::File (l->source).existsAsFile())
            current = juce::File (l->source).loadFileAsString();
        // las líneas de información del LRC ([re:], [offset:]…) se conservan, pero no estorban al escribir
        text.setText (current, false);
        text.setTextToShowWhenEmpty (T ("Escribe o pega aquí la letra, una línea por renglón.\n"
                                        "Si quieres, pon el tiempo al principio de cada línea: [01:23.50] Y la línea…"), colours::dim);
        saveBtn.setButtonText (T ("Guardar la letra")); setAccent (saveBtn, colours::loop);
        saveBtn.onClick = [this] { save(); };
        clearTimes.setButtonText (T ("Quitar los tiempos"));
        clearTimes.setTooltip (T ("Deja solo el texto: al guardar, TornaDJ reparte las líneas por la canción"));
        clearTimes.onClick = [this]
        {
            juce::StringArray out;
            for (auto l : juce::StringArray::fromLines (text.getText()))
            {
                auto t = l.trim();
                while (t.startsWithChar ('[') && t.containsChar (']')) t = t.fromFirstOccurrenceOf ("]", false, false).trimStart();
                // marcas de palabra <mm:ss.xx>
                juce::String clean;
                for (int i = 0; i < t.length();)
                {
                    if (t[i] == '<' && t.indexOfChar (i, '>') > i) { i = t.indexOfChar (i, '>') + 1; continue; }
                    clean += t[i++];
                }
                if (clean.trim().isNotEmpty()) out.add (clean.trim());
            }
            text.setText (out.joinIntoString ("\n"), false);
        };
        cancelBtn.setButtonText (T ("Cerrar sin guardar"));
        cancelBtn.onClick = [this] { ToolDialog::closeLater (this); };
        for (auto* x : std::initializer_list<juce::Component*> { &text, &saveBtn, &clearTimes, &cancelBtn }) addAndMakeVisible (x);
        setSize (760, 620);
    }
    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        g.setColour (colours::dim); g.setFont (uiFont (12.0f));
        g.drawFittedText (T ("Con tiempos ([mm:ss.xx] al principio de la línea) cada una sale en su momento. Sin tiempos, TornaDJ las reparte por la canción "
                             "y, si la canción tiene stems de IA, engancha cada línea al instante en que se canta. Se guarda en ") + targetFor (song).getFileName(),
                          hint, juce::Justification::topLeft, 3);
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced (12);
        auto row = r.removeFromBottom (32);
        saveBtn.setBounds (row.removeFromRight (170)); row.removeFromRight (8);
        cancelBtn.setBounds (row.removeFromRight (160));
        clearTimes.setBounds (row.removeFromLeft (170));
        r.removeFromBottom (6);
        hint = r.removeFromBottom (48);
        text.setBounds (r);
    }
    void save()
    {
        const auto lrc = toLrc (text.getText(), duration);
        const auto f = targetFor (song);
        f.getParentDirectory().createDirectory();
        if (lrc.trim().isEmpty())
        {
            // vaciar = quitar la letra (solo la de TornaDJ; un .lrc tuyo junto a la canción no se borra)
            if (f == Lyrics::cachedFileFor (song)) f.deleteFile();
        }
        else if (Lyrics::parse (lrc) == nullptr || ! f.replaceWithText (lrc, false, false, "\n"))
        {
            ctx.notify (T ("No se pudo guardar la letra en ") + f.getFullPathName());
            return;
        }
        ctx.notify (lrc.trim().isEmpty() ? T ("Letra quitada") : T ("Letra guardada: ") + song.getFileNameWithoutExtension());
        if (saved) saved (song);
        ToolDialog::closeLater (this);
    }
private:
    AppContext& ctx;
    juce::File song;
    double duration;
    std::function<void (const juce::File&)> saved;
    juce::TextEditor text;
    juce::TextButton saveBtn, clearTimes, cancelBtn;
    juce::Rectangle<int> hint;
};
} // namespace

void open (AppContext& ctx, const juce::File& song, double duration, std::function<void (const juce::File&)> saved)
{
    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned (new Editor (ctx, song, duration, std::move (saved)));
    o.dialogTitle = T ("Letra: ") + song.getFileNameWithoutExtension();
    o.dialogBackgroundColour = colours::panel;
    o.useNativeTitleBar = false;
    o.resizable = true;
    launchWithAllButtons (o);
}
} // namespace torna::lyricsedit
