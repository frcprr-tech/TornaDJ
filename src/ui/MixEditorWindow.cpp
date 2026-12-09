// TornaDJ — editor de grabaciones
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "MixEditorWindow.h"
#include "Fullscreen.h"
#include "mix/MixEdit.h"
#include "library/Library.h"
#include "ABPlayer.h"

namespace torna
{
class MixEditorWindow::Content : public juce::Component, private juce::Timer
{
public:
    explicit Content (AppContext& c) : ctx (c), player (c)
    {
        addAndMakeVisible (player);
        player.setPlaceholder (T ("Para escuchar: clic en la línea de tiempo (desde ahí), «Escuchar este tramo», o arregla una mezcla o quita un tramo (se compara solo)."));
        listenBtn.setButtonText (T ("▶ Escuchar este tramo"));
        listenBtn.setTooltip (T ("Escucha el tramo «desde – hasta» tal como está (A) y como quedará en el resultado (B)"));
        listenBtn.onClick = [this]
        {
            const double a = parse (from.getText()), b = parse (to.getText());
            if (a < 0 || b <= a) { ctx.notify (T ("Escribe desde y hasta (minutos:segundos), o haz clic en una canción de la línea de tiempo")); return; }
            listen (a - 3.0, (b - a) + 6.0, T ("el tramo ") + fmt (a) + T ("–") + fmt (b));
        };
        startTimerHz (15);
        refreshList();
        files.onChange = [this] { const int i = files.getSelectedItemIndex(); if (i >= 0 && i < recordings.size()) open (recordings[i]); };
        other.setButtonText (T ("Abrir otra…"));
        other.onClick = [this]
        {
            chooser = std::make_unique<juce::FileChooser> (T ("Grabación"), folder(), "*.wav;*.flac");
            juce::Component::SafePointer<Content> safe (this);
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [safe] (const juce::FileChooser& fc)
            { if (safe != nullptr && fc.getResult().existsAsFile()) { safe->select (fc.getResult()); safe->open (fc.getResult()); } });
        };
        fix.setButtonText (T ("Arreglar esta mezcla")); setAccent (fix, colours::loop);
        fix.onClick = [this]
        {
            if (selected < 0 || selected >= (int) trans.size()) { ctx.notify (T ("Elige una mezcla en la línea de tiempo (las franjas naranjas)")); return; }
            juce::String err;
            if (! mixedit::fixTransition (project, snaps, trans[(size_t) selected], err)) ctx.notify (T ("No se pudo: ") + err);
            else
            {
                ctx.notify (T ("Mezcla arreglada: ahora pasa de una canción a otra en compás. Compara A (como estaba) y B (arreglada)."));
                const auto& tr = trans[(size_t) selected];
                listen (tr.start - 12.0, (tr.end - tr.start) + 24.0, T ("la mezcla ") + juce::String (selected + 1));
            }
            repaint();
        };
        cutBtn.setButtonText (T ("Quitar este tramo"));
        cutBtn.onClick = [this]
        {
            const double a = parse (from.getText()), b = parse (to.getText());
            if (a < 0 || b <= a) { ctx.notify (T ("Escribe desde y hasta (minutos:segundos), por ejemplo 12:30 y 13:05")); return; }
            mixedit::cut (project, a, b);
            listen (a - 8.0, (b - a) + 16.0, T ("el corte en ") + fmt (a));   // cómo queda la unión
            repaint();
        };
        undo.setButtonText (T ("Deshacer"));
        undo.onClick = [this] { if (! project.undo.empty()) { project.pieces = project.undo.back(); project.undo.pop_back(); player.clear(); listenFrom = -1; repaint(); } };
        exportWav.setButtonText (T ("Exportar WAV")); exportFlac.setButtonText (T ("Exportar FLAC"));
        exportWav.onClick = [this] { exportTo (false); };
        exportFlac.onClick = [this] { exportTo (true); };
        from.setTextToShowWhenEmpty (T ("desde 0:00"), colours::dim); to.setTextToShowWhenEmpty (T ("hasta 0:00"), colours::dim);
        for (auto* x : std::initializer_list<juce::Component*> { &files, &other, &fix, &cutBtn, &undo, &exportWav, &exportFlac, &from, &to, &listenBtn }) addAndMakeVisible (x);
        setSize (980, 700);
        if (! recordings.isEmpty()) { files.setSelectedItemIndex (0, juce::dontSendNotification); open (recordings[0]); }
    }

