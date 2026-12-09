// TornaDJ — pasar un CD a la biblioteca
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "RipWindow.h"
#include "library/WinCd.h"
#include "library/CdSource.h"
#include "Fullscreen.h"
#include "library/CdRip.h"
#include "library/Export.h"
#include "library/Library.h"
#include "net/Identify.h"

namespace torna
{
using namespace cdrip;

class RipWindow::Content : public juce::Component, public juce::ListBoxModel
{
public:
    explicit Content (AppContext& c) : ctx (c)
    {
        auto* st = ctx.props.getUserSettings();
        drive.addItem (T ("Unidad predeterminada"), 1);
        int id = 2;
        for (auto& d : exporter::opticalDrives()) drive.addItem (d, id++);
        drive.setSelectedId (1, juce::dontSendNotification);
        readBtn.setButtonText (T ("Leer el CD")); setAccent (readBtn, colours::loop);
        readBtn.onClick = [this]
        {
            trayOpen = false; ejectBtn.setButtonText (T ("Expulsar"));   // para leer, la bandeja está cerrada
            readDisc();
        };
        ejectBtn.setButtonText (T ("Expulsar"));
        // el mismo botón abre la bandeja y, una vez abierta, la vuelve a cerrar
        ejectBtn.setTooltip (T ("Abre la bandeja del CD; pulsa otra vez para cerrarla"));
        ejectBtn.onClick = [this]
        {
            const auto d = deviceName();
            const bool close = trayOpen;
            trayOpen = ! trayOpen;
            ejectBtn.setButtonText (trayOpen ? T ("Cerrar bandeja") : T ("Expulsar"));
            launchBackground ([d, close]
            {
               #if JUCE_WINDOWS
                if (close) wincd::closeTray (d); else wincd::eject (d);
               #else
                juce::StringArray a { "eject" };
                if (close) a.add ("-t");   // -t: cerrar la bandeja
                if (d.isNotEmpty()) a.add (d);
                juce::ChildProcess p; if (p.start (a)) p.waitForProcessToFinish (8000);
               #endif
            });
        };
        format.addItemList ({ T ("FLAC (sin pérdidas: recomendado)"), T ("MP3 320 kbps (para cualquier aparato)"), T ("OGG Vorbis (calidad 6)") }, 1);
        format.setSelectedItemIndex (st->getIntValue ("ripFormat", 0), juce::dontSendNotification);
        format.onChange = [this] { ctx.props.getUserSettings()->setValue ("ripFormat", format.getSelectedItemIndex()); repaint(); };
        for (auto* e : { &artist, &album, &year })
        {
            e->setColour (juce::TextEditor::backgroundColourId, colours::well);
            e->onTextChange = [this] { syncAlbum(); repaint(); };
        }
        artist.setTextToShowWhenEmpty (T ("Artista"), colours::dim);
        album.setTextToShowWhenEmpty (T ("Álbum"), colours::dim);
        year.setTextToShowWhenEmpty (T ("Año"), colours::dim);
        year.setInputRestrictions (4, "0123456789");
        edition.onChange = [this] { pickEdition (edition.getSelectedItemIndex()); };
        offset.setRange (-3000, 3000, 1);
        offset.setSliderStyle (juce::Slider::IncDecButtons);
        offset.setTextBoxStyle (juce::Slider::TextBoxLeft, false, 60, 24);
        offset.setValue (st->getIntValue ("ripOffset", 0), juce::dontSendNotification);
        offset.onValueChange = [this] { ctx.props.getUserSettings()->setValue ("ripOffset", (int) offset.getValue()); };
        offset.setTooltip (T ("Cada modelo de lector lee el CD unas muestras antes o después. AccurateRip necesita saberlo para confirmar el ripeo: "
                              "búscalo en accuraterip.com/driveoffsets.htm (por ejemplo, muchos lectores LG y ASUS llevan +6, y muchos Lite-On, +6 o +667)."));
        ripBtn.setButtonText (T ("Pasar a mi música")); setAccent (ripBtn, colours::loop);
        ripBtn.onClick = [this] { if (running) cancelRip(); else startRip(); };
        folderBtn.setButtonText (T ("Abrir la carpeta"));
        folderBtn.onClick = [this] { if (lastFolder.isDirectory()) openExternal (lastFolder.getFullPathName()); };
        reportBtn.setButtonText (T ("Ver el informe"));
        reportBtn.onClick = [this] { showReport(); };
        allBtn.setButtonText (T ("Todas / ninguna"));
        allBtn.onClick = [this] { const bool any = std::find (selected.begin(), selected.end(), true) != selected.end(); std::fill (selected.begin(), selected.end(), ! any); list.repaint(); };
        list.setRowHeight (30);
        list.setColour (juce::ListBox::backgroundColourId, colours::well);
        for (auto* x : std::initializer_list<juce::Component*> { &drive, &readBtn, &ejectBtn, &format, &artist, &album, &year, &edition, &offset, &ripBtn, &folderBtn, &reportBtn, &allBtn, &list })
            addAndMakeVisible (x);
        edition.setVisible (false);
        folderBtn.setEnabled (false); reportBtn.setEnabled (false);
       #if JUCE_WINDOWS
        status = wincd::drives().isEmpty() ? T ("No se encontró ninguna unidad de CD/DVD en este equipo.")
                                           : T ("Mete un CD de audio y pulsa «Leer el CD».");
       #else
        status = cdparanoiaProgram().existsAsFile() ? T ("Mete un CD de audio y pulsa «Leer el CD».")
                                                    : T ("Falta cdparanoia, el programa que lee los CD sin errores. Instálalo con:  sudo apt install cdparanoia");
       #endif
        setSize (940, 640);
    }
    ~Content() override { stopFlag->store (true); }

