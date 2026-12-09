// TornaDJ — karaoke completo
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Fullscreen.h"
#include "KaraokeWindow.h"
#include "engine/TagReader.h"
#include "library/Library.h"

namespace torna
{
class KaraokeWindow::Content : public juce::Component, public juce::ListBoxModel, private juce::Timer
{
public:
    struct Singer { juce::String name, path, title; float key = 0; int score = -1; };

    Content (AppContext& c, Hooks& h) : ctx (c), hooks (h)
    {
        addB.setButtonText (T ("+ Cantante"));
        addB.onClick = [this] { addSinger(); };
        next.setButtonText (T ("▶ Siguiente cantante"));
        setAccent (next, juce::Colour (0xffff5fa2));
        next.onClick = [this] { startNext(); };
        scoreT.setButtonText (T ("Puntuar con el micrófono"));
        scoreT.setToggleState (true, juce::dontSendNotification);
        recT.setButtonText (T ("Grabar cada actuación (vídeo)"));
        breakT.setButtonText (T ("Entre canciones, mostrar en el vídeo los próximos cantantes"));
        breakT.setToggleState (ctx.props.getUserSettings()->getBoolValue ("kBreak", true), juce::dontSendNotification);
        breakT.onClick = [this] { ctx.props.getUserSettings()->setValue ("kBreak", breakT.getToggleState()); lastSent = "-"; };
        bgB.setButtonText (T ("Imagen de fondo…"));
        bgB.setTooltip (T ("La imagen detrás de la lista de cantantes (clic derecho: quitarla)"));
        bgB.onClick = [this]
        {
            if (juce::ModifierKeys::currentModifiers.isPopupMenu()) return;
            chooser = std::make_unique<juce::FileChooser> (T ("Imagen de fondo para el karaoke"), juce::File(), "*.jpg;*.jpeg;*.png;*.webp;*.bmp");
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& fc)
            {
                const auto f = fc.getResult();
                ctx.props.getUserSettings()->setValue ("kBreakBg", f.existsAsFile() ? f.getFullPathName() : juce::String());
                background = {};
                lastSent = "-";
            });
        };
        for (auto* b : { (juce::Component*) &addB, (juce::Component*) &next, (juce::Component*) &scoreT, (juce::Component*) &recT,
                         (juce::Component*) &breakT, (juce::Component*) &bgB }) addAndMakeVisible (b);
        list.setRowHeight (40);
        list.setColour (juce::ListBox::backgroundColourId, colours::well);
        addAndMakeVisible (list);
        tap = std::make_unique<AudioEngine::MasterTap> (1 << 15);
        ctx.engine.setMicTap (tap.get());
        setSize (720, 500);
        startTimer (40);
    }
    ~Content() override
    {
        ctx.engine.setMicTap (nullptr);
        if (hooks.breakScreen) hooks.breakScreen ({}, {}, false);
    }
    /** Manda al vídeo la lista de los que faltan por cantar (si cambió). */
    void updateBreakScreen()
    {
        if (! hooks.breakScreen) return;
        juce::StringArray names;
        for (int i = 0; i < (int) singers.size(); ++i)
            if (singers[(size_t) i].score < 0 && i != current) names.add (singers[(size_t) i].name);
        const bool on = breakT.getToggleState() && ! singers.empty();
        const auto key = names.joinIntoString ("\n") + (on ? "1" : "0");
        if (key == lastSent) return;
        lastSent = key;
        const auto bgPath = ctx.props.getUserSettings()->getValue ("kBreakBg");
        if (! background.isValid() && bgPath.isNotEmpty()) background = juce::ImageFileFormat::loadFrom (juce::File (bgPath));
        hooks.breakScreen (background, names, on);
    }

    int getNumRows() override { return (int) singers.size(); }
    void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool sel) override
    {
        if (row < 0 || row >= (int) singers.size()) return;
        const auto& s = singers[(size_t) row];
        g.fillAll (sel ? colours::panel2 : (row % 2 ? colours::well : colours::well.brighter (0.03f)));
        const bool now = row == current;
        g.setColour (now ? juce::Colour (0xffff5fa2) : (s.score >= 0 ? colours::dim : colours::cue));
        g.fillRect (0, 0, 3, h);
        g.setFont (uiFont (14.0f, true));
        g.setColour (s.score >= 0 && ! now ? colours::dim : colours::text);
        g.drawText ((now ? T ("🎤 ") : juce::String (row + 1) + ". ") + s.name, 10, 2, w / 3, h / 2 + 4, juce::Justification::bottomLeft, true);
        g.setFont (uiFont (11.5f));
        g.setColour (colours::dim);
        g.drawText (s.title + (s.key != 0 ? T ("  ·  tono ") + (s.key > 0 ? "+" : "") + juce::String ((int) s.key) : juce::String()),
                    10, h / 2 + 2, w - 140, h / 2 - 4, juce::Justification::topLeft, true);
        if (s.score >= 0)
        {
            g.setColour (juce::Colour (0xffff5fa2));
            g.setFont (uiFont (18.0f, true));
            g.drawText (juce::String (s.score) + " pts", w - 120, 0, 110, h, juce::Justification::centredRight);
        }
    }
    void listBoxItemClicked (int row, const juce::MouseEvent& e) override
    {
        if (! e.mods.isPopupMenu() || row < 0 || row >= (int) singers.size()) return;
        juce::PopupMenu m, key;
        for (int k = -6; k <= 6; ++k)
            key.addItem ((k > 0 ? "+" : "") + juce::String (k) + T (" semitonos"), true, (int) singers[(size_t) row].key == k,
                         [this, row, k] { singers[(size_t) row].key = (float) k; list.repaint(); });
        m.addSubMenu (T ("Tono para este cantante"), key);
        m.addItem (T ("Que cante ahora"), [this, row] { start (row); });
        m.addItem (T ("Quitar"), [this, row] { singers.erase (singers.begin() + row); if (current >= row) --current; list.updateContent(); });
        m.showMenuAsync ({});
    }

    void addSinger (juce::File f = {})
    {
        const bool fromLibrary = f == juce::File();
        if (fromLibrary) f = hooks.selectedSong ? hooks.selectedSong() : juce::File();
        if (! f.existsAsFile())
        {
            // antes se abría igual el cuadro y «Añadir» no hacía nada: parecía que no funcionaba
            ctx.notify (T ("Primero elige la canción: selecciónala en la biblioteca y pulsa «+ Cantante», o clic derecho en la canción → «Karaoke: apuntar un cantante con esta canción»"));
            return;
        }
        auto* w = new juce::AlertWindow (T ("Nuevo cantante"),
            (fromLibrary ? T ("Canción: la seleccionada en la biblioteca («") : T ("Canción: «")) + f.getFileNameWithoutExtension() + T ("»)"),
            juce::MessageBoxIconType::NoIcon, this);
        w->addTextEditor ("name", {}, T ("Nombre:"));
        w->addComboBox ("key", { "-4", "-3", "-2", "-1", T ("Original"), "+1", "+2", "+3", "+4" }, T ("Tono:"));
        w->getComboBoxComponent ("key")->setSelectedItemIndex (4);
        w->addButton (T ("Añadir"), 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton ("Cancelar", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        juce::Component::SafePointer<Content> safe (this);
        w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w, f] (int r)
        {
            if (r != 1 || safe == nullptr || ! f.existsAsFile()) return;
            Singer s;
            s.name = w->getTextEditorContents ("name").trim();
            if (s.name.isEmpty()) s.name = T ("Cantante ") + juce::String ((int) safe->singers.size() + 1);
            s.path = f.getFullPathName();
            // el título, de la biblioteca (leer las etiquetas del archivo congelaba la ventana en Windows)
            if (LibEntry e; safe->ctx.library.lookup (f, e)) s.title = e.title;
            if (s.title.isEmpty()) s.title = f.getFileNameWithoutExtension();
            s.key = (float) (w->getComboBoxComponent ("key")->getSelectedItemIndex() - 4);
            safe->singers.push_back (s);
            safe->list.updateContent();
            safe->repaint();
        }), true);
    }

    void startNext()
    {
        for (int i = 0; i < (int) singers.size(); ++i) if (singers[(size_t) i].score < 0 && i != current) { start (i); return; }
        ctx.notify (T ("No quedan cantantes en la cola"));
    }

    void start (int row)
    {
        if (row < 0 || row >= (int) singers.size()) return;
        finish();
        current = row;
        auto& s = singers[(size_t) row];
        if (scoreT.getToggleState() && hooks.enableMic && ! hooks.enableMic())
            ctx.notify (T ("No hay micrófono: se canta sin puntuación"));
        if (hooks.karaokeMode) hooks.karaokeMode (true);
        deck = hooks.startSong ? hooks.startSong (juce::File (s.path), s.key) : -1;
        hits = voiced = 0;
        started = juce::Time::getMillisecondCounter();
        if (hooks.showText) hooks.showText (T ("🎤 Canta: ") + s.name);
        if (recT.getToggleState() && hooks.record) { hooks.record (true); recording = true; }
        list.updateContent(); list.repaint(); repaint();
    }

    void finish()
    {
        if (current < 0 || current >= (int) singers.size()) return;
        auto& s = singers[(size_t) current];
        s.score = voiced > 20 ? juce::jlimit (0, 100, (int) std::lround (100.0 * hits / voiced)) : (scoreT.getToggleState() ? 0 : -1);
        if (s.score < 0) s.score = 0;
        if (hooks.showText) hooks.showText (s.name + T (": ") + juce::String (s.score) + T (" puntos  🎤"));
        ctx.notify (s.name + T (": ") + juce::String (s.score) + T (" puntos"));
        if (recording && hooks.record) { hooks.record (false); recording = false; }
        current = -1;
        deck = -1;
        list.updateContent(); list.repaint();
    }

    void timerCallback() override
    {
        updateBreakScreen();
        // micrófono: se juntan 2048 muestras y se comparan con la voz original (stem de voz) en el mismo punto
        float buf[4096];
        int got = 0;
        while ((got = tap->pull (buf, 1024)) > 0)
            for (int i = 0; i < got; ++i) { mic.push_back (buf[i * 2]); if (mic.size() > 4096) mic.erase (mic.begin(), mic.begin() + (long) (mic.size() - 4096)); }
        if (current < 0 || deck < 0) return;
        auto t = ctx.engine.getTrack (deck);
        auto& st = ctx.engine.state (deck);
        const bool loading = juce::Time::getMillisecondCounter() - started < 6000;
        if (t == nullptr || (! st.playing.load() && ! loading)) { if (! loading) finish(); return; }
        if (! st.playing.load() || mic.size() < 2048 || ! scoreT.getToggleState()) return;
        const double sr = juce::jmax (8000.0, ctx.engine.getSampleRate());
        auto* stems = t->stems.load();
        if (stems == nullptr) return;
        // voz de referencia (ya desplazada al tono del cantante) en la posición actual
        const auto& v = stems->data[StemSet::Vocals];
        const double pos = st.position.load();
        const int n = (int) (2048 * t->sampleRate / sr);
        const int64_t p0 = (int64_t) (pos * t->sampleRate) - n;
        if (p0 < 0 || p0 + n >= (int64_t) v[0].size()) return;
        std::vector<float> ref ((size_t) n);
        for (int i = 0; i < n; ++i) ref[(size_t) i] = (v[0][(size_t) (p0 + i)] + v[1][(size_t) (p0 + i)]) / 65536.0f;
        const double fr = detectPitch (ref.data(), n, t->sampleRate);
        if (fr <= 0) return;   // la canción no tiene voz en este momento
        const double shift = ctx.engine.params (deck).keyShift.load();
        const double target = 12.0 * std::log2 (fr / 440.0) + 69.0 + shift;
        ++voiced;
        const double fm = detectPitch (mic.data() + (mic.size() - 2048), 2048, sr);
        if (fm > 0)
        {
            const double sung = 12.0 * std::log2 (fm / 440.0) + 69.0;
            double diff = std::fmod (std::abs (sung - target), 12.0);
            diff = std::min (diff, 12.0 - diff);     // una octava más arriba o más abajo también vale
            if (diff < 1.0) ++hits; else if (diff < 2.0) hits += 0.5;
        }
        if (voiced % 25 == 0 && hooks.showText)
            hooks.showText (T ("🎤 ") + singers[(size_t) current].name + T (" · ") + juce::String ((int) std::lround (100.0 * hits / juce::jmax (1, voiced))) + " pts");
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        g.setColour (colours::dim);
        g.setFont (uiFont (12.0f));
        g.drawFittedText (T ("Selecciona la canción en la biblioteca y pulsa «+ Cantante» (o clic derecho en la canción → «Karaoke: apuntar un cantante…»). Al pulsar «Siguiente cantante» la canción suena con la letra en el vídeo, "
                             "sin la voz original y en el tono elegido. La puntuación compara tu micrófono con la voz original (necesita los stems de la canción)."),
                          getLocalBounds().reduced (14).removeFromBottom (44), juce::Justification::topLeft, 3);
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced (14);
        auto top = r.removeFromTop (32);
        addB.setBounds (top.removeFromLeft (130)); top.removeFromLeft (8);
        next.setBounds (top.removeFromLeft (190)); top.removeFromLeft (12);
        scoreT.setBounds (top.removeFromLeft (190));
        recT.setBounds (top);
        r.removeFromTop (6);
        auto row2 = r.removeFromTop (28);
        bgB.setBounds (row2.removeFromRight (150));
        breakT.setBounds (row2);
        r.removeFromTop (6);
        r.removeFromBottom (50);
        list.setBounds (r);
    }
private:
    AppContext& ctx;
    Hooks& hooks;
    juce::TextButton addB, next;
    juce::ToggleButton scoreT, recT, breakT;
    juce::TextButton bgB;
    juce::Image background;
    juce::String lastSent;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::ListBox list { "cantantes", this };
    std::vector<Singer> singers;
    std::unique_ptr<AudioEngine::MasterTap> tap;
    std::vector<float> mic;
    int current = -1, deck = -1, voiced = 0;
    double hits = 0;
    juce::uint32 started = 0;
    bool recording = false;
};

KaraokeWindow::KaraokeWindow (AppContext& c, Hooks h)
    : juce::DocumentWindow (T ("TornaDJ · Karaoke"), colours::panel, juce::DocumentWindow::allButtons), hooks (std::move (h))
{
    setUsingNativeTitleBar (true);
    setContentOwned (new Content (c, hooks), true);
    setResizable (true, false);
    centreWithSize (getWidth(), getHeight()); setupToolWindow (*this);
}

KaraokeWindow::~KaraokeWindow() { clearContentComponent(); }

void KaraokeWindow::signUp (const juce::File& song)
{
    if (auto* c = dynamic_cast<Content*> (windowContent (*this))) c->addSinger (song);
}
} // namespace torna