    static juce::File folder() { return recordingsFolder(); }
    void refreshList()
    {
        recordings.clear(); files.clear (juce::dontSendNotification);
        for (const auto& it : juce::RangedDirectoryIterator (folder(), false, "*.wav", juce::File::findFiles)) recordings.add (it.getFile());
        std::sort (recordings.begin(), recordings.end(), [] (const juce::File& a, const juce::File& b) { return a.getLastModificationTime() > b.getLastModificationTime(); });
        for (auto& f : recordings) files.addItem (f.getFileName() + (mixedit::SessionLog::fileFor (f).existsAsFile() ? juce::String() : T ("  (sin registro: solo quitar tramos)")), files.getNumItems() + 1);
    }

    /** Muestra arriba cuál está abierta (antes la lista quedaba vacía al abrirla desde fuera). */
    void select (const juce::File& wav)
    {
        const int i = recordings.indexOf (wav);
        if (i >= 0) files.setSelectedItemIndex (i, juce::dontSendNotification);
        else files.setText (wav.getFileName(), juce::dontSendNotification);
    }

    ~Content() override { player.clear(); }

    /** Escuchar: A = la grabación original desde «origFrom», B = cómo queda ese mismo momento en el resultado.
        Se lee en segundo plano (la ventana no se congela). */
    void listen (double origFrom, double length, const juce::String& what)
    {
        if (project.recording == juce::File()) return;
        const double total = (double) project.length / project.sampleRate;
        origFrom = juce::jlimit (0.0, juce::jmax (0.0, total - 1.0), origFrom);
        length = juce::jlimit (1.0, 180.0, juce::jmin (length, total - origFrom));
        const double outFrom = mixedit::mapTimeNear (project, origFrom, true);
        const double outTo = mixedit::mapTimeNear (project, origFrom + length, false);
        auto proj = project;
        const int ticket = ++listenTicket;
        listenFrom = origFrom;
        listenInfo = T ("Preparando ") + what + T ("…");
        repaint();
        juce::Component::SafePointer<Content> safe (this);
        launchBackground ([safe, proj, origFrom, length, outFrom, outTo, ticket, what]
        {
            juce::AudioBuffer<float> a, b;
            juce::String err;
            const bool okA = mixedit::readOriginal (proj, origFrom, length, a, err);
            const bool okB = outTo > outFrom && mixedit::renderSection (proj, outFrom, outTo - outFrom, b, err);
            if (okA && ! okB) b.makeCopyOf (a);   // todo ese tramo se quitó: B en silencio no ayuda, se avisa abajo
            const auto lufs = okA ? ABPlayer::measureLufs (a, proj.sampleRate, b, proj.sampleRate) : std::array<float, 3> { -70.0f, -70.0f, -70.0f };
            auto sa = std::make_shared<juce::AudioBuffer<float>> (std::move (a)), sb = std::make_shared<juce::AudioBuffer<float>> (std::move (b));
            juce::MessageManager::callAsync ([safe, sa, sb, okA, okB, err, ticket, what, lufs, rate = proj.sampleRate]
            {
                if (safe == nullptr || ticket != safe->listenTicket) return;
                if (! okA) { safe->listenInfo = T ("No se pudo leer la grabación: ") + err; safe->repaint(); return; }
                safe->player.setAudio (std::move (*sa), rate, std::move (*sb), rate, {}, 0,
                                       T ("A · Original"), okB ? T ("B · Como quedará") : T ("B · (se quitó)"), {}, &lufs);
                safe->player.select (okB ? 1 : 0);
                safe->listenInfo = T ("Escuchando ") + what + T (" · A = la grabación tal cual, B = el resultado")
                                   + (okB ? juce::String() : T (" · ese tramo entero se quitó: solo queda A"));
                safe->repaint();
            });
        }, 4);
    }

    void timerCallback() override
    {
        if (listenFrom >= 0 && player.hasAudio()) repaint (timeline.expanded (2));
    }

