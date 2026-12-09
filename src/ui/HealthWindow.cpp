// TornaDJ — revisar la salud de las canciones y arreglar lo que se pueda. AGPLv3.
#include "HealthWindow.h"
#include "../engine/Analyzer.h"
#include "../library/Repair.h"
#include "ABPlayer.h"
#include "../engine/FFmpeg.h"
#include "../video/Cover.h"
#include <thread>
#if JUCE_LINUX
 #include <sys/resource.h>
 #include <sys/syscall.h>
 #include <unistd.h>
#endif

namespace torna
{
namespace
{
bool isVideoPath (const juce::String& p)
{
    for (auto* e : { ".mp4", ".mkv", ".webm", ".mov", ".avi", ".m4v", ".mpg", ".mpeg" }) if (p.endsWithIgnoreCase (e)) return true;
    return false;
}

double probeSeconds (const juce::File& f)
{
    const auto exe = ffmpeg::tool ("ffprobe");
    if (! exe.existsAsFile()) return 0;
    juce::ChildProcess p;
    if (! p.start ({ exe.getFullPathName(), "-v", "error", "-show_entries", "format=duration", "-of", "csv=p=0", f.getFullPathName() })) return 0;
    const auto s = p.readAllProcessOutput().trim();
    p.waitForProcessToFinish (20000);
    return s.getDoubleValue();
}

juce::String fold (juce::String s)
{
    s = s.toLowerCase();
    const char* from[] = { "á", "é", "í", "ó", "ú", "ü", "ñ" }; const char* to[] = { "a", "e", "i", "o", "u", "u", "n" };
    for (int i = 0; i < 7; ++i) s = s.replace (juce::String::fromUTF8 (from[i]), to[i]);
    return s.retainCharacters ("abcdefghijklmnopqrstuvwxyz0123456789");
}

juce::Colour levelColour (int l) { return l >= 2 ? juce::Colour (0xffff5a5a) : l == 1 ? juce::Colour (0xffffb347) : juce::Colour (0xff4cd964); }
juce::String levelText (int l) { return l >= 2 ? T ("Dañada") : l == 1 ? T ("Revisar") : l == 0 ? T ("Sana") : T ("Sin revisar"); }

// --------------------------------------------------------------------------------------------
class ReportContent : public juce::Component, private juce::ListBoxModel
{
public:
    ReportContent (HealthCenter& h, juce::StringArray scope) : hc (h), scopePaths (std::move (scope))
    {
        list.setModel (this);
        list.setRowHeight (40);
        list.setColour (juce::ListBox::backgroundColourId, colours::well);
        addAndMakeVisible (list);
        auto mk = [this] (juce::TextButton& b, const juce::String& t, const juce::String& tip, std::function<void()> fn)
        {
            b.setButtonText (t); b.setTooltip (tip); b.onClick = std::move (fn); addAndMakeVisible (b);
        };
        mk (listen, T ("▶ Escuchar ese momento"), T ("Suena 12 s desde 2 s antes del problema, por donde elijas arriba (auriculares, salida principal o solo cargarla en pausa)"), [this] { doListen(); });
        listenVia.addItemList ({ T ("Escuchar por los auriculares (el público no oye nada)"), T ("Escuchar por la salida principal"), T ("Solo cargarla en un plato, en pausa") }, 1);
        listenVia.setSelectedItemIndex (hc.ctx.props.getUserSettings()->getIntValue ("healthListen", 0), juce::dontSendNotification);
        listenVia.onChange = [this] { hc.ctx.props.getUserSettings()->setValue ("healthListen", listenVia.getSelectedItemIndex()); };
        addAndMakeVisible (listenVia);
        mk (okBtn, T ("Está bien así"), T ("No es un error (por ejemplo, un silencio a propósito): no vuelve a avisar"), [this] { doAccept(); });
        mk (copyBtn, T ("Usar la otra copia"), T ("Hay otra copia de esta canción en buen estado: la usa en tus listas y en la cola, con sus puntos y valoración"), [this] { doUseCopy(); });
        mk (moveBtn, T ("Apartar en «Para cambiar»"), T ("Mueve el archivo a la carpeta Música/Para cambiar (no se borra) para buscar uno nuevo con calma"), [this] { doMove(); });
        mk (identBtn, T ("Identificar…"), T ("Completa título, artista, género y portada desde Internet"), [this] { doIdentify(); });
        mk (videoBtn, T ("Preparar a 720p"), T ("Crea una copia del vídeo a 720p (más ligera) y la usa en su lugar"), [this] { doVideo(); });
        mk (recheck, T ("Revisar otra vez"), {}, [this] { auto p = selected(); if (p.isNotEmpty()) hc.check ({ p }, juce::File (p).getFileNameWithoutExtension(), false); });
        mk (repairBtn, T ("Intentar reparar…"), T ("Usa la herramienta adecuada para cada problema (chasquidos, saturación, canal invertido o mudo, letras dañadas), te deja escuchar antes y después, y guarda la reparada sin borrar el original. Si no tiene arreglo, te dice por qué y qué hacer"), [this] { if (auto p = selected(); p.isNotEmpty()) hc.openRepair (p); });
        mk (undoBtn, T ("Volver al original"), T ("Deshace la reparación: devuelve el original a su carpeta y lo usa otra vez"), [this] { doUndo(); });
        mk (repairAllBtn, T ("Reparar todas las que se pueda…"), T ("Primero te dice cuántas tienen arreglo y qué se hará; los originales se guardan aparte"), [this] { hc.repairAll (visiblePaths()); });
        mk (exportBtn, T ("Exportar el informe…"), T ("Guarda la lista de problemas (qué tiene cada una y en qué minuto) en un archivo CSV"), [this] { doExport(); });
        filter.addItemList ({ T ("Con problemas (sin las aceptadas)"), T ("Solo dañadas"), T ("Todas las revisadas") }, 1);
        filter.setSelectedItemIndex (0, juce::dontSendNotification);
        filter.onChange = [this] { reload(); };
        addAndMakeVisible (filter);
        reload();
        startTimerHz (2);
        setSize (1080, 640);
    }
    void reload()
    {
        const auto keep = selected();
        rows.clear();
        for (const auto& e : hc.ctx.library.allEntries())
        {
            if (! scopePaths.isEmpty() && ! scopePaths.contains (e.path)) continue;
            if (e.health < 0) continue;
            const int f = filter.getSelectedItemIndex();
            if (f == 0 && (e.health == 0 || e.healthOk)) continue;
            if (f == 1 && e.health < 2) continue;
            rows.push_back (e);
        }
        std::stable_sort (rows.begin(), rows.end(), [] (const LibEntry& a, const LibEntry& b) { return a.health > b.health; });
        list.updateContent();
        int sel = 0;
        for (int i = 0; i < (int) rows.size(); ++i) if (rows[(size_t) i].path == keep) sel = i;
        if (! rows.empty()) list.selectRow (sel);
        updateButtons();
        repaint();
    }
    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        g.setColour (colours::text);
        g.setFont (uiFont (13.0f));
        int ok = 0, warn = 0, bad = 0, unchecked = 0;
        for (const auto& e : hc.ctx.library.allEntries())
        {
            if (! scopePaths.isEmpty() && ! scopePaths.contains (e.path)) continue;
            if (e.health < 0) ++unchecked; else if (e.health == 0 || e.healthOk) ++ok; else if (e.health == 1) ++warn; else ++bad;
        }
        juce::String head;
        if (ok + warn + bad > 0) head << T ("Tu música está ") << juce::roundToInt (100.0 * ok / (ok + warn + bad)) << T (" % sana   ·   ");
        head << T ("Sanas: ") << ok << T ("   ·   Revisar: ") << warn << T ("   ·   Dañadas: ") << bad << T ("   ·   Sin revisar: ") << unchecked;
        if (hc.busy()) head << T ("   ·   revisando…");
        g.drawText (head, 14, 8, getWidth() - 360, 24, juce::Justification::centredLeft);
        // detalle de la seleccionada
        auto d = detailArea;
        g.setColour (colours::well); g.fillRoundedRectangle (d.toFloat(), 8.0f);
        d.reduce (14, 12);
        const auto* e = current();
        if (e == nullptr)
        {
            g.setColour (colours::dim);
            g.drawFittedText (rows.empty() ? T ("No hay canciones con problemas aquí. Revisa más desde Biblioteca › Herramientas › «Revisar la salud».") : juce::String(),
                              d, juce::Justification::centred, 4);
            return;
        }
        g.setColour (colours::text); g.setFont (uiFont (16.0f, true));
        g.drawFittedText (e->title.isNotEmpty() ? e->title : juce::File (e->path).getFileNameWithoutExtension(), d.removeFromTop (24), juce::Justification::centredLeft, 1);
        g.setColour (colours::dim); g.setFont (uiFont (12.0f));
        g.drawFittedText ((e->artist.isNotEmpty() ? e->artist + juce::String::fromUTF8 ("   ·   ") : juce::String()) + e->path, d.removeFromTop (20), juce::Justification::centredLeft, 1);
        d.removeFromTop (8);
        const auto rep = health::decode (e->healthInfo);
        issueRows.clear();
        for (const auto& i : rep.issues)
        {
            auto row = d.removeFromTop (44);
            issueRows.push_back ({ row, i.at });
            g.setColour (i.severity == 0 ? colours::dim : levelColour (i.fixableOnPlay ? 0 : i.severity));
            g.fillEllipse ((float) row.getX(), (float) row.getY() + 6, 10.0f, 10.0f);
            g.setColour (colours::text); g.setFont (uiFont (13.0f));
            g.drawFittedText ((i.at >= 0 ? health::timeText (i.at) + "  " : juce::String()) + i.text, row.withTrimmedLeft (18), juce::Justification::topLeft, 2);
        }
        if (rep.cutoffHz > 0)
        {
            g.setColour (colours::dim); g.setFont (uiFont (11.5f));
            g.drawText (T ("Los agudos llegan hasta ") + juce::String (rep.cutoffHz / 1000.0, 1) + " kHz", d.removeFromTop (18), juce::Justification::centredLeft);
        }
        if (e->healthOk) { g.setColour (colours::loop); g.drawText (T ("Marcada como «está bien así»"), d.removeFromTop (18), juce::Justification::centredLeft); }
        {
            const auto pl = repair::plan (rep, *e);
            repair::Record rec;
            g.setFont (uiFont (12.0f));
            if (repair::findRecord (e->path, rec))
            { g.setColour (colours::loop); g.drawFittedText (T ("Reparada por TornaDJ (el original está guardado: «Volver al original» lo devuelve)"), d.removeFromTop (20), juce::Justification::centredLeft, 1); }
            else if (pl.any())
            { g.setColour (colours::loop); g.drawFittedText (T ("Tiene arreglo: ") + pl.can.joinIntoString ("; ").toLowerCase(), d.removeFromTop (34), juce::Justification::topLeft, 2); }
            else if (! pl.cannot.isEmpty())
            { g.setColour (colours::dim); g.drawFittedText (T ("Sin arreglo posible: ") + pl.cannot[0], d.removeFromTop (34), juce::Justification::topLeft, 2); }
        }
        const auto other = hc.betterCopy (*e);
        if (other.isNotEmpty())
        {
            g.setColour (colours::loop); g.setFont (uiFont (12.5f, true));
            g.drawFittedText (T ("Hay otra copia en buen estado: ") + juce::File (other).getFileName(), d.removeFromTop (34), juce::Justification::topLeft, 2);
        }
    }
    void mouseDown (const juce::MouseEvent& ev) override
    {
        // clic en un problema: lo elige para «Escuchar ese momento»
        for (auto& [r, at] : issueRows) if (r.contains (ev.getPosition())) { chosenAt = at; repaint(); }
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced (12);
        auto top = r.removeFromTop (28);
        filter.setBounds (top.removeFromRight (300));
        top.removeFromRight (8);
        listenVia.setBounds (top.removeFromRight (360));
        r.removeFromTop (6);
        auto bottom = r.removeFromBottom (36);
        r.removeFromBottom (8);
        exportBtn.setBounds (bottom.removeFromRight (190));
        bottom.removeFromRight (8);
        recheck.setBounds (bottom.removeFromRight (150));
        bottom.removeFromRight (8);
        repairAllBtn.setBounds (bottom.removeFromRight (250));
        list.setBounds (r.removeFromLeft (r.getWidth() * 2 / 5));
        r.removeFromLeft (10);
        auto buttons = r.removeFromBottom (80);
        detailArea = r.withTrimmedBottom (8);
        auto row1 = buttons.removeFromTop (36), row2 = buttons.withTrimmedTop (8);
        const int w1 = row1.getWidth() / 4;
        listen.setBounds (row1.removeFromLeft (w1).reduced (2, 0)); repairBtn.setBounds (row1.removeFromLeft (w1).reduced (2, 0));
        okBtn.setBounds (row1.removeFromLeft (w1).reduced (2, 0)); copyBtn.setBounds (row1.reduced (2, 0));
        moveBtn.setBounds (row2.removeFromLeft (w1).reduced (2, 0)); identBtn.setBounds (row2.removeFromLeft (w1).reduced (2, 0));
        videoBtn.setBounds (row2.removeFromLeft (w1).reduced (2, 0)); undoBtn.setBounds (row2.reduced (2, 0));
    }
private:
    int getNumRows() override { return (int) rows.size(); }
    void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool sel) override
    {
        if (row < 0 || row >= (int) rows.size()) return;
        const auto& e = rows[(size_t) row];
        g.fillAll (sel ? colours::panel2 : (row % 2 ? colours::well : colours::well.brighter (0.03f)));
        const int l = e.healthOk ? 0 : e.health;
        g.setColour (levelColour (l)); g.fillRect (0, 0, 4, h);
        g.setColour (colours::text); g.setFont (uiFont (13.0f, true));
        g.drawText (e.title.isNotEmpty() ? e.title : juce::File (e.path).getFileNameWithoutExtension(), 12, 3, w - 100, 18, juce::Justification::centredLeft);
        g.setColour (colours::dim); g.setFont (uiFont (11.5f));
        g.drawText (health::decode (e.healthInfo).summary(), 12, 21, w - 100, 16, juce::Justification::centredLeft);
        g.setColour (levelColour (l)); g.setFont (uiFont (11.5f, true));
        g.drawText (e.healthOk ? T ("Aceptada") : levelText (l), w - 86, 0, 80, h, juce::Justification::centredRight);
    }
    void selectedRowsChanged (int) override { chosenAt = -2; updateButtons(); repaint(); }
    const LibEntry* current() const { const int r = list.getSelectedRow(); return r >= 0 && r < (int) rows.size() ? &rows[(size_t) r] : nullptr; }
    juce::String selected() const { const auto* e = current(); return e != nullptr ? e->path : juce::String(); }
    void updateButtons()
    {
        const auto* e = current();
        const bool any = e != nullptr;
        for (auto* b : { &listen, &okBtn, &moveBtn, &identBtn, &recheck }) b->setEnabled (any);
        copyBtn.setEnabled (any && hc.betterCopy (*e).isNotEmpty());
        repairBtn.setEnabled (any);   // si no tiene arreglo, la ventana lo explica y ofrece el taller de restauración
        repair::Record rec;
        undoBtn.setEnabled (any && repair::findRecord (e->path, rec));
        bool anyFix = false;
        for (const auto& r : rows) if (! r.healthOk && repair::plan (health::decode (r.healthInfo), r).any()) { anyFix = true; break; }
        repairAllBtn.setEnabled (anyFix);
        videoBtn.setEnabled (any && isVideoPath (e->path));
    }
    void doListen()
    {
        const auto* e = current(); if (e == nullptr) return;
        double at = chosenAt;
        if (at < -1)
            for (const auto& i : health::decode (e->healthInfo).issues) if (i.at >= 0) { at = i.at; break; }
        if (hc.hooks.listen) hc.hooks.listen (juce::File (e->path), juce::jmax (0.0, at - 2.0));
    }
    void doAccept()
    {
        const auto* e = current(); if (e == nullptr) return;
        auto copy = *e; copy.healthOk = ! copy.healthOk;
        hc.ctx.library.store (copy);
        if (hc.hooks.libraryChanged) hc.hooks.libraryChanged();
        reload();
    }
    void doUseCopy()
    {
        const auto* e = current(); if (e == nullptr) return;
        const auto other = hc.betterCopy (*e), from = e->path;
        if (other.isEmpty()) return;
        hc.ctx.library.replacePath (from, other);
        if (hc.hooks.replaced) hc.hooks.replaced (from, other);
        hc.ctx.notify (T ("Ahora se usa «") + juce::File (other).getFileName() + T ("» en tus listas y en la cola (con sus puntos y valoración)"));
        if (hc.hooks.libraryChanged) hc.hooks.libraryChanged();
        reload();
    }
    void doMove()
    {
        const auto* e = current(); if (e == nullptr) return;
        juce::String err;
        if (hc.moveToReplaceFolder (e->path, err)) hc.ctx.notify (T ("Apartada en Música/Para cambiar: ") + juce::File (e->path).getFileName());
        else hc.ctx.notify (T ("No se pudo mover: ") + err);
        reload();
    }
    juce::StringArray visiblePaths() const { juce::StringArray p; for (const auto& r : rows) if (! r.healthOk) p.add (r.path); return p; }
    void doUndo()
    {
        const auto* e = current(); if (e == nullptr) return;
        juce::String err;
        if (! hc.undoRepair (e->path, err)) hc.ctx.notify (T ("No se pudo volver al original: ") + err);
        reload();
    }
    void doIdentify() { const auto* e = current(); if (e != nullptr && hc.hooks.identify) hc.hooks.identify (juce::File (e->path)); }
    void doVideo()
    {
        const auto* e = current(); if (e == nullptr) return;
        const auto path = e->path;
        auto* hcp = &hc;
        const int task = hc.ctx.tasks.begin (T ("Preparar vídeo a 720p: ") + juce::File (path).getFileName());
        juce::Component::SafePointer<ReportContent> safe (this);
        std::thread ([hcp, path, task, safe]
        {
            juce::String np, err;
            const bool ok = hcp->makeVideo720 (path, np, err);
            juce::MessageManager::callAsync ([hcp, ok, np, err, task, safe]
            {
                hcp->ctx.tasks.end (task, ok ? T ("Listo") : err, ! ok);
                hcp->ctx.notifyDone (ok ? T ("Vídeo preparado a 720p: ") + juce::File (np).getFileName() : T ("No se pudo preparar el vídeo: ") + err);
                if (safe != nullptr) safe->reload();
            });
        }).detach();
    }
    void doExport()
    {
        chooser = std::make_unique<juce::FileChooser> (T ("Guardar el informe"), juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("TornaDJ - salud de las canciones.csv"), "*.csv");
        juce::Component::SafePointer<ReportContent> safe (this);
        chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting, [safe] (const juce::FileChooser& fc)
        {
            if (safe == nullptr || fc.getResult() == juce::File()) return;
            const bool ok = safe->hc.exportReport (fc.getResult(), safe->scopePaths);
            safe->hc.ctx.notify (ok ? T ("Informe guardado: ") + fc.getResult().getFileName() : T ("No se pudo guardar el informe"));
        });
    }
    void startTimerHz (int hz) { timer.cb = [this] { if (hc.busy() != wasBusy || hc.busy()) { wasBusy = hc.busy(); if (++ticks % 4 == 0 || ! wasBusy) reload(); } }; timer.startTimerHz (hz); }
    struct CbTimer : juce::Timer { std::function<void()> cb; void timerCallback() override { if (cb) cb(); } } timer;
    bool wasBusy = false; int ticks = 0;

    HealthCenter& hc;
    juce::StringArray scopePaths;
    std::vector<LibEntry> rows;
    juce::ListBox list;
    juce::ComboBox filter, listenVia;
    juce::TextButton listen, okBtn, copyBtn, moveBtn, identBtn, videoBtn, recheck, exportBtn, repairBtn, undoBtn, repairAllBtn;
    juce::Rectangle<int> detailArea;
    std::vector<std::pair<juce::Rectangle<int>, double>> issueRows;
    double chosenAt = -2;
    std::unique_ptr<juce::FileChooser> chooser;
};