    juce::String deviceName() const { return drive.getSelectedId() > 1 ? drive.getText() : juce::String(); }

    void readDisc()
    {
        if (running) return;
        running = true; status = T ("Leyendo el índice del CD…"); updateButtons(); repaint();
        const auto dev = deviceName();
        juce::Component::SafePointer<Content> safe (this);
        launchBackground ([safe, dev]
        {
            const cdsource::DriveUse driveUse;   // el reproductor de CD espera
            Toc t; juce::String err;
            const bool ok = readToc (dev, t, err);
            std::vector<Album> found; juce::String mbErr;
            if (ok) found = lookup (t, mbErr);
            juce::MessageManager::callAsync ([safe, ok, t, err, found, mbErr]
            {
                if (safe == nullptr) return;
                safe->running = false;
                if (! ok) { safe->status = err; safe->updateButtons(); safe->repaint(); return; }
                safe->discRead (t, found, mbErr);
            });
        }, 8);
    }

    void discRead (const Toc& t, const std::vector<Album>& found, const juce::String& mbErr)
    {
        toc = t; editions = found; results.clear();
        selected.assign ((size_t) toc.tracks(), true);
        edition.clear (juce::dontSendNotification);
        for (auto& a : editions)
            edition.addItem (a.artist + " — " + a.title + (a.year.isNotEmpty() ? " (" + a.year + ")" : juce::String())
                             + (a.country.isNotEmpty() ? " · " + a.country : juce::String()) + (a.label.isNotEmpty() ? " · " + a.label : juce::String()),
                             edition.getNumItems() + 1);
        edition.setVisible (editions.size() > 1);
        if (! editions.empty()) { edition.setSelectedItemIndex (0, juce::dontSendNotification); pickEdition (0); }
        else
        {
            current = {};
            for (int i = 0; i < toc.tracks(); ++i) { current.tracks.add ({}); current.trackArtists.add ({}); }
            artist.setText ({}, false); album.setText ({}, false); year.setText ({}, false);
        }
        const auto mins = toc.leadout / 75 / 60, secs = (toc.leadout / 75) % 60;
        status = juce::String (toc.tracks()) + T (" pistas · ") + juce::String (mins) + ":" + juce::String (secs).paddedLeft ('0', 2) + T (" · ")
                 + (editions.empty() ? (mbErr.isNotEmpty() ? T ("No se pudo consultar MusicBrainz: ") + mbErr + T (" Escribe los datos a mano o vuelve a leer el CD en un rato.")
                                                           : T ("MusicBrainz no conoce este disco: escribe el artista, el álbum y los títulos (doble clic en una pista)."))
                                     : editions.size() > 1 ? T ("MusicBrainz conoce ") + juce::String ((int) editions.size()) + T (" ediciones: elige la tuya arriba.")
                                                           : T ("Identificado en MusicBrainz. Revisa los datos y pulsa «Pasar a mi música»."));
        list.updateContent(); updateButtons(); repaint();
    }

