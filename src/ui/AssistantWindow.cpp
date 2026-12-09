// TornaDJ — asistente DJ (sets por texto)
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "AssistantWindow.h"
#include "library/Library.h"

namespace torna
{
class AssistantWindow::Content : public juce::Component, public juce::ListBoxModel
{
public:
    Content (AppContext& c, Hooks& h) : ctx (c), hooks (h)
    {
        auto* s = ctx.props.getUserSettings();
        request.setMultiLine (true);
        request.setReturnKeyStartsNewLine (false);
        request.onReturnKey = [this] { create(); };
        request.setTextToShowWhenEmpty (T ("Ej.: «2 horas para una boda: empieza suave para la cena, luego salsa, después reguetón a tope y cierra con baladas. Nada de despecho»"), colours::dim);
        request.setText (s->getValue ("assistantLast"), false);
        addAndMakeVisible (request);
        go.setButtonText (T ("Armar el set"));
        setAccent (go, colours::loop);
        go.onClick = [this] { create(); };
        addAndMakeVisible (go);
        useAi.setButtonText (T ("Usar la IA local (Ollama) si está instalada"));
        useAi.setToggleState (s->getBoolValue ("assistantUseAi", true), juce::dontSendNotification);
        useAi.onClick = [this] { ctx.props.getUserSettings()->setValue ("assistantUseAi", useAi.getToggleState()); };
        addAndMakeVisible (useAi);
        model.setText (s->getValue ("ollamaModel", "qwen2.5:3b"), false);
        model.onTextChange = [this] { ctx.props.getUserSettings()->setValue ("ollamaModel", model.getText().trim()); };
        model.setTooltip (T ("Modelo de Ollama (por ejemplo qwen2.5:3b, llama3.2:3b o gemma2:2b)"));
        addAndMakeVisible (model);
        again.setButtonText (T ("Otra versión"));
        again.onClick = [this] { ++seed; rebuild(); };
        toQueue.setButtonText (T ("Poner en el automix"));
        toQueue.onClick = [this] { if (hooks.toAutomix) hooks.toAutomix (paths(), true); ctx.notify (T ("Set en la cola del automix: pulsa ▶ AUTOMIX")); };
        append.setButtonText (T ("Añadir al final de la cola"));
        append.onClick = [this] { if (hooks.toAutomix) hooks.toAutomix (paths(), false); ctx.notify (T ("Añadido a la cola del automix")); };
        save.setButtonText (T ("Guardar como lista"));
        save.onClick = [this]
        {
            const auto name = T ("Set: ") + (plan.title.isNotEmpty() ? plan.title.substring (0, 40) : juce::Time::getCurrentTime().formatted ("%d/%m %H:%M"));
            ctx.library.deletePlaylist (name);
            ctx.library.createPlaylist (name);
            ctx.library.addToPlaylist (name, paths());
            ctx.library.save();
            if (hooks.listsChanged) hooks.listsChanged();
            ctx.notify (T ("Lista guardada: ") + name);
        };
        for (auto* b : { &again, &toQueue, &append, &save }) { b->setEnabled (false); addAndMakeVisible (b); }
        list.setRowHeight (26);
        list.setColour (juce::ListBox::backgroundColourId, colours::well);
        addAndMakeVisible (list);
        status = T ("Escribe lo que necesitas como se lo dirías a otro DJ. TornaDJ elige SOLO canciones de tu biblioteca, siguiendo la energía, "
                    "con tonos y tempos que mezclan bien. Sin Ollama usa su propio intérprete en español.");
        setSize (920, 660);
    }

    juce::StringArray paths() const { juce::StringArray p; for (auto& x : picks) p.add (x.e.path); return p; }