// --------------------------------------------------------------------------------------------
// «Intentar reparar»: qué se puede arreglar (cada cosa se puede apagar), escuchar antes y después, y guardar.
class RepairContent : public juce::Component, private juce::Timer
{
public:
    RepairContent (HealthCenter& h, LibEntry e) : hc (h), entry (std::move (e)), player (h.ctx)
    {
        plan = repair::plan (health::decode (entry.healthInfo), entry);
        auto opt = [this] (bool repair::Plan::* flag, const juce::String& text, const juce::String& tip)
        {
            if (! (plan.*flag)) return;
            auto b = std::make_unique<juce::ToggleButton> (text);
            b->setToggleState (true, juce::dontSendNotification);
            b->setTooltip (tip);
            b->onClick = [this] { changed(); };
            addAndMakeVisible (*b);
            options.push_back ({ std::move (b), flag });
        };
        using Plan = repair::Plan;
        opt (&Plan::declick, T ("Quitar chasquidos"), T ("Busca los chasquidos y rellena cada uno con lo que la música hacía alrededor"));
        opt (&Plan::decrackle, T ("Quitar crepitado"), T ("Para los chasquidos muy seguidos (disco rayado o con polvo)"));
        opt (&Plan::declip, T ("Reconstruir picos saturados"), T ("Recalcula la forma de los golpes recortados; ayuda en saturación leve"));
        opt (&Plan::dc, T ("Quitar desvío de continua"), {});
        opt (&Plan::invertRight, T ("Dar la vuelta al canal invertido"), {});
        opt (&Plan::fillSilentChannel, T ("Copiar el canal que suena al mudo"), {});
        opt (&Plan::tags, T ("Corregir letras dañadas en los datos"), T ("Título, artista, álbum y género («CanciÃ³n» → «Canción»)"));
        if (plan.declick || plan.decrackle)
        {
            sens.setRange (0, 100, 1);
            sens.setValue (plan.clickSens, juce::dontSendNotification);
            sens.setTextValueSuffix (" %");
            sens.setTextBoxStyle (juce::Slider::TextBoxRight, false, 64, 22);
            sens.setTooltip (T ("Más alto: encuentra chasquidos más pequeños, pero podría tocar golpes de la música (escucha «lo quitado»)"));
            sens.onValueChange = [this] { changed(); };
            addAndMakeVisible (sens);
            sensLabel.setText (T ("Sensibilidad de los chasquidos"), juce::dontSendNotification);
            addAndMakeVisible (sensLabel);
        }
        prepare.setButtonText (T ("Preparar y escuchar"));
        prepare.setTooltip (T ("Repara la canción entera en memoria (no guarda nada) para comparar A (como está) y B (reparada)"));
        prepare.onClick = [this] { render(); };
        addAndMakeVisible (prepare);
        save.setButtonText (plan.audio() ? T ("Guardar la reparada y usarla") : T ("Corregir los datos"));
        save.setTooltip (T ("La reparada queda al lado del original con « (reparada)» en el nombre; el original se guarda aparte y puedes volver a él"));
        save.onClick = [this] { doSave(); };
        addAndMakeVisible (save);
        close.setButtonText (T ("Cerrar"));
        close.onClick = [this] { if (auto* w = findParentComponentOfClass<juce::DocumentWindow>()) w->closeButtonPressed(); };
        addAndMakeVisible (close);
        deep.setButtonText (T ("Restaurar a fondo…"));
        deep.setTooltip (T ("Abre la canción en el taller de restauración: además quita soplido, zumbido de la corriente, retumbo, "
                            "corrige la velocidad y mucho más, con todos los ajustes a mano"));
        deep.onClick = [this] { player.stop(); if (hc.ctx.openRestore) hc.ctx.openRestore (juce::StringArray (entry.path)); };
        addAndMakeVisible (deep);
        player.setPlaceholder (plan.audio() ? T ("Pulsa «Preparar y escuchar» para comparar el original (A) con la reparada (B) y oír lo quitado (C)")
                                            : T ("Solo cambian los datos: el sonido queda igual"));
        addAndMakeVisible (player);
        prepare.setEnabled (plan.audio());
        startTimerHz (5);
        setSize (860, 640);
    }
    ~RepairContent() override { cancel->store (true); player.stop(); }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        auto r = getLocalBounds().reduced (16);
        g.setColour (colours::text); g.setFont (uiFont (17.0f, true));
        g.drawFittedText (entry.title.isNotEmpty() ? entry.title : juce::File (entry.path).getFileNameWithoutExtension(), r.removeFromTop (24), juce::Justification::centredLeft, 1);
        g.setColour (colours::dim); g.setFont (uiFont (12.0f));
        g.drawFittedText ((entry.artist.isNotEmpty() ? entry.artist + juce::String::fromUTF8 ("   ·   ") : juce::String()) + entry.path, r.removeFromTop (18), juce::Justification::centredLeft, 1);
        g.setColour (colours::loop); g.setFont (uiFont (13.5f, true));
        g.drawText (plan.any() ? T ("Se puede arreglar (apaga lo que no quieras):") : T ("Esta canción no tiene nada que se pueda reparar"), canTitle, juce::Justification::centredLeft);
        if (! plan.cannot.isEmpty())
        {
            auto c = cannotArea;
            g.setColour (colours::text); g.setFont (uiFont (13.5f, true));
            g.drawText (T ("No tiene arreglo (y qué hacer):"), c.removeFromTop (22), juce::Justification::centredLeft);
            g.setFont (uiFont (12.5f));
            for (const auto& t : plan.cannot)
            {
                g.setColour (colours::dim);
                g.drawFittedText (juce::String::fromUTF8 ("• ") + t, c.removeFromTop (34), juce::Justification::topLeft, 2);
            }
        }
        g.setColour (status.startsWith ("!") ? juce::Colour (0xffff5a5a) : colours::dim);
        g.setFont (uiFont (12.5f));
        g.drawFittedText (status.trimCharactersAtStart ("!"), statusArea, juce::Justification::centredLeft, 2);
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced (16);
        r.removeFromTop (48);
        canTitle = r.removeFromTop (24);
        for (auto& o : options) o.button->setBounds (r.removeFromTop (26).withTrimmedLeft (8));
        if (sens.isVisible())
        {
            auto row = r.removeFromTop (30).withTrimmedLeft (8);
            sensLabel.setBounds (row.removeFromLeft (230));
            sens.setBounds (row.removeFromLeft (360));
        }
        r.removeFromTop (8);
        cannotArea = r.removeFromTop (plan.cannot.isEmpty() ? 0 : 24 + 34 * plan.cannot.size());
        auto bottom = r.removeFromBottom (36);
        close.setBounds (bottom.removeFromRight (120));
        bottom.removeFromRight (8);
        deep.setBounds (bottom.removeFromLeft (juce::jmin (200, juce::jmax (0, bottom.getWidth() - 490))));
        save.setBounds (bottom.removeFromRight (270));
        bottom.removeFromRight (8);
        prepare.setBounds (bottom.removeFromRight (200));
        r.removeFromBottom (8);
        statusArea = r.removeFromBottom (36);
        r.removeFromBottom (4);
        player.setBounds (r.removeFromBottom (juce::jmin (130, r.getHeight())));
    }