    void pickEdition (int i)
    {
        if (i < 0 || i >= (int) editions.size()) return;
        current = editions[(size_t) i];
        artist.setText (current.artist, false); album.setText (current.title, false); year.setText (current.year, false);
        list.updateContent(); list.repaint();
    }

    void syncAlbum()
    {
        const auto old = current.artist;
        current.artist = artist.getText().trim(); current.title = album.getText().trim(); current.year = year.getText().trim();
        for (auto& ta : current.trackArtists) if (ta.isEmpty() || ta == old) ta = current.artist;
    }

    void startRip()
    {
        if (! toc.valid()) { readDisc(); return; }
        syncAlbum();
        Options o;
        o.device = deviceName();
        o.format = (Format) format.getSelectedItemIndex();
        o.driveOffset = (int) offset.getValue();
        o.musicRoot = juce::File::getSpecialLocation (juce::File::userMusicDirectory);
        for (int i = 0; i < toc.tracks(); ++i) if (selected[(size_t) i]) o.tracks.push_back (i);
        if (o.tracks.empty()) { status = T ("Marca al menos una pista."); repaint(); return; }
        running = true; results.clear(); trackProgress.assign ((size_t) toc.tracks(), -1.0f);
        stopFlag = std::make_shared<std::atomic<bool>> (false);
        auto stop = stopFlag;
        const int task = ctx.tasks.begin (T ("CD: ") + (current.title.isNotEmpty() ? current.title : T ("disco sin título")), [stop] { stop->store (true); });
        auto* tasks = &ctx.tasks;
       #if JUCE_WINDOWS
        status = T ("Leyendo el CD (si un trozo falla se reintenta; un CD tarda entre 5 y 15 minutos)…");
       #else
        status = T ("Leyendo el CD con cdparanoia (lee cada trozo varias veces hasta estar seguro: un CD tarda entre 5 y 20 minutos)…");
       #endif
        updateButtons(); repaint();
        juce::Component::SafePointer<Content> safe (this);
        const auto t = toc; const auto a = current;
        launchBackground ([safe, t, a, o, stop, task, tasks]
        {
            const cdsource::DriveUse driveUse;
            auto res = rip (t, a, o,
                            [safe, task, tasks] (int track, float frac, const juce::String& title)
                            {
                                tasks->progress (task, frac, title);
                                juce::MessageManager::callAsync ([safe, track, frac, title]
                                {
                                    if (safe == nullptr) return;
                                    safe->overall = frac;
                                    if (track >= 0 && track < (int) safe->trackProgress.size()) safe->trackProgress[(size_t) track] = frac;
                                    safe->nowTitle = title;
                                    safe->list.repaint(); safe->repaint();
                                });
                            },
                            [stop] { return stop->load(); });
            bool arAvail = false;
            for (auto& r : res) arAvail = arAvail || r.ar.inDatabase;
            juce::File folder;
            for (auto& r : res) if (r.ok) { folder = r.file.getParentDirectory(); break; }
            if (folder.isDirectory())
            {
                folder.getChildFile (juce::String::fromUTF8 ("informe del CD.txt")).replaceWithText (report (t, a, res, arAvail));
                juce::String err;
                if (a.releaseId.isNotEmpty() && ! folder.getChildFile ("cover.jpg").existsAsFile()) identify::downloadCover (a.releaseId, folder.getChildFile ("cover.jpg"), err);
            }
            int bad = 0, ok = 0;
            for (auto& r : res) { ok += r.ok ? 1 : 0; bad += r.level() == 2 ? 1 : 0; }
            tasks->end (task, juce::String (ok) + "/" + juce::String ((int) o.tracks.size()) + (bad ? T (" · ") + juce::String (bad) + T (" con fallos") : juce::String()), ok == 0);
            juce::MessageManager::callAsync ([safe, res, folder, t, a, arAvail, stop]
            {
                if (safe == nullptr) return;
                safe->ripDone (res, folder, arAvail, stop->load());
            });
        }, 6);
    }