    void create()
    {
        const auto text = request.getText().trim();
        if (text.isEmpty() || busy) return;
        ctx.props.getUserSettings()->setValue ("assistantLast", text);
        busy = true; go.setEnabled (false);
        status = useAi.getToggleState() ? T ("Pensando el set con la IA local…") : T ("Armando el set…");
        repaint();
        lib = ctx.library.allEntries();
        juce::StringArray genres;
        { std::map<juce::String, int> count; for (auto& e : lib) if (e.genre.isNotEmpty()) ++count[e.genre.trim()];
          std::vector<std::pair<int, juce::String>> v; for (auto& [g, n] : count) v.push_back ({ n, g });
          std::sort (v.rbegin(), v.rend()); for (size_t i = 0; i < juce::jmin<size_t> (40, v.size()); ++i) genres.add (v[i].second); }
        const bool ai = useAi.getToggleState();
        const auto url = ctx.props.getUserSettings()->getValue ("ollamaUrl", "http://127.0.0.1:11434");
        const auto mdl = model.getText().trim().isEmpty() ? juce::String ("qwen2.5:3b") : model.getText().trim();
        juce::Component::SafePointer<Content> safe (this);
        launchBackground ([safe, text, genres, ai, url, mdl]
        {
            setplan::Plan p; juce::String err;
            bool ok = ai && setplan::askOllama (url, mdl, text, genres, p, err);
            if (! ok) p = setplan::parseSpanish (text, genres);
            juce::MessageManager::callAsync ([safe, p, err, ai]
            {
                if (safe == nullptr) return;
                safe->busy = false; safe->go.setEnabled (true);
                safe->plan = p;
                safe->aiNote = ai && err.isNotEmpty() ? T ("IA local no disponible (") + err + T ("): se usó el intérprete propio. ") : juce::String();
                safe->rebuild();
            });
        }, 5);
    }

    void rebuild()
    {
        juce::StringArray notes;
        picks = setplan::build (lib, plan, notes, seed);
        double total = 0; for (auto& p : picks) total += p.e.duration;
        juce::StringArray segs;
        for (auto& s : plan.segments)
            segs.add (juce::String ((int) std::lround (s.minutes)) + " min" + (s.genres.isEmpty() ? juce::String() : " " + s.genres.joinIntoString ("/"))
                      + T (" (energía ") + juce::String ((int) std::lround (s.energyFrom)) + T ("→") + juce::String ((int) std::lround (s.energyTo)) + ")");
        status = aiNote + T ("Plan (") + plan.source + T ("): ") + segs.joinIntoString (T (" · "))
                 + (plan.exclude.isEmpty() ? juce::String() : T (" · sin ") + plan.exclude.joinIntoString (", "))
                 + T ("\n") + juce::String ((int) picks.size()) + T (" canciones, ") + formatTime (total, false)
                 + (notes.isEmpty() ? juce::String() : T ("\n⚠ ") + notes.joinIntoString (T (" ⚠ ")));
        for (auto* b : { &again, &toQueue, &append, &save }) b->setEnabled (! picks.empty());
        list.updateContent(); list.repaint(); repaint();
    }