private:
    struct Option { std::unique_ptr<juce::ToggleButton> button; bool repair::Plan::* flag; };

    repair::Plan current() const
    {
        auto p = plan;
        for (const auto& o : options) p.*(o.flag) = o.button->getToggleState();
        if (sens.isVisible()) p.clickSens = (float) sens.getValue();
        return p;
    }
    void changed()
    {
        const auto p = current();
        save.setButtonText (p.audio() ? T ("Guardar la reparada y usarla") : T ("Corregir los datos"));
        save.setEnabled (p.any() && ! busy);
        prepare.setEnabled (p.audio() && ! busy);
        if (hasRender) { status = T ("Cambiaste algo: pulsa «Preparar y escuchar» otra vez para oír el resultado nuevo"); hasRender = false; }
        repaint();
    }
    void timerCallback() override
    {
        if (busy) { status = busyText + " " + juce::String (juce::roundToInt (progress.load() * 100.0f)) + " %"; repaint(); }
    }
    void setBusy (bool b, const juce::String& t = {})
    {
        busy = b; busyText = t;
        const auto p = current();
        prepare.setEnabled (! b && p.audio());
        save.setEnabled (! b && p.any());
        for (auto& o : options) o.button->setEnabled (! b);
        sens.setEnabled (! b);
    }
    void render()
    {
        const auto p = current();
        if (! p.audio() || busy) return;
        player.stop();
        setBusy (true, T ("Reparando en memoria…"));
        progress = 0;
        auto c = cancel; auto* pr = &progress;
        const auto path = entry.path;
        juce::Component::SafePointer<RepairContent> safe (this);
        launchBackground ([safe, p, c, pr, path]
        {
            juce::AudioFormatManager formats; formats.registerBasicFormats();
            juce::AudioBuffer<float> before, after, removed; double sr = 0; juce::String err;
            restore::Report rep;
            bool ok = analyzer::decodeFile (formats, juce::File (path), before, sr, err, c.get());
            if (ok)
            {
                if (before.getNumChannels() == 1) { juce::AudioBuffer<float> st (2, before.getNumSamples()); st.copyFrom (0, 0, before, 0, 0, before.getNumSamples()); st.copyFrom (1, 0, before, 0, 0, before.getNumSamples()); before = std::move (st); }
                after.makeCopyOf (before);
                ok = repair::apply (after, sr, p, rep, &removed, [pr] (float f, const juce::String&) { pr->store (f); }, [c] { return c->load(); });
                if (! ok) err = T ("cancelada");
            }
            if (c->load()) return;
            auto shared = std::make_shared<std::tuple<juce::AudioBuffer<float>, juce::AudioBuffer<float>, juce::AudioBuffer<float>>> (std::move (before), std::move (after), std::move (removed));
            const bool showRemovedBg = ! p.invertRight && ! p.fillSilentChannel;
            const auto lufs = ok ? ABPlayer::measureLufs (std::get<0> (*shared), sr, std::get<1> (*shared), sr,
                                                          showRemovedBg ? std::get<2> (*shared) : juce::AudioBuffer<float>(), sr)
                                 : std::array<float, 3> { -70.0f, -70.0f, -70.0f };   // en segundo plano: no congela la ventana
            juce::MessageManager::callAsync ([safe, ok, err, sr, rep, shared, p, lufs]
            {
                if (safe == nullptr) return;
                auto& v = *safe;
                v.setBusy (false);
                if (! ok) { v.status = T ("!No se pudo preparar: ") + err; v.repaint(); return; }
                v.rendered.makeCopyOf (std::get<1> (*shared));
                v.renderedRate = sr; v.renderedPlan = p; v.hasRender = true;
                const bool showRemoved = ! p.invertRight && ! p.fillSilentChannel;
                v.player.setAudio (std::move (std::get<0> (*shared)), sr, std::move (std::get<1> (*shared)), sr,
                                   showRemoved ? std::move (std::get<2> (*shared)) : juce::AudioBuffer<float>(), showRemoved ? sr : 0.0,
                                   T ("A · Como está"), T ("B · Reparada"), T ("C · Lo quitado"), &lufs);
                juce::StringArray s;
                if (rep.clicks > 0) s.add (juce::String (rep.clicks) + T (" chasquidos reparados"));
                if (rep.crackles > 0) s.add (juce::String (rep.crackles) + T (" de crepitado"));
                if (rep.clippedRuns > 0) s.add (juce::String (rep.clippedRuns) + T (" picos saturados reconstruidos"));
                s.addArray (rep.notes);
                v.status = (s.isEmpty() ? T ("Listo") : s.joinIntoString (" · ")) + T (". Compara A y B; si te gusta, guárdala.");
                v.repaint();
            });
        }, 10);
    }
    void doSave()
    {
        const auto p = current();
        if (! p.any() || busy) return;
        player.stop();
        setBusy (true, p.audio() ? T ("Guardando la reparada…") : T ("Corrigiendo los datos…"));
        progress = 0;
        auto* hcp = &hc;
        const auto e = entry;
        const bool useRender = hasRender && p.audio();
        auto audio = std::make_shared<juce::AudioBuffer<float>> ();
        if (useRender) *audio = std::move (rendered);
        hasRender = false;
        const double sr = renderedRate;
        auto c = cancel;
        juce::Component::SafePointer<RepairContent> safe (this);
        launchBackground ([hcp, e, p, useRender, audio, sr, c, safe]
        {
            juce::String np, err;
            const bool ok = useRender ? repair::commit (hcp->ctx.library, e, p, *audio, sr, np, err)
                                      : repair::repairFile (hcp->ctx.library, e, p, np, err, nullptr, c.get());
            juce::MessageManager::callAsync ([hcp, ok, np, err, e, safe]
            {
                if (! ok)
                {
                    if (safe != nullptr) { safe->setBusy (false); safe->status = T ("!No se pudo guardar: ") + err; safe->repaint(); }
                    return;
                }
                hcp->ctx.notifyDone (np == e.path ? T ("Datos corregidos: ") + juce::File (np).getFileName()
                                                  : T ("Reparada: ") + juce::File (np).getFileName() + T (" (el original quedó guardado aparte)"));
                hcp->afterRepair ({ e.path }, { np });
                if (safe != nullptr)
                    if (auto* w = safe->findParentComponentOfClass<juce::DocumentWindow>()) w->closeButtonPressed();
            });
        }, 10);
    }

    HealthCenter& hc;
    LibEntry entry;
    repair::Plan plan, renderedPlan;
    std::vector<Option> options;
    juce::Slider sens { juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight };
    juce::Label sensLabel;
    juce::TextButton prepare, save, close, deep;
    ABPlayer player;
    juce::Rectangle<int> canTitle, cannotArea, statusArea;
    juce::String status, busyText;
    bool busy = false, hasRender = false;
    std::atomic<float> progress { 0 };
    std::shared_ptr<std::atomic<bool>> cancel = std::make_shared<std::atomic<bool>> (false);
    juce::AudioBuffer<float> rendered;
    double renderedRate = 0;
};