    void open (const juce::File& wav)
    {
        player.clear(); listenFrom = -1; listenInfo.clear();
        juce::String err;
        if (! mixedit::open (wav, project, err)) { ctx.notify (err); return; }
        snaps.clear(); paths.clear(); segs.clear(); trans.clear(); selected = -1;
        if (mixedit::SessionLog::load (wav, snaps, paths)) mixedit::analyse (snaps, segs, trans);
        names.clear();
        for (auto& p : paths)
        {
            LibEntry e;
            names.add (ctx.library.lookup (juce::File (p), e) && e.title.isNotEmpty() ? e.title : juce::File (p).getFileNameWithoutExtension());
        }
        repaint();
    }

    static double parse (const juce::String& t)
    {
        const auto s = t.trim();
        if (s.isEmpty()) return -1;
        auto p = juce::StringArray::fromTokens (s, ":", "");
        double v = 0; for (auto& x : p) v = v * 60 + x.getDoubleValue();
        return v;
    }

    void exportTo (bool flac)
    {
        if (project.recording == juce::File()) return;
        const auto out = project.recording.getSiblingFile (project.recording.getFileNameWithoutExtension() + T (" (editada)") + (flac ? ".flac" : ".wav"));
        auto proj = project; auto sg = segs; auto nm = names;
        juce::Component::SafePointer<Content> safe (this);
        ctx.notify (T ("Exportando…"));
        launchBackground ([safe, proj, sg, nm, out, flac]
        {
            juce::String err;
            const bool ok = mixedit::render (proj, out, flac, {}, err);
            // lista de canciones con los tiempos nuevos (para YouTube o Mixcloud)
            juce::String list;
            for (auto& s : sg)
            {
                double t = proj.mapTime (s.start);
                if (t < 0) t = proj.mapTime (s.end - 0.5);
                if (t < 0 || s.path < 0 || s.path >= nm.size()) continue;
                list << juce::String ((int) t / 60).paddedLeft ('0', 2) << ":" << juce::String ((int) t % 60).paddedLeft ('0', 2) << " " << nm[s.path] << "\n";
            }
            if (ok && list.isNotEmpty()) out.withFileExtension ("txt").replaceWithText (list);
            juce::MessageManager::callAsync ([safe, ok, err, out]
            {
                if (safe == nullptr) return;
                safe->ctx.notify (ok ? T ("Guardada: ") + out.getFileName() : T ("No se pudo exportar: ") + err);
                if (ok) revealInFileManager (out);
            });
        }, 10);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (! timeline.contains (e.getPosition()) || project.length <= 0) return;
        const double t = (e.x - timeline.getX()) / (double) timeline.getWidth() * (double) project.length / project.sampleRate;
        if (e.mods.isPopupMenu() || e.getNumberOfClicks() > 1 || timeline.withTrimmedTop (timeline.getHeight() * 2 / 3).contains (e.getPosition()))
        {
            // franja de abajo de la línea de tiempo (o doble clic): escuchar desde ahí
            listen (t, 45.0, T ("desde ") + fmt (t));
            return;
        }
        selected = -1;
        for (auto& tr : trans) if (t >= tr.start - 3 && t <= tr.end + 3) selected = tr.index;
        if (selected < 0)
        {
            // clic en una canción: propone quitar ese tramo
            for (auto& s : segs) if (t >= s.start && t < s.end) { from.setText (fmt (s.start)); to.setText (fmt (s.end)); }
        }
        repaint();
    }
    static juce::String fmt (double t) { return juce::String ((int) t / 60) + ":" + juce::String ((int) t % 60).paddedLeft ('0', 2); }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        g.setColour (colours::well); g.fillRoundedRectangle (timeline.toFloat(), 6);
        if (project.length <= 0)
        {
            g.setColour (colours::dim); g.setFont (uiFont (13.0f));
            g.drawText (T ("Graba una sesión con REC: aquí aparecerá para editarla."), timeline, juce::Justification::centred);
            return;
        }
        const double total = (double) project.length / project.sampleRate;
        auto X = [&] (double t) { return timeline.getX() + (float) (t / total * timeline.getWidth()); };
        // canciones
        for (size_t i = 0; i < segs.size(); ++i)
        {
            const auto& s = segs[i];
            const auto col = colours::forDeck ((int) i % 2).withAlpha (0.45f);
            juce::Rectangle<float> r (X (s.start), (float) timeline.getY() + 6, juce::jmax (1.0f, X (s.end) - X (s.start)), (float) timeline.getHeight() * 0.55f);
            g.setColour (col); g.fillRect (r);
            g.setColour (colours::text); g.setFont (uiFont (11.0f, true));
            if (s.path >= 0 && s.path < names.size()) g.drawFittedText (names[s.path], r.toNearestInt().reduced (3), juce::Justification::topLeft, 2);
        }
        // mezclas
        for (auto& tr : trans)
        {
            juce::Rectangle<float> r (X (tr.start), (float) timeline.getY() + 2, juce::jmax (3.0f, X (tr.end) - X (tr.start)), (float) timeline.getHeight() - 4);
            // rayado naranja para que no se confunda con el color de ningún plato
            g.setColour (colours::cue.withAlpha (tr.index == selected ? 0.75f : 0.4f)); g.fillRect (r);
            g.setColour (colours::cue); g.drawRect (r, tr.index == selected ? 3.0f : 1.0f);
            g.setFont (uiFont (10.0f, true)); g.drawText (T ("MEZCLA"), r.withTop (r.getBottom() - 16).toNearestInt(), juce::Justification::centred);
        }
        // lo que se quita
        juce::int64 prev = 0;
        for (auto& pc : project.pieces)
        {
            if (pc.from > prev) { g.setColour (juce::Colours::black.withAlpha (0.65f)); g.fillRect (juce::Rectangle<float> (X (prev / project.sampleRate), (float) timeline.getY(), X (pc.from / project.sampleRate) - X (prev / project.sampleRate), (float) timeline.getHeight())); }
            prev = pc.to;
        }
        if (prev < project.length) { g.setColour (juce::Colours::black.withAlpha (0.65f)); g.fillRect (juce::Rectangle<float> (X (prev / project.sampleRate), (float) timeline.getY(), X (total) - X (prev / project.sampleRate), (float) timeline.getHeight())); }
        // franja para escuchar (abajo de la línea de tiempo)
        {
            auto strip = timeline.toFloat().withTrimmedTop (timeline.getHeight() * 2.0f / 3.0f).reduced (2.0f);
            g.setColour (colours::panel2.withAlpha (0.55f)); g.fillRoundedRectangle (strip, 4.0f);
            g.setColour (colours::dim); g.setFont (uiFont (10.5f));
            g.drawText (T ("▶ clic aquí (o doble clic en cualquier sitio) para escuchar desde ese punto"), strip.toNearestInt(), juce::Justification::centred);
        }
        if (listenFrom >= 0 && player.hasAudio())
        {
            g.setColour (colours::text);
            const float x = X (juce::jmin (total, listenFrom + player.position()));
            g.drawLine (x, (float) timeline.getY(), x, (float) timeline.getBottom(), 2.0f);
        }
        // regla
        g.setColour (colours::dim); g.setFont (uiFont (10.0f));
        for (double t = 0; t < total; t += total > 1800 ? 600 : (total > 600 ? 120 : 30))
            g.drawText (fmt (t), (int) X (t), timeline.getBottom() + 2, 50, 14, juce::Justification::centredLeft);
        g.setColour (colours::text); g.setFont (uiFont (13.0f));
        g.setColour (colours::text); g.setFont (uiFont (13.0f));
        g.drawFittedText (T ("Original: ") + fmt (total) + T ("  ·  Resultado: ") + fmt (project.outputSeconds()) + T ("  ·  ") + juce::String ((int) segs.size()) + T (" canciones, ")
                          + juce::String ((int) trans.size()) + T (" mezclas") + (selected >= 0 ? T ("  ·  Elegida la mezcla ") + juce::String (selected + 1) + T (" (") + fmt (trans[(size_t) selected].start) + ")" : juce::String()),
                          info, juce::Justification::topLeft, 2);
        if (listenInfo.isNotEmpty()) { g.setColour (colours::loop); g.setFont (uiFont (12.5f, true)); g.drawFittedText (listenInfo, listenArea, juce::Justification::centredLeft, 1); }
        auto helpArea = help;
        if (trans.empty())
        {
            g.setColour (colours::cue); g.setFont (uiFont (13.0f, true));
            g.drawFittedText (segs.empty() ? T ("Esta grabación no tiene registro de canciones (se grabó con una versión anterior o con otro programa): aquí solo puedes quitar tramos.")
                                           : T ("En esta grabación no hay ninguna mezcla entre dos canciones: no hay nada que arreglar. Puedes quitar tramos (desde / hasta) y exportar."),
                              helpArea.removeFromTop (36), juce::Justification::topLeft, 2);
        }
        g.setColour (colours::dim); g.setFont (uiFont (12.0f));
        g.drawFittedText (T ("Franjas de color: cada canción. Naranja: donde se mezclaban dos. Clic en una mezcla naranja y «Arreglar esta mezcla»: se quita el choque y se une la que sale con la que entra en un comienzo de compás. ")
                          + T ("Clic en una canción para quitar ese tramo. Para escuchar: la franja de abajo de la línea de tiempo, «Escuchar este tramo», y después de arreglar o quitar se compara solo (A = como estaba, B = como quedará; barra espaciadora para cambiar). ")
                          + T ("La grabación original nunca se toca: se exporta una copia «(editada)» con su lista de canciones."),
                          helpArea, juce::Justification::topLeft, 3);
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced (14);
        auto top = r.removeFromTop (28);
        other.setBounds (top.removeFromRight (120)); top.removeFromRight (8);
        files.setBounds (top);
        r.removeFromTop (12);
        timeline = r.removeFromTop (140);
        r.removeFromTop (22);
        info = r.removeFromTop (40);
        auto row = r.removeFromTop (30);
        fix.setBounds (row.removeFromLeft (200)); row.removeFromLeft (16);
        from.setBounds (row.removeFromLeft (100)); row.removeFromLeft (6);
        to.setBounds (row.removeFromLeft (100)); row.removeFromLeft (6);
        cutBtn.setBounds (row.removeFromLeft (150)); row.removeFromLeft (8);
        listenBtn.setBounds (row.removeFromLeft (170)); row.removeFromLeft (16);
        undo.setBounds (row.removeFromLeft (100));
        r.removeFromTop (8);
        listenArea = r.removeFromTop (20);
        player.setBounds (r.removeFromTop (130));
        r.removeFromTop (10);
        auto ex = r.removeFromTop (30);
        exportWav.setBounds (ex.removeFromLeft (150)); ex.removeFromLeft (8); exportFlac.setBounds (ex.removeFromLeft (150));
        r.removeFromTop (12);
        help = r;
    }