    int getNumRows() override { return (int) picks.size(); }
    void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected) override
    {
        if (row < 0 || row >= (int) picks.size()) return;
        const auto& p = picks[(size_t) row];
        g.fillAll (selected ? colours::panel2 : (row % 2 ? colours::well : colours::well.brighter (0.03f)));
        g.setFont (uiFont (12.0f));
        g.setColour (colours::dim);
        const int mins = (int) p.at;
        g.drawText (juce::String (mins / 60) + ":" + juce::String (mins % 60).paddedLeft ('0', 2), 6, 0, 44, h, juce::Justification::centredLeft);
        // energía
        const float e = juce::jlimit (0.0f, 10.0f, p.energy);
        g.setColour (juce::Colour::fromHSV (0.33f - 0.33f * e / 10.0f, 0.7f, 0.9f, 1.0f));
        g.fillRoundedRectangle (54.0f, (float) h * 0.3f, 40.0f * e / 10.0f, (float) h * 0.4f, 2.0f);
        g.setColour (colours::text);
        g.setFont (uiFont (13.0f, true));
        g.drawText (p.e.title.isNotEmpty() ? p.e.title : juce::File (p.e.path).getFileNameWithoutExtension(), 104, 0, w / 2 - 110, h, juce::Justification::centredLeft, true);
        g.setColour (colours::dim);
        g.setFont (uiFont (12.0f));
        g.drawText (p.e.artist, w / 2, 0, w / 4 - 6, h, juce::Justification::centredLeft, true);
        juce::String info = p.e.genre;
        if (p.e.analysis.bpm > 0) info << "  " << juce::String ((int) std::lround (p.e.analysis.bpm));
        if (p.e.analysis.key >= 0) info << "  " << keyCamelot (p.e.analysis.key);
        g.drawText (info, w * 3 / 4, 0, w / 4 - 8, h, juce::Justification::centredRight, true);
    }
    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override
    {
        if (row >= 0 && row < (int) picks.size()) ctx.loadFile (1, juce::File (picks[(size_t) row].e.path));
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        g.setColour (colours::dim);
        g.setFont (uiFont (12.0f));
        g.drawFittedText (status, statusArea, juce::Justification::topLeft, 5);
        // curva de energía del set
        if (! picks.empty())
        {
            auto r = curveArea.toFloat();
            g.setColour (colours::well); g.fillRoundedRectangle (r, 4.0f);
            const double total = juce::jmax (1.0, picks.back().at + picks.back().e.duration / 60.0);
            juce::Path p;
            for (size_t i = 0; i < picks.size(); ++i)
            {
                const float x = r.getX() + r.getWidth() * (float) (picks[i].at / total);
                const float y = r.getBottom() - r.getHeight() * juce::jlimit (0.0f, 1.0f, picks[i].energy / 10.0f);
                if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
            }
            g.setColour (colours::loop);
            g.strokePath (p, juce::PathStrokeType (2.0f));
            g.setColour (colours::dim);
            g.setFont (uiFont (10.0f));
            g.drawText (T ("energía a lo largo del set"), curveArea.reduced (6, 2), juce::Justification::topLeft);
        }
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced (12);
        auto top = r.removeFromTop (60);
        go.setBounds (top.removeFromRight (150).withHeight (60)); top.removeFromRight (8);
        request.setBounds (top);
        r.removeFromTop (6);
        auto opt = r.removeFromTop (26);
        model.setBounds (opt.removeFromRight (150)); opt.removeFromRight (6);
        useAi.setBounds (opt);
        r.removeFromTop (6);
        statusArea = r.removeFromTop (64);
        curveArea = r.removeFromTop (60);
        r.removeFromTop (6);
        auto bottom = r.removeFromBottom (32);
        toQueue.setBounds (bottom.removeFromRight (190)); bottom.removeFromRight (6);
        append.setBounds (bottom.removeFromRight (200)); bottom.removeFromRight (6);
        save.setBounds (bottom.removeFromRight (160)); bottom.removeFromRight (6);
        again.setBounds (bottom.removeFromLeft (130));
        r.removeFromBottom (6);
        list.setBounds (r);
    }
private:
    AppContext& ctx;
    Hooks& hooks;
    juce::TextEditor request, model;
    juce::TextButton go, again, toQueue, append, save;
    juce::ToggleButton useAi;
    juce::ListBox list { "set", this };
    std::vector<LibEntry> lib;
    setplan::Plan plan;
    std::vector<setplan::Pick> picks;
    juce::String status, aiNote;
    juce::Rectangle<int> statusArea, curveArea;
    int seed = 1;
    bool busy = false;
};

AssistantWindow::AssistantWindow (AppContext& c, Hooks h)
    : juce::DocumentWindow (T ("TornaDJ · Asistente DJ"), colours::panel, juce::DocumentWindow::allButtons), hooks (std::move (h))
{
    setUsingNativeTitleBar (true);
    setContentOwned (new Content (c, hooks), true);
    setResizable (true, false);
    centreWithSize (getWidth(), getHeight()); setupToolWindow (*this);
}
} // namespace torna