class RepairWindow : public juce::DocumentWindow
{
public:
    RepairWindow (juce::Component* c, std::function<void()> onClose)
        : juce::DocumentWindow (T ("TornaDJ · Intentar reparar"), colours::panel, juce::DocumentWindow::allButtons), closed (std::move (onClose))
    {
        setUsingNativeTitleBar (true);
        setContentOwned (c, true);
        setResizable (true, false);
        centreWithSize (getWidth(), getHeight()); setupToolWindow (*this);
        setVisible (true);
    }
    void closeButtonPressed() override { if (closed) juce::MessageManager::callAsync (closed); }
    std::function<void()> closed;
};

class ReportWindow : public juce::DocumentWindow
{
public:
    ReportWindow (juce::Component* c, std::function<void()> onClose)
        : juce::DocumentWindow (T ("Salud de las canciones"), colours::panel, juce::DocumentWindow::allButtons), closed (std::move (onClose))
    {
        setUsingNativeTitleBar (true);
        setContentOwned (c, true);
        setResizable (true, false);
        centreWithSize (getWidth(), getHeight()); setupToolWindow (*this);
        setVisible (true);
    }
    void closeButtonPressed() override { if (closed) juce::MessageManager::callAsync (closed); }
    std::function<void()> closed;
};
} // namespace