    void cancelRip() { stopFlag->store (true); status = T ("Parando al terminar el trozo que está leyendo…"); repaint(); }

    void ripDone (const std::vector<TrackResult>& res, const juce::File& folder, bool arAvail, bool cancelled)
    {
        running = false; results = res; lastFolder = folder; arAvailable = arAvail;
        juce::Array<juce::File> files;
        int perfect = 0, clean = 0, bad = 0;
        for (auto& r : results)
        {
            if (r.ok) files.add (r.file);
            (r.level() == 0 ? perfect : r.level() == 1 ? clean : bad)++;
        }
        if (! files.isEmpty())
        {
            ctx.library.analyzeSoon (files, [] (LibEntry) {});
            if (ctx.addLibraryFolder) ctx.addLibraryFolder (juce::File::getSpecialLocation (juce::File::userMusicDirectory));
        }
        status = (cancelled ? T ("Parado. ") : juce::String()) + juce::String (files.size()) + T (" canciones guardadas · ") + juce::String (perfect) + T (" perfectas (AccurateRip) · ")
                 + juce::String (clean) + T (" sin errores · ") + juce::String (bad) + T (" con fallos")
                 + (bad ? T (". Limpia el CD y vuelve a pasar solo las marcadas en rojo.") : juce::String())
                 + (arAvail && perfect == 0 && clean > 0 ? T (". Ninguna coincide con AccurateRip: revisa el desplazamiento del lector.") : juce::String());
        // deja marcadas solo las que fallaron, por si quieres repetirlas
        if (bad > 0) { std::fill (selected.begin(), selected.end(), false); for (auto& r : results) if (r.level() == 2) selected[(size_t) (r.number - toc.first)] = true; }
        ctx.notify (T ("CD guardado en tu música: ") + juce::String (files.size()) + T (" canciones") + (bad ? T (" (") + juce::String (bad) + T (" con fallos)") : juce::String()));
        updateButtons(); list.repaint(); repaint();
    }

    void showReport()
    {
        auto f = lastFolder.getChildFile (juce::String::fromUTF8 ("informe del CD.txt"));
        if (f.existsAsFile()) openExternal (f.getFullPathName());
    }

    void updateButtons()
    {
        readBtn.setEnabled (! running);
        ripBtn.setButtonText (running && toc.valid() && ! trackProgress.empty() ? T ("Parar") : T ("Pasar a mi música"));
        ripBtn.setEnabled (toc.valid() && (! running || ! trackProgress.empty()));
        folderBtn.setEnabled (lastFolder.isDirectory());
        reportBtn.setEnabled (lastFolder.getChildFile (juce::String::fromUTF8 ("informe del CD.txt")).existsAsFile());
        for (auto* e : { &artist, &album, &year }) e->setReadOnly (running);
    }