private:
    AppContext& ctx;
    juce::ComboBox files;
    juce::Array<juce::File> recordings;
    juce::TextButton other, fix, cutBtn, undo, exportWav, exportFlac, listenBtn;
    ABPlayer player;
    double listenFrom = -1;
    int listenTicket = 0;
    juce::String listenInfo;
    juce::Rectangle<int> listenArea;
    juce::TextEditor from, to;
    std::unique_ptr<juce::FileChooser> chooser;
    mixedit::Project project;
    std::vector<mixedit::Snap> snaps;
    juce::StringArray paths, names;
    std::vector<mixedit::Segment> segs;
    std::vector<mixedit::Transition> trans;
    int selected = -1;
    juce::Rectangle<int> timeline, info, help;
public:
    bool keyPressed (const juce::KeyPress& k) override
    {
        if (from.hasKeyboardFocus (false) || to.hasKeyboardFocus (false)) return false;
        return player.keyPressed (k);
    }
};

MixEditorWindow::MixEditorWindow (AppContext& c)
    : juce::DocumentWindow (T ("TornaDJ · Editar grabaciones"), colours::panel, juce::DocumentWindow::allButtons)
{
    setUsingNativeTitleBar (true);
    content = new Content (c);
    setContentOwned (content, true);
    setResizable (true, false);
    centreWithSize (getWidth(), getHeight()); setupToolWindow (*this);
}

void MixEditorWindow::openRecording (const juce::File& wav) { if (content != nullptr) { content->refreshList(); content->select (wav); content->open (wav); } }
} // namespace torna