// ------------------------------------------------------------------------------------------------
HealthCenter::HealthCenter (AppContext& c, Hooks h) : ctx (c), hooks (std::move (h)) {}
HealthCenter::~HealthCenter()
{
    cancelFlag.store (true);
    for (int i = 0; i < 400 && running.load(); ++i) juce::Thread::sleep (10);
}

void HealthCenter::check (const juce::StringArray& paths, const juce::String& title, bool openReport)
{
    if (paths.isEmpty()) return;
    if (running.exchange (true)) { ctx.notify (T ("Ya hay una revisión en marcha (mírala en Actividad)")); return; }
    cancelFlag.store (false);
    lastScope = paths;
    const int task = ctx.tasks.begin (T ("Revisar la salud: ") + title, [this] { cancelFlag.store (true); });
    std::thread ([this, paths, title, task, openReport]
    {
       #if JUCE_LINUX
        setpriority (PRIO_PROCESS, (id_t) syscall (SYS_gettid), 15);   // por debajo de todo lo que suena
        // y el disco, solo cuando nadie más lo usa (lo heredan FFmpeg y ffprobe): leer 878 canciones no debe
        // quitarle disco al plato que carga la siguiente
        syscall (SYS_ioprio_set, 1 /* IOPRIO_WHO_PROCESS */, (int) syscall (SYS_gettid), (3 << 13) /* IOPRIO_CLASS_IDLE */);
       #else
        platform::lowerThreadPriority (15);
       #endif
        juce::AudioFormatManager formats; formats.registerBasicFormats();
        int done = 0, bad = 0, warn = 0;
        for (const auto& p : paths)
        {
            if (cancelFlag.load()) break;
            // con música sonando, más despacio: una pausa entre canciones deja respirar al equipo
            for (int k = 0; k < 8 && ! cancelFlag.load(); ++k)
            {
                bool anyPlaying = false;
                for (int d = 0; d < kNumDecks; ++d) anyPlaying = anyPlaying || ctx.engine.state (d).playing.load();
                if (! anyPlaying) break;
                juce::Thread::sleep (100);
            }
            const juce::File f (p);
            ctx.tasks.progress (task, (float) done / (float) paths.size(), juce::String (done + 1) + "/" + juce::String (paths.size()) + "  " + f.getFileName());
            LibEntry e;
            if (! ctx.library.lookup (f, e)) e = ctx.library.describe (f, formats);
            health::Report rep;
            if (! f.existsAsFile())
            {
                health::Issue i; i.kind = health::Issue::Decode; i.severity = 2; i.text = T ("El archivo ya no existe (¿se movió o se borró?)");
                rep.issues.push_back (i);
            }
            else
            {
                const auto errs = health::ffmpegErrors (f);
                juce::AudioBuffer<float> audio; double sr = 0; juce::String err;
                if (analyzer::decodeFile (formats, f, audio, sr, err, &cancelFlag))
                    rep = health::analyse (audio, sr, errs, probeSeconds (f));
                else if (! cancelFlag.load())
                {
                    health::Issue i; i.kind = health::Issue::Decode; i.severity = 2; i.text = T ("No se puede leer: ") + err;
                    rep.issues.push_back (i);
                }
                if (isVideoPath (p)) health::checkVideo (rep, f);
                health::checkLossless (rep, f);
                // ¿cambió el archivo sin que nadie lo tocara? (mismo tamaño y fecha, distinto contenido)
                const auto ck = health::fileChecksum (f);
                const auto sz = f.getSize(); const auto mt = f.getLastModificationTime().toMilliseconds();
                if (ck.isNotEmpty() && e.checksum.isNotEmpty() && e.checksum != ck && e.checksumSize == sz && e.checksumMtime == mt)
                {
                    health::Issue i; i.kind = health::Issue::Changed; i.severity = 2;
                    i.text = T ("El archivo cambió sin que nadie lo tocara (mismo tamaño y fecha, otro contenido): el disco o la memoria donde está puede estar fallando. Copia tu música a otro lugar cuanto antes.");
                    rep.issues.push_back (i);
                }
                if (ck.isNotEmpty()) { e.checksum = ck; e.checksumSize = sz; e.checksumMtime = mt; }
                health::checkMetadata (rep, e.title, e.artist, e.genre, isVideoPath (p) || ffmpeg::readCover (f).isValid(), f.getFileName());
            }
            if (cancelFlag.load()) break;
            e.health = rep.level();
            e.healthInfo = health::encode (rep);
            ctx.library.store (e);
            if (e.health == 2 && ! e.healthOk) ++bad; else if (e.health == 1 && ! e.healthOk) ++warn;
            ++done;
        }
        const bool cancelled = cancelFlag.load();
        juce::MessageManager::callAsync ([this, task, done, bad, warn, title, cancelled, openReport, total = paths.size()]
        {
            running.store (false);
            juce::String msg;
            msg << T ("Salud de ") << title << ": " << done << T (" revisadas · ") << bad << T (" dañadas · ") << warn << T (" para revisar");
            if (cancelled) msg << T (" (detenida: faltaron ") << (total - done) << ")";
            ctx.tasks.end (task, msg);
            ctx.notifyDone (msg);
            if (hooks.libraryChanged) hooks.libraryChanged();
            if (openReport && (bad + warn) > 0) showReport (lastScope);
        });
    }).detach();
}