    // ---- lista de pistas ----
    int getNumRows() override { return toc.tracks(); }
    const TrackResult* resultFor (int row) const
    {
        for (auto& r : results) if (r.number == toc.first + row) return &r;
        return nullptr;
    }
    void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool sel) override
    {
        if (row < 0 || row >= toc.tracks()) return;
        g.fillAll (sel ? colours::panel2 : (row % 2 ? colours::well : colours::well.brighter (0.03f)));
        const auto* r = resultFor (row);
        if (row < (int) trackProgress.size() && trackProgress[(size_t) row] >= 0 && r == nullptr && running)
        {
            g.setColour (colours::loop.withAlpha (0.18f));
            g.fillRect (0, 0, (int) (w * juce::jlimit (0.0f, 1.0f, trackProgress[(size_t) row] * (float) selectedCount() - (float) indexInSelection (row))), h);
        }
        g.setFont (uiFont (14.0f, true));
        g.setColour (selected[(size_t) row] ? colours::loop : colours::dim);
        g.drawText (selected[(size_t) row] ? T ("☑") : T ("☐"), 6, 0, 24, h, juce::Justification::centred);
        g.setColour (colours::dim); g.setFont (uiFont (12.0f));
        g.drawText (juce::String (toc.first + row).paddedLeft ('0', 2), 32, 0, 26, h, juce::Justification::centredLeft);
        const auto title = current.tracks[row];
        g.setColour (title.isEmpty() ? colours::dim : colours::text); g.setFont (uiFont (13.0f));
        const int textW = r != nullptr ? w / 2 - 70 : w - 140;
        g.drawText (title.isEmpty() ? T ("Pista ") + juce::String (toc.first + row) + T ("  (doble clic para escribir el título)") : title, 62, 0, textW, h, juce::Justification::centredLeft, true);
        if (current.trackArtists[row].isNotEmpty() && current.trackArtists[row] != current.artist)
        {
            g.setColour (colours::dim); g.setFont (uiFont (11.0f));
            g.drawText (current.trackArtists[row], 62 + textW - 160, 0, 156, h, juce::Justification::centredRight, true);
        }
        const auto secs = (int) toc.seconds (row);
        g.setColour (colours::dim); g.setFont (uiFont (12.0f));
        if (r == nullptr)
            g.drawText (juce::String (secs / 60) + ":" + juce::String (secs % 60).paddedLeft ('0', 2), w - 70, 0, 60, h, juce::Justification::centredRight);
        else
        {
            const int l = r->level();
            g.setColour (l == 0 ? colours::loop : l == 1 ? colours::cue : colours::rec);
            g.setFont (uiFont (11.5f, l == 2));
            g.drawText ((l == 0 ? T ("✔ ") : l == 1 ? T ("● ") : T ("✖ ")) + r->verdict(), w / 2 - 4, 0, w / 2 - 2, h, juce::Justification::centredLeft, true);
        }
    }
    int selectedCount() const { return (int) std::count (selected.begin(), selected.end(), true); }
    int indexInSelection (int row) const { int k = 0; for (int i = 0; i < row; ++i) k += selected[(size_t) i] ? 1 : 0; return k; }
    juce::String getTooltipForRow (int row) override { if (auto* r = resultFor (row)) return r->verdict() + "\n" + r->file.getFullPathName(); return {}; }
    void listBoxItemClicked (int row, const juce::MouseEvent& e) override
    {
        if (running || row < 0 || row >= (int) selected.size()) return;
        if (e.x < 32) { selected[(size_t) row] = ! selected[(size_t) row]; list.repaintRow (row); }
    }
    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override
    {
        if (running || row < 0 || row >= toc.tracks()) return;
        auto* aw = new juce::AlertWindow (T ("Pista ") + juce::String (toc.first + row), T ("Título y artista de esta pista:"), juce::MessageBoxIconType::NoIcon);
        aw->addTextEditor ("t", current.tracks[row], T ("Título"));
        aw->addTextEditor ("a", current.trackArtists[row].isNotEmpty() ? current.trackArtists[row] : current.artist, T ("Artista"));
        aw->addButton (T ("Aceptar"), 1, juce::KeyPress (juce::KeyPress::returnKey));
        aw->addButton (T ("Cancelar"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
        juce::Component::SafePointer<Content> safe (this);
        aw->enterModalState (true, juce::ModalCallbackFunction::create ([safe, aw, row] (int r)
        {
            if (safe == nullptr || r != 1) return;
            safe->current.tracks.set (row, aw->getTextEditorContents ("t").trim());
            safe->current.trackArtists.set (row, aw->getTextEditorContents ("a").trim());
            safe->list.repaintRow (row);
        }), true);
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        g.setColour (colours::dim); g.setFont (uiFont (12.0f));
        g.drawText (T ("Desplazamiento del lector:"), offsetLabel, juce::Justification::centredRight);
        g.setColour (colours::text); g.setFont (uiFont (12.5f));
        g.drawFittedText (status, statusArea, juce::Justification::topLeft, 3);
        if (running && ! trackProgress.empty())
        {
            auto b = progressArea.toFloat();
            g.setColour (colours::well); g.fillRoundedRectangle (b, 4.0f);
            g.setColour (colours::loop); g.fillRoundedRectangle (b.withWidth (b.getWidth() * juce::jlimit (0.0f, 1.0f, overall)), 4.0f);
            g.setColour (colours::text); g.setFont (uiFont (12.0f, true));
            g.drawText (juce::String ((int) (overall * 100)) + " %  ·  " + nowTitle, progressArea, juce::Justification::centred, true);
        }
        else if (toc.valid())
        {
            Album a = current; a.artist = artist.getText().trim(); a.title = album.getText().trim(); a.year = year.getText().trim();
            const auto dest = destinationFor (juce::File::getSpecialLocation (juce::File::userMusicDirectory), a, 0, (Format) format.getSelectedItemIndex());
            g.setColour (colours::dim); g.setFont (uiFont (11.5f));
            g.drawText (T ("Se guardan en: ") + dest.getParentDirectory().getFullPathName() + T ("  (con etiquetas, carátula e informe)"), progressArea, juce::Justification::centredLeft, true);
        }
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (12);
        auto top = r.removeFromTop (28);
        drive.setBounds (top.removeFromLeft (200)); top.removeFromLeft (8);
        readBtn.setBounds (top.removeFromLeft (120)); top.removeFromLeft (8);
        ejectBtn.setBounds (top.removeFromLeft (120)); top.removeFromLeft (16);
        format.setBounds (top.removeFromRight (290));
        r.removeFromTop (8);
        auto row2 = r.removeFromTop (28);
        year.setBounds (row2.removeFromRight (70)); row2.removeFromRight (8);
        artist.setBounds (row2.removeFromLeft (row2.getWidth() / 2 - 4)); row2.removeFromLeft (8);
        album.setBounds (row2);
        r.removeFromTop (6);
        if (edition.isVisible()) { edition.setBounds (r.removeFromTop (26)); r.removeFromTop (6); }
        statusArea = r.removeFromTop (40);
        auto bottom = r.removeFromBottom (32);
        ripBtn.setBounds (bottom.removeFromRight (190)); bottom.removeFromRight (8);
        reportBtn.setBounds (bottom.removeFromRight (130)); bottom.removeFromRight (8);
        folderBtn.setBounds (bottom.removeFromRight (140));
        allBtn.setBounds (bottom.removeFromLeft (130)); bottom.removeFromLeft (8);
        offsetLabel = bottom.removeFromLeft (180).withTrimmedRight (8);
        offset.setBounds (bottom.removeFromLeft (120));
        r.removeFromBottom (8);
        progressArea = r.removeFromBottom (24);
        r.removeFromBottom (6);
        list.setBounds (r);
    }

    AppContext& ctx;
    juce::ComboBox drive, format, edition;
    juce::TextButton readBtn, ejectBtn, ripBtn, folderBtn, reportBtn, allBtn;
    bool trayOpen = false;   // lo que hizo el último clic en Expulsar
    juce::TextEditor artist, album, year;
    juce::Slider offset;
    juce::ListBox list { "pistas", this };
    Toc toc;
    std::vector<Album> editions;
    Album current;
    std::vector<bool> selected;
    std::vector<float> trackProgress;
    std::vector<TrackResult> results;
    juce::File lastFolder;
    juce::String status, nowTitle;
    juce::Rectangle<int> statusArea, progressArea, offsetLabel;
    float overall = 0;
    bool running = false, arAvailable = false;
    std::shared_ptr<std::atomic<bool>> stopFlag = std::make_shared<std::atomic<bool>> (false);
};

RipWindow::RipWindow (AppContext& c)
    : juce::DocumentWindow (T ("TornaDJ · Pasar un CD a mi música"), colours::panel, juce::DocumentWindow::allButtons)
{
    setUsingNativeTitleBar (true);
    content = new Content (c);
    setContentOwned (content, true);
    setResizable (true, false);
    centreWithSize (getWidth(), getHeight()); setupToolWindow (*this);
}
RipWindow::~RipWindow() = default;
void RipWindow::closeButtonPressed()
{
    setVisible (false);   // si está ripeando, sigue (se ve en las tareas en segundo plano)
}
void RipWindow::readDisc() { if (content != nullptr) content->readDisc(); }
void RipWindow::startRip() { if (content != nullptr) { content->artist.setText ("Los Prueba"); content->album.setText (juce::String::fromUTF8 ("Prueba de ripeo")); content->startRip(); } }
} // namespace torna