void HealthCenter::showReport (const juce::StringArray& paths)
{
    window = std::make_unique<ReportWindow> (new ReportContent (*this, paths), [this] { window.reset(); });
    window->toFront (true);
}

juce::String HealthCenter::betterCopy (const LibEntry& d) const
{
    const auto t = fold (d.title), a = fold (d.artist);
    if (t.length() < 3) return {};
    juce::String best; int bestHealth = 99;
    for (const auto& e : ctx.library.allEntries())
    {
        if (e.path == d.path || ! juce::File (e.path).existsAsFile()) continue;
        const bool sameName = fold (e.title) == t && (a.isEmpty() || fold (e.artist) == a);
        if (! sameName || (d.duration > 0 && e.duration > 0 && std::abs (d.duration - e.duration) > 12.0)) continue;
        const int h = e.healthOk ? 0 : (e.health < 0 ? 1 : e.health);   // sin revisar cuenta como «quizá»
        if (h < bestHealth && h < (d.healthOk ? 0 : d.health)) { best = e.path; bestHealth = h; }
    }
    return best;
}

bool HealthCenter::moveToReplaceFolder (const juce::String& path, juce::String& error)
{
    const juce::File src (path);
    if (! src.existsAsFile()) { error = T ("el archivo no existe"); return false; }
    auto dir = juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("Para cambiar");
    dir.createDirectory();
    auto dst = dir.getChildFile (src.getFileName());
    for (int i = 2; dst.exists(); ++i) dst = dir.getChildFile (src.getFileNameWithoutExtension() + " (" + juce::String (i) + ")" + src.getFileExtension());
    if (! src.moveFileTo (dst)) { error = T ("no hay permiso para moverlo"); return false; }
    ctx.library.replacePath (path, dst.getFullPathName());
    if (hooks.replaced) hooks.replaced (path, dst.getFullPathName());
    if (hooks.libraryChanged) hooks.libraryChanged();
    return true;
}

bool HealthCenter::makeVideo720 (const juce::String& path, juce::String& newPath, juce::String& error)
{
    const juce::File src (path);
    const auto exe = ffmpeg::tool ("ffmpeg");
    if (! exe.existsAsFile()) { error = T ("falta FFmpeg"); return false; }
    const auto dst = src.getSiblingFile (src.getFileNameWithoutExtension() + " (720p).mp4");
    juce::ChildProcess p;
    if (! p.start ({ exe.getFullPathName(), "-nostdin", "-v", "error", "-y", "-i", src.getFullPathName(), "-vf", "scale=-2:'min(720,ih)'",
                     "-c:v", "libx264", "-preset", "veryfast", "-crf", "22", "-c:a", "aac", "-b:a", "192k", "-movflags", "+faststart", dst.getFullPathName() },
                   juce::ChildProcess::wantStdErr))
    { error = T ("no se pudo iniciar FFmpeg"); return false; }
    const auto out = p.readAllProcessOutput();
    p.waitForProcessToFinish (-1);
    if (p.getExitCode() != 0 || ! dst.existsAsFile()) { error = out.trim().getLastCharacters (160); dst.deleteFile(); return false; }
    newPath = dst.getFullPathName();
    juce::MessageManager::callAsync ([this, path, np = newPath]
    {
        ctx.library.replacePath (path, np);
        if (hooks.replaced) hooks.replaced (path, np);
        if (hooks.libraryChanged) hooks.libraryChanged();
    });
    return true;
}

bool HealthCenter::exportReport (const juce::File& dest, const juce::StringArray& paths) const
{
    juce::String csv = juce::String::fromUTF8 ("Estado;Título;Artista;Archivo;Minuto;Problema\n");
    auto q = [] (juce::String s) { return "\"" + s.replace ("\"", "\"\"") + "\""; };
    for (const auto& e : ctx.library.allEntries())
    {
        if (! paths.isEmpty() && ! paths.contains (e.path)) continue;
        if (e.health < 1) continue;
        for (const auto& i : health::decode (e.healthInfo).issues)
            csv << q (e.healthOk ? T ("Aceptada") : levelText (e.health)) << ";" << q (e.title) << ";" << q (e.artist) << ";" << q (e.path) << ";"
                << q (health::timeText (i.at)) << ";" << q (i.text) << "\n";
    }
    return dest.replaceWithText (csv, false, false, "\n");
}

void HealthCenter::openRepair (const juce::String& path)
{
    LibEntry e;
    if (! ctx.library.lookupFast (path, e)) return;
    repairWindow = std::make_unique<RepairWindow> (new RepairContent (*this, e), [this] { repairWindow.reset(); });
    repairWindow->toFront (true);
}

void HealthCenter::afterRepair (const juce::StringArray& from, const juce::StringArray& to)
{
    juce::StringArray changedAudio;
    for (int i = 0; i < from.size(); ++i)
    {
        if (from[i] != to[i])
        {
            if (hooks.replaced) hooks.replaced (from[i], to[i]);
        }
        changedAudio.add (to[i]);
    }
    if (hooks.libraryChanged) hooks.libraryChanged();
    // se vuelve a medir: así se ve si de verdad quedó sana
    if (! changedAudio.isEmpty() && ! busy())
        check (changedAudio, changedAudio.size() == 1 ? juce::File (changedAudio[0]).getFileName() : T ("las reparadas"), false);
}

void HealthCenter::repairAll (const juce::StringArray& paths)
{
    struct Job { LibEntry e; repair::Plan p; };
    auto jobs = std::make_shared<std::vector<Job>>();
    int clicks = 0, clip = 0, chan = 0, tagsOnly = 0, noFix = 0;
    for (const auto& path : paths)
    {
        LibEntry e;
        if (! ctx.library.lookupFast (path, e) || e.health < 1 || e.healthOk) continue;
        repair::Record rec;
        if (repair::findRecord (path, rec)) continue;   // ya reparada: no se repara dos veces
        const auto p = repair::plan (health::decode (e.healthInfo), e);
        if (! p.any()) { ++noFix; continue; }
        if (p.declick || p.decrackle) ++clicks;
        if (p.declip) ++clip;
        if (p.invertRight || p.fillSilentChannel) ++chan;
        if (! p.audio()) ++tagsOnly;
        jobs->push_back ({ e, p });
    }
    if (jobs->empty())
    {
        ctx.notify (noFix > 0 ? juce::String (noFix) + T (" canciones con problemas, pero ninguna tiene arreglo aquí (calidad baja, cortes, archivos incompletos…): mira «Usar la otra copia» o «Apartar»")
                              : T ("No hay canciones con arreglo pendiente"));
        return;
    }
    juce::String msg;
    msg << T ("Simulacro (todavía no se ha cambiado nada):\n\n") << (int) jobs->size() << T (" canciones tienen arreglo:\n");
    if (clicks > 0) msg << T ("   • ") << clicks << T (" con chasquidos o crepitado\n");
    if (clip > 0) msg << T ("   • ") << clip << T (" saturadas (mejora leve)\n");
    if (chan > 0) msg << T ("   • ") << chan << T (" con un canal invertido o mudo\n");
    if (tagsOnly > 0) msg << T ("   • ") << tagsOnly << T (" solo con letras dañadas en los datos\n");
    if (noFix > 0) msg << "\n" << noFix << T (" no tienen arreglo y se dejan como están.\n");
    msg << T ("\nCada reparada queda al lado de su original con « (reparada)» en el nombre y se usa en tus listas, cola y platos "
              "con sus puntos y valoración. Los originales se guardan en:\n") << repair::originalsFolder().getFullPathName()
        << T ("\ny puedes volver a cualquiera con «Volver al original».\n\nRecomendado: prueba antes una con «Intentar reparar…» para escuchar A y B.");
    auto* self = this;
    juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, T ("Reparar todas las que se pueda"), msg, T ("Reparar"), T ("Cancelar"), nullptr,
        juce::ModalCallbackFunction::create ([self, jobs] (int r)
        {
            if (r == 0) return;
            auto cancel = std::make_shared<std::atomic<bool>> (false);
            const int task = self->ctx.tasks.begin (T ("Reparar: ") + juce::String ((int) jobs->size()) + T (" canciones"), [cancel] { cancel->store (true); });
            launchBackground ([self, jobs, cancel, task]
            {
                juce::StringArray from, to, failed;
                for (size_t i = 0; i < jobs->size() && ! cancel->load(); ++i)
                {
                    const auto& j = (*jobs)[i];
                    self->ctx.tasks.progress (task, (float) i / (float) jobs->size(), juce::String ((int) i + 1) + "/" + juce::String ((int) jobs->size()) + "  " + juce::File (j.e.path).getFileName());
                    juce::String np, err;
                    if (repair::repairFile (self->ctx.library, j.e, j.p, np, err, nullptr, cancel.get())) { from.add (j.e.path); to.add (np); }
                    else if (! cancel->load()) failed.add (juce::File (j.e.path).getFileName() + ": " + err);
                }
                juce::MessageManager::callAsync ([self, from, to, failed, task, cancel]
                {
                    juce::String res;
                    res << to.size() << T (" reparadas");
                    if (failed.size() > 0) res << T (" · ") << failed.size() << T (" no se pudieron (") << failed[0] << (failed.size() > 1 ? T ("…") : juce::String()) << ")";
                    if (cancel->load()) res << T (" · detenida");
                    self->ctx.tasks.end (task, res, failed.size() > 0);
                    self->ctx.notifyDone (T ("Reparar: ") + res);
                    self->afterRepair (from, to);
                });
            }, 12);
        }));
}

bool HealthCenter::undoRepair (const juce::String& path, juce::String& error)
{
    juce::String restored;
    if (! repair::undo (ctx.library, path, restored, error)) return false;
    afterRepair ({ path }, { restored });
    ctx.notify (T ("De nuevo con el original: ") + juce::File (restored).getFileName());
    return true;
}
} // namespace torna
