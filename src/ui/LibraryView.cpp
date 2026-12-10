#include "LibraryView.h"
#include "library/Trash.h"
#include "SettingsWindow.h"
#include "library/EqCurves.h"
#include "library/CdSource.h"
#include "engine/Lyrics.h"
#include "Fullscreen.h"
#include "../library/Health.h"
#include "engine/Analyzer.h"
#include "IdentifyPanel.h"
#include "engine/StemSeparator.h"
#include "engine/StemExport.h"
#include "engine/TagReader.h"
#include "engine/FFmpeg.h"
#include "video/Cover.h"
#include "engine/Components.h"
#include "library/Export.h"
#include "library/FileNames.h"

namespace torna
{
// Historial por años y meses: clic en un año o un mes muestra todo lo que sonó en ese tiempo
class PeriodItem : public juce::TreeViewItem
{
public:
    PeriodItem (LibraryView& v, int y, int m, const juce::String& l) : view (v), year (y), month (m), label (l) {}
    bool mightContainSubItems() override { return true; }
    juce::String getUniqueName() const override { return "period:" + juce::String (year) + "-" + juce::String (month); }
    void paintItem (juce::Graphics& g, int w, int h) override
    {
        if (isSelected()) { g.setColour (colours::panel2); g.fillRect (0, 0, w, h); }
        g.setColour (colours::text.withAlpha (0.9f));
        g.setFont (uiFont (12.5f, month < 0));
        g.drawText (label, 6, 0, w - 8, h, juce::Justification::centredLeft, true);
    }
    void itemSelectionChanged (bool sel) override { if (sel) view.showHistoryPeriod (year, month); }
    void itemOpennessChanged (bool) override { view.noteOpenness (*this); }
private:
    LibraryView& view;
    int year, month;
    juce::String label;
};

// ------------------------------------------------------------------------------------------------
class LibraryView::FolderItem : public juce::TreeViewItem
{
public:
    FolderItem (LibraryView& v, const juce::File& f, bool isRoot) : view (v), folder (f), root (isRoot) {}
    bool mightContainSubItems() override
    {
        if (! checked)
        {
            checked = true;
            hasSubs = false;
            for (const auto& e : juce::RangedDirectoryIterator (folder, false, "*", juce::File::findDirectories))
                if (! e.getFile().isHidden() && ! view.ctx.library.isIgnoredFolder (e.getFile().getFullPathName())) { hasSubs = true; break; }
        }
        return hasSubs;
    }
    juce::String getUniqueName() const override { return folder.getFullPathName(); }
    void itemOpennessChanged (bool open) override
    {
        view.noteOpenness (*this);
        if (! open || getNumSubItems() > 0) return;
        juce::Array<juce::File> subs;
        for (const auto& e : juce::RangedDirectoryIterator (folder, false, "*", juce::File::findDirectories))
            if (! e.getFile().isHidden() && ! view.ctx.library.isIgnoredFolder (e.getFile().getFullPathName())) subs.add (e.getFile());   // las quitadas no se ven
        subs.sort();
        for (const auto& s : subs) addSubItem (new FolderItem (view, s, false));
    }
    void paintItem (juce::Graphics& g, int w, int h) override
    {
        if (isSelected()) { g.setColour (colours::panel2); g.fillRect (0, 0, w, h); }
        // icono de carpeta
        juce::Path p;
        const float y = h * 0.5f - 6;
        p.addRoundedRectangle (2.0f, y + 2, 16.0f, 11.0f, 2.0f);
        p.addRoundedRectangle (2.0f, y, 7.0f, 4.0f, 1.5f);
        g.setColour (root ? colours::deckA.withAlpha (0.85f) : colours::dim);
        g.fillPath (p);
        g.setColour (isSelected() ? colours::text : colours::text.withAlpha (0.85f));
        g.setFont (uiFont (13.0f, root));
        g.drawText (root ? folder.getFileName() + "  " : folder.getFileName(), 24, 0, w - 26, h, juce::Justification::centredLeft, true);
    }
    void itemSelectionChanged (bool selected) override { if (selected) { view.source = Source::Folder; view.showFolder (folder); } }
    void itemClicked (const juce::MouseEvent& e) override { if (e.mods.isPopupMenu()) view.folderMenu (folder, root); }
    juce::var getDragSourceDescription() override { return "folder:" + folder.getFullPathName(); }
    juce::File folder;
private:
    LibraryView& view;
    bool root, checked = false, hasSubs = false;
};

/** VISTAS de la biblioteca: recién añadidas, más sonadas, compatibles y por género. */
class ViewItem : public juce::TreeViewItem
{
public:
    ViewItem (LibraryView& v, int k, const juce::String& g, const juce::String& l, const juce::String& ic)
        : view (v), kind (k), genre (g), label (l), icon (ic) {}
    bool mightContainSubItems() override { return getNumSubItems() > 0; }
    bool canBeSelected() const override { return kind >= 0; }
    // «Por género (N)»: sin el número, para que se recuerde abierta o cerrada aunque cambie la cantidad
    juce::String getUniqueName() const override { return kind < 0 ? juce::String ("view:generos") : "view:" + juce::String (kind) + ":" + genre; }
    void itemOpennessChanged (bool) override { view.noteOpenness (*this); }
    void paintItem (juce::Graphics& g, int w, int h) override
    {
        if (isSelected()) { g.setColour (colours::panel2); g.fillRect (0, 0, w, h); }
        g.setColour (colours::deckB.withAlpha (0.9f));
        g.setFont (uiFont (12.5f, true));
        g.drawText (icon, 2, 0, 18, h, juce::Justification::centred);
        g.setColour (colours::text.withAlpha (0.92f));
        g.setFont (uiFont (13.0f));
        g.drawText (label, 24, 0, w - 26, h, juce::Justification::centredLeft, true);
    }
    void itemSelectionChanged (bool sel) override { if (sel && kind >= 0) view.showView (kind, genre); }
private:
    LibraryView& view;
    int kind;
    juce::String genre, label, icon;
};

class RootItem : public juce::TreeViewItem
{
public:
    bool mightContainSubItems() override { return true; }
    bool canBeSelected() const override { return false; }
};

class LibraryView::SectionItem : public juce::TreeViewItem
{
public:
    SectionItem (LibraryView& v, const juce::String& t, int k) : view (v), title (t), kind (k) {}
    bool mightContainSubItems() override { return true; }
    void itemOpennessChanged (bool) override { view.noteOpenness (*this); }
    bool canBeSelected() const override { return false; }
    int getItemHeight() const override { return 26; }
    void paintItem (juce::Graphics& g, int w, int h) override
    {
        g.setColour (colours::dim);
        g.setFont (uiFont (11.0f, true));
        g.drawText (title, 2, 0, w - 4, h, juce::Justification::centredLeft);
    }
    void itemClicked (const juce::MouseEvent& e) override
    {
        if (! e.mods.isPopupMenu()) return;
        juce::PopupMenu m;
        if (kind == 0) m.addItem (T ("Añadir carpeta…"), [this] { view.addFolder.triggerClick(); });
        if (kind == 0) m.addItem (T ("Importar de Rekordbox, VirtualDJ o Mixxx…"), [this] { if (view.ctx.openImport) view.ctx.openImport(); });
        if (kind == 4) { view.cdMenu(); return; }
        if (kind == 1)
        {
            m.addItem (T ("Nueva lista…"), [this] { view.newPlaylistDialog(); });
            m.addItem (T ("Nueva lista inteligente…"), [this] { view.smartListDialog(); });
        }
        if (m.getNumItems() > 0) m.showMenuAsync ({});
    }
    juce::String getUniqueName() const override { return "section" + juce::String (kind); }
private:
    LibraryView& view;
    juce::String title;
    int kind;
};

class LibraryView::LibraryItem : public juce::TreeViewItem
{
public:
    LibraryItem (LibraryView& v, int k) : view (v), kind (k) {}
    bool mightContainSubItems() override { return false; }
    juce::String getUniqueName() const override { return "lib" + juce::String (kind); }
    void paintItem (juce::Graphics& g, int w, int h) override
    {
        if (isSelected()) { g.setColour (colours::panel2); g.fillRect (0, 0, w, h); }
        g.setColour (kind == 0 ? colours::deckA : colours::deckB);
        g.setFont (uiFont (13.0f, true));
        g.drawText (kind == 0 ? T ("◉") : T ("♥"), 2, 0, 18, h, juce::Justification::centred);
        g.setColour (colours::text);
        g.setFont (uiFont (13.0f, kind == 0));
        g.drawText (kind == 0 ? T ("Toda la biblioteca") : T ("Canciones favoritas"), 24, 0, w - 26, h, juce::Justification::centredLeft, true);
    }
    void itemSelectionChanged (bool sel) override { if (sel) { if (kind == 0) view.showAllLibrary(); else view.showFavourites(); } }
    void itemClicked (const juce::MouseEvent& e) override
    {
        if (! e.mods.isPopupMenu()) return;
        const auto paths = kind == 0 ? juce::StringArray() : view.ctx.library.favouritePaths();
        juce::PopupMenu m;
        if (kind == 1)
        {
            m.addItem (T ("Automix con las favoritas"), [this, paths] { if (view.onAutomixPaths) view.onAutomixPaths (paths, true); });
            m.addItem (T ("Crear una lista con las favoritas"), [this, paths] { view.newPlaylistDialog (paths); });
            m.addSubMenu (T ("Exportar a USB o grabar CD"), view.exportMenu (T ("Favoritas"), paths));
        }
        m.addItem (T ("Buscar canciones nuevas y desaparecidas"), [this] { view.syncNow (true); });
        m.addItem (T ("Buscar duplicados…"), [this] { view.showDuplicates(); });
        m.showMenuAsync ({});
    }
    juce::var getDragSourceDescription() override { return kind == 1 ? juce::var ("tracks:" + view.ctx.library.favouritePaths().joinIntoString ("\n")) : juce::var(); }
private:
    LibraryView& view;
    int kind;
};

/** El CD que está en la unidad (solo aparece mientras hay un disco). */
class LibraryView::CdItem : public juce::TreeViewItem
{
public:
    CdItem (LibraryView& v, const juce::String& t) : view (v), text (t) {}
    bool mightContainSubItems() override { return false; }
    juce::String getUniqueName() const override { return "cd"; }
    void paintItem (juce::Graphics& g, int w, int h) override
    {
        if (isSelected()) { g.setColour (colours::panel2); g.fillRect (0, 0, w, h); }
        g.setColour (colours::loop);
        g.setFont (uiFont (13.0f, true));
        g.drawText (T ("◎"), 2, 0, 18, h, juce::Justification::centred);
        g.setColour (colours::text);
        g.setFont (uiFont (13.0f, true));
        g.drawText (text, 24, 0, w - 26, h, juce::Justification::centredLeft, true);
    }
    void itemSelectionChanged (bool sel) override { if (sel) view.showCd(); }
    void itemClicked (const juce::MouseEvent& e) override { if (e.mods.isPopupMenu()) view.cdMenu(); }
private:
    LibraryView& view;
    juce::String text;
};

class LibraryView::PlaylistItem : public juce::TreeViewItem
{
public:
    PlaylistItem (LibraryView& v, const juce::String& n, bool s) : view (v), name (n), smart (s) {}
    bool mightContainSubItems() override { return false; }
    juce::String getUniqueName() const override { return "list:" + name; }
    void paintItem (juce::Graphics& g, int w, int h) override
    {
        if (isSelected()) { g.setColour (colours::panel2); g.fillRect (0, 0, w, h); }
        g.setColour (smart ? colours::cue : colours::loop);
        g.setFont (uiFont (12.0f, true));
        g.drawText (smart ? T ("⚡") : T ("♫"), 2, 0, 18, h, juce::Justification::centred);
        g.setColour (colours::text);
        g.setFont (uiFont (13.0f));
        g.drawText (name, 24, 0, w - 26, h, juce::Justification::centredLeft, true);
    }
    void itemSelectionChanged (bool sel) override { if (sel) view.showPlaylist (name); }
    void itemClicked (const juce::MouseEvent& e) override { if (e.mods.isPopupMenu()) view.playlistMenu (name); }
    juce::var getDragSourceDescription() override { return "list:" + name; }
    bool isInterestedInDragSource (const juce::DragAndDropTarget::SourceDetails& d) override
    {
        return ! smart && d.description.toString().startsWith ("tracks:");
    }
    void itemDropped (const juce::DragAndDropTarget::SourceDetails& d, int) override
    {
        const auto paths = juce::StringArray::fromLines (d.description.toString().fromFirstOccurrenceOf ("tracks:", false, false));
        view.ctx.library.addToPlaylist (name, paths);
        view.ctx.notify (juce::String (paths.size()) + T (" canción(es) añadida(s) a «") + name + T ("»"));
        if (view.source == Source::Playlist && view.currentList == name) view.showPlaylist (name);
    }
private:
    LibraryView& view;
    juce::String name;
    bool smart;
};

class LibraryView::SessionItem : public juce::TreeViewItem
{
public:
    SessionItem (LibraryView& v, int i, const juce::String& l) : view (v), index (i), label (l) {}
    bool mightContainSubItems() override { return false; }
    juce::String getUniqueName() const override { return "hist:" + juce::String (index); }
    void paintItem (juce::Graphics& g, int w, int h) override
    {
        if (isSelected()) { g.setColour (colours::panel2); g.fillRect (0, 0, w, h); }
        g.setColour (colours::text.withAlpha (0.85f));
        g.setFont (uiFont (12.5f));
        g.drawText (label, 6, 0, w - 8, h, juce::Justification::centredLeft, true);
    }
    void itemSelectionChanged (bool sel) override { if (sel) view.showHistory (index); }
    void itemClicked (const juce::MouseEvent& e) override { if (e.mods.isPopupMenu()) view.sessionMenu (index); }
private:
    LibraryView& view;
    int index;
    juce::String label;
};

// ------------------------------------------------------------------------------------------------
class LibraryView::LoadButtons : public juce::Component
{
public:
    explicit LoadButtons (LibraryView& v) : view (v)
    {
        for (int d = 0; d < kNumDecks; ++d)
        {
            auto& b = btn[(size_t) d];
            b.setButtonText (deckLetter (d));
            b.getProperties().set ("bold", true);
            b.getProperties().set ("fontSize", 11);
            b.setWantsKeyboardFocus (false);
            b.setTooltip (T ("Cargar en el plato ") + juce::String (deckLetter (d)));
            b.onClick = [this, d]
            {
                if (const auto* e = view.entryForRow (row)) view.ctx.loadFile (d, juce::File (e->path));
            };
            addAndMakeVisible (b);
        }
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced (2, 3);
        const int n = view.ctx.fourDecks ? 4 : 2;
        const int w = r.getWidth() / n;
        for (int d = 0; d < kNumDecks; ++d)
        {
            btn[(size_t) d].setVisible (d < n);
            if (d < n) btn[(size_t) d].setBounds ((d == n - 1 ? r : r.removeFromLeft (w)).reduced (n == 4 ? 1 : 2, 0));
        }
    }
    int row = -1;
private:
    LibraryView& view;
    std::array<juce::TextButton, kNumDecks> btn;
};

// ------------------------------------------------------------------------------------------------
LibraryView::LibraryView (AppContext& c) : ctx (c)
{
    tree.setRootItemVisible (false);
    tree.setDefaultOpenness (false);
    tree.setIndentSize (14);
    tree.setColour (juce::TreeView::linesColourId, colours::line);
    addAndMakeVisible (tree);

    for (auto* b : { &addFolder, &removeFolder, &analyze }) { b->setWantsKeyboardFocus (false); addAndMakeVisible (*b); }
    addFolder.onClick = [this]
    {
        chooser = std::make_unique<juce::FileChooser> (T ("Elige una carpeta con música"),
                                                       juce::File::getSpecialLocation (juce::File::userMusicDirectory));
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                              [this] (const juce::FileChooser& fc) { if (fc.getResult().isDirectory()) addFavourite (fc.getResult()); });
    };
    removeFolder.setTooltip (T ("Quitar la carpeta seleccionada de la lista (no borra nada del disco)"));
    removeFolder.onClick = [this]
    {
        if (auto* item = dynamic_cast<FolderItem*> (tree.getSelectedItem (0)))
        {
            favourites.removeString (item->folder.getFullPathName());
            saveFavourites();
            rebuildTree();
        }
    };
    analyze.setTooltip (T ("Calcula BPM, tonalidad y nivel de todas las canciones de la lista (en segundo plano)"));
    analyze.onClick = [this] { if (ctx.library.isAnalyzing()) ctx.library.cancelAnalysis(); else startAnalysis(); };

    tools.setWantsKeyboardFocus (false);
    tools.setTooltip (T ("Canciones nuevas y desaparecidas, duplicados, nombres con caracteres raros, copias de seguridad…"));
    tools.onClick = [this] { toolsMenu(); };
    addAndMakeVisible (tools);

    recursive.setToggleState (ctx.props.getUserSettings()->getBoolValue ("recursive", false), juce::dontSendNotification);
    recursive.onClick = [this]
    {
        ctx.props.getUserSettings()->setValue ("recursive", recursive.getToggleState());
        if (currentFolder.isDirectory()) showFolder (currentFolder);
    };
    addAndMakeVisible (recursive);

    search.setTextToShowWhenEmpty (T ("Buscar por título o artista…"), colours::dim);
    search.setFont (uiFont (14.0f));
    search.setIndents (8, 6);
    search.onTextChange = [this] { applyFilter(); };
    search.onEscapeKey = [this] { search.clearSearch(); table.grabKeyboardFocus(); };
    search.onReturnKey = [this] { table.grabKeyboardFocus(); if (! visible.empty()) table.selectRow (0); };
    addAndMakeVisible (search);

    status.setColour (juce::Label::textColourId, colours::dim);
    status.setFont (uiFont (12.5f));
    status.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (status);

    auto& h = table.getHeader();
    h.addColumn ("Cargar", 1, 70, 70, 70, juce::TableHeaderComponent::notSortable | juce::TableHeaderComponent::notResizable);
    h.addColumn (T ("Título"), 2, 320, 80, 2000);
    h.addColumn ("Artista", 3, 220, 60, 2000);
    h.addColumn ("BPM", 4, 70, 50, 120);
    h.addColumn ("Tono", 5, 80, 50, 120);
    h.addColumn (T ("Duración"), 6, 80, 60, 120);
    h.addColumn (T ("Álbum"), 7, 160, 60, 1000);
    h.addColumn (T ("Género"), 8, 110, 50, 400);
    h.addColumn (T ("Año"), 9, 55, 40, 90);
    h.addColumn (T ("Valoración"), 10, 86, 86, 86, juce::TableHeaderComponent::defaultFlags & ~juce::TableHeaderComponent::resizable);
    h.addColumn (T ("♥"), 11, 30, 30, 30, juce::TableHeaderComponent::defaultFlags & ~juce::TableHeaderComponent::resizable);
    h.addColumn (T ("Añadida"), 12, 90, 70, 140);
    h.addColumn (T ("Veces"), 13, 54, 40, 80);
    h.addColumn (T ("Energía"), 14, 64, 50, 90);
    h.addColumn (T ("Salud"), 15, 74, 50, 110);
    h.addColumn (T ("Licencia"), 16, 96, 50, 160);
    h.setColumnVisible (12, false);
    h.setColumnVisible (16, false);   // aparece sola la primera vez que hay música con licencia libre
    h.setStretchToFitActive (true);
    table.setRowHeight (26);
    table.onZoom = [this] (int step) { changeTextSize (step); };
    textScale = (float) juce::jlimit (0.85, 1.75, ctx.props.getUserSettings()->getDoubleValue ("libTextScale", 1.0));
    applyTextScale();
    table.setMultipleSelectionEnabled (true);
    table.setColour (juce::ListBox::backgroundColourId, colours::panel);
    addAndMakeVisible (table);

    favourites.addLines (ctx.props.getUserSettings()->getValue ("folders"));
    favourites.removeEmptyStrings();
    if (favourites.isEmpty())
    {
        for (auto f : { juce::File::getSpecialLocation (juce::File::userMusicDirectory),
                        juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile (T ("Música")),
                        juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile ("Music") })
            if (f.isDirectory()) favourites.addIfNotAlreadyThere (f.getFullPathName());
        if (favourites.isEmpty()) favourites.add (juce::File::getSpecialLocation (juce::File::userHomeDirectory).getFullPathName());
    }
    favFolders.addLines (ctx.props.getUserSettings()->getValue ("favFolders"));
    favFolders.removeEmptyStrings();
    rebuildTree();
    startTimer (10 * 60 * 1000);   // cada 10 minutos mira si hay canciones nuevas o desaparecidas
    {
        juce::Component::SafePointer<LibraryView> safe (this);
        juce::Timer::callAfterDelay (4000, [safe] { if (safe != nullptr) safe->syncNow (false); });
    }
    const juce::File last (ctx.props.getUserSettings()->getValue ("lastFolder", favourites[0]));
    showFolder (last.isDirectory() ? last : juce::File (favourites[0]));
}

LibraryView::~LibraryView()
{
    syncCancel.store (true);
    stopTimer();
    for (int i = 0; i < 200 && syncBusy.load(); ++i) juce::Thread::sleep (10);
    tree.setRootItem (nullptr);
}

void LibraryView::rebuildTree()
{
    tree.setRootItem (nullptr);
    treeRoot = std::make_unique<RootItem>();
    if (ctx.cd != nullptr)
        if (const auto d = ctx.cd->disc(); d.present())
        {
            auto* cd = new SectionItem (*this, T ("CD EN LA UNIDAD  (clic derecho: más)"), 4);
            treeRoot->addSubItem (cd);
            const auto name = d.kind == cdsource::Disc::Kind::Audio
                                ? d.label + T ("  (") + juce::String ((int) d.tracks.size()) + T (" pistas)")
                                : T ("Disco de datos: ") + d.label;
            cd->addSubItem (new CdItem (*this, name));
            cd->setOpen (true);
        }
    auto* folders = new SectionItem (*this, T ("CARPETAS DE MÚSICA"), 0);
    treeRoot->addSubItem (folders);
    folders->addSubItem (new LibraryItem (*this, 0));
    for (const auto& f : favourites)
        if (juce::File (f).isDirectory()) folders->addSubItem (new FolderItem (*this, juce::File (f), true));
    auto* favs = new SectionItem (*this, "FAVORITAS", 3);
    treeRoot->addSubItem (favs);
    favs->addSubItem (new LibraryItem (*this, 1));
    // la bandeja (sidelist): canciones apartadas para tenerlas a mano esta noche
    {
        bool has = false;
        for (const auto& p : ctx.library.playlists()) has = has || p.name == kTray;
        if (! has) ctx.library.createPlaylist (kTray);
        favs->addSubItem (new PlaylistItem (*this, kTray, false));
    }
    for (const auto& f : favFolders)
        if (juce::File (f).isDirectory()) favs->addSubItem (new FolderItem (*this, juce::File (f), false));
    // VISTAS: otras formas de ver la misma música (no copian ni mueven nada)
    {
        auto* views = new SectionItem (*this, T ("VISTAS"), 5);
        treeRoot->addSubItem (views);
        views->addSubItem (new ViewItem (*this, 0, {}, T ("Recién añadidas"), T ("+")));
        views->addSubItem (new ViewItem (*this, 1, {}, T ("Las más sonadas"), T ("▲")));
        views->addSubItem (new ViewItem (*this, 2, {}, T ("Compatibles con lo que suena"), T ("≈")));
        std::map<juce::String, int> genres;   // nombre (tal como está escrito la primera vez) → canciones
        std::map<juce::String, juce::String> shownName;
        int noGenre = 0;
        for (const auto& e : ctx.library.allEntries())
        {
            const auto gname = e.genre.trim();
            if (gname.isEmpty()) { ++noGenre; continue; }
            const auto key = gname.toLowerCase();
            if (! shownName.count (key)) shownName[key] = gname;
            ++genres[key];
        }
        auto* byGenre = new ViewItem (*this, -1, {}, T ("Por género (") + juce::String ((int) genres.size()) + ")", T ("♫"));
        views->addSubItem (byGenre);
        for (const auto& [key, n] : genres)
            byGenre->addSubItem (new ViewItem (*this, 3, shownName[key], shownName[key] + "  (" + juce::String (n) + ")", juce::String()));
        if (noGenre > 0) byGenre->addSubItem (new ViewItem (*this, 3, {}, T ("Sin género  (") + juce::String (noGenre) + ")", juce::String()));
        views->setOpen (true);
    }
    auto* lists = new SectionItem (*this, T ("LISTAS  (clic derecho: nueva)"), 1);
    treeRoot->addSubItem (lists);
    for (const auto& p : ctx.library.playlists()) if (p.name != kTray) lists->addSubItem (new PlaylistItem (*this, p.name, p.smart));
    auto* hist = new SectionItem (*this, "HISTORIAL", 2);
    treeRoot->addSubItem (hist);
    const auto sessions = ctx.library.history();
    {
        // año ▸ mes ▸ sesión (las más recientes arriba); cada año y cada mes también se puede abrir entero
        static const char* monthNames[] = { "Enero", "Febrero", "Marzo", "Abril", "Mayo", "Junio", "Julio", "Agosto", "Septiembre", "Octubre", "Noviembre", "Diciembre" };
        PeriodItem* yItem = nullptr; PeriodItem* mItem = nullptr;
        int curY = -1, curM = -1, yCount = 0, mCount = 0;
        for (int i = (int) sessions.size(); --i >= 0;)
        {
            const auto t = juce::Time (sessions[(size_t) i].start);
            const int y = t.getYear(), m = t.getMonth();
            if (y != curY)
            {
                yItem = new PeriodItem (*this, y, -1, juce::String (y));
                hist->addSubItem (yItem);
                curY = y; curM = -1; ++yCount;
            }
            if (m != curM)
            {
                mItem = new PeriodItem (*this, y, m, T (monthNames[m]) + " " + juce::String (y));
                yItem->addSubItem (mItem);
                curM = m; ++mCount;
                if (yCount == 1 && mCount == 1) { yItem->setOpen (true); mItem->setOpen (true); }   // el mes más reciente, abierto
            }
            mItem->addSubItem (new SessionItem (*this, i, dateTimeText (t) + "  (" + juce::String ((int) sessions[(size_t) i].items.size()) + ")"));
        }
    }
    applyingTree = true;   // lo que se abre aquí es lo de fábrica, no una elección del usuario
    tree.setRootItem (treeRoot.get());
    treeRoot->setOpen (true);
    folders->setOpen (true); favs->setOpen (true); lists->setOpen (true); hist->setOpen (false);
    restoreOpenness (treeRoot.get());
    applyingTree = false;
}

// Lo que el usuario abre o cierra en el árbol de la izquierda se recuerda (igual en todos los perfiles):
// sobrevive a cerrar TornaDJ y a que el árbol se rehaga (nueva lista, carpeta, CD, revisión de la biblioteca).
void LibraryView::noteOpenness (juce::TreeViewItem& it)
{
    if (applyingTree) return;
    const auto name = it.getUniqueName();
    if (name.isEmpty()) return;
    loadOpenness();
    opennessMap[name] = it.isOpen();
    juce::StringArray lines;
    for (const auto& [k, v] : opennessMap) lines.add ((v ? "1 " : "0 ") + k);
    ctx.props.getUserSettings()->setValue ("treeOpenness", lines.joinIntoString ("\n"));
}

void LibraryView::loadOpenness()
{
    if (opennessLoaded) return;
    opennessLoaded = true;
    for (const auto& l : juce::StringArray::fromLines (ctx.props.getUserSettings()->getValue ("treeOpenness")))
        if (l.length() > 2) opennessMap[l.substring (2)] = l.startsWithChar ('1');
}

void LibraryView::restoreOpenness (juce::TreeViewItem* item)
{
    if (item == nullptr) return;
    loadOpenness();
    for (int i = 0; i < item->getNumSubItems(); ++i)
    {
        auto* sub = item->getSubItem (i);
        if (const auto it = opennessMap.find (sub->getUniqueName()); it != opennessMap.end() && sub->isOpen() != it->second)
            sub->setOpen (it->second);   // al abrir una carpeta se cargan sus subcarpetas: se siguen recorriendo
        restoreOpenness (sub);
    }
}

void LibraryView::saveFavourites()
{
    ctx.props.getUserSettings()->setValue ("folders", favourites.joinIntoString ("\n"));
}

void LibraryView::addFavourite (const juce::File& folder)
{
    ctx.library.unignoreUnder (folder.getFullPathName());   // añadirla a mano devuelve lo que se había quitado de ella
    favourites.addIfNotAlreadyThere (folder.getFullPathName());
    saveFavourites();
    rebuildTree();
    showFolder (folder);
}

void LibraryView::addFolderQuietly (const juce::File& folder)
{
    bool covered = false;
    for (const auto& f : favourites)
        if (folder == juce::File (f) || folder.isAChildOf (juce::File (f))) covered = true;
    if (! covered) { favourites.add (folder.getFullPathName()); saveFavourites(); }
    // Las canciones nuevas entran ya en la biblioteca (antes, si la carpeta estaba dentro de una que ya era de la
    // biblioteca —por ejemplo Música—, no aparecían hasta volver a abrir TornaDJ) y el árbol muestra la carpeta nueva.
    rebuildTree();
    juce::Component::SafePointer<LibraryView> safe (this);
    auto* lib = &ctx.library;
    launchBackground ([safe, lib, folder]
    {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        int added = 0;
        for (const auto& it : juce::RangedDirectoryIterator (folder, true, "*", juce::File::findFiles))
            if (isSupportedAudioFile (it.getFile())) { lib->describe (it.getFile(), formats); ++added; }
        juce::MessageManager::callAsync ([safe, folder, added]
        {
            if (safe == nullptr || added == 0) return;
            safe->rebuildTree();
            if (safe->source == Source::All) safe->showAllLibrary();
            else if (safe->source == Source::Folder && (safe->currentFolder == folder || folder.isAChildOf (safe->currentFolder)))
                safe->showFolder (safe->currentFolder, false);
        });
    }, 8);
}

void LibraryView::showFolder (const juce::File& folder, bool remember)
{
    if (! folder.isDirectory()) return;
    source = Source::Folder;
    currentFolder = folder;
    if (remember) ctx.props.getUserSettings()->setValue ("lastFolder", folder.getFullPathName());
    all.clear(); visible.clear();
    table.updateContent();
    scanning = true;
    status.setText (T ("Leyendo ") + folder.getFileName() + T ("…"), juce::dontSendNotification);
    const int gen = ++generation;
    juce::Component::SafePointer<LibraryView> safe (this);
    ctx.library.scanFolder (folder, recursive.getToggleState(), gen,
        [safe] (int g, std::vector<LibEntry> batch, bool finished)
        {
            if (safe == nullptr || g != safe->generation) return;
            for (auto& e : batch) safe->all.push_back (std::move (e));
            safe->scanning = ! finished;
            safe->applyFilter();
        });
    repaint();
}

void LibraryView::applyFilter()
{
    juce::StringArray words;
    words.addTokens (search.getText().toLowerCase(), " ", "");
    words.removeEmptyStrings();
    visible.clear();
    visible.reserve (all.size());
    // sin texto de búsqueda no hay nada que comparar (con carpetas grandes, en Windows, armar el texto de
    // cada canción y su nombre de archivo tardaba más de 2 s y congelaba la ventana mientras se leía la carpeta)
    if (words.isEmpty())
        for (int i = 0; i < (int) all.size(); ++i) visible.push_back (i);
    else
        for (int i = 0; i < (int) all.size(); ++i)
        {
            const auto& en = all[(size_t) i];
            const int slash = juce::jmax (en.path.lastIndexOfChar ('/'), en.path.lastIndexOfChar ('\\'));
            const auto hay = (en.title + " " + en.artist + " " + en.album + " " + en.genre + " " + en.tags + " " + en.path.substring (slash + 1)).toLowerCase();
            bool ok = true;
            for (const auto& w : words) if (! hay.contains (w)) { ok = false; break; }
            if (ok) visible.push_back (i);
        }
    if (sortColumn > 1)
    {
        auto key = [this] (int i) -> const LibEntry& { return all[(size_t) i]; };
        std::stable_sort (visible.begin(), visible.end(), [&] (int a, int b)
        {
            const auto& x = key (a); const auto& y = key (b);
            int c = 0;
            switch (sortColumn)
            {
                case 2: c = x.title.compareNatural (y.title); break;
                case 3: c = x.artist.compareNatural (y.artist); break;
                case 4: c = x.analysis.bpm < y.analysis.bpm ? -1 : (x.analysis.bpm > y.analysis.bpm ? 1 : 0); break;
                case 5: c = keyCamelot (x.analysis.key).compareNatural (keyCamelot (y.analysis.key)); break;
                case 6: c = x.duration < y.duration ? -1 : (x.duration > y.duration ? 1 : 0); break;
                case 7: c = x.album.compareNatural (y.album); break;
                case 8: c = x.genre.compareNatural (y.genre); break;
                case 9: c = x.year.compareNatural (y.year); break;
                case 10: c = x.rating - y.rating; break;
                case 11: c = (int) x.favourite - (int) y.favourite; break;
                case 12: c = x.added < y.added ? -1 : (x.added > y.added ? 1 : 0); break;
                case 13: c = x.playCount - y.playCount; break;
                case 14: c = x.analysis.energy < y.analysis.energy ? -1 : (x.analysis.energy > y.analysis.energy ? 1 : 0); break;
                case 15: c = (x.healthOk ? 0 : x.health) - (y.healthOk ? 0 : y.health); break;
                case 16: c = x.license.compareNatural (y.license); break;
                default: break;
            }
            return sortForwards ? c < 0 : c > 0;
        });
    }
    if (! table.getHeader().isColumnVisible (16) && ! ctx.props.getUserSettings()->getBoolValue ("licColShown"))
        for (int i : visible)
            if (all[(size_t) i].license.isNotEmpty())
            {
                table.getHeader().setColumnVisible (16, true);
                ctx.props.getUserSettings()->setValue ("licColShown", true);
                break;
            }
    table.updateContent();
    table.repaint();
    const int n = (int) visible.size();
    status.setText ((n == 1 ? T ("1 canción") : juce::String (n) + T (" canciones")) + (scanning ? T ("  · leyendo…") : juce::String()),
                    juce::dontSendNotification);
}

std::vector<juce::File> LibraryView::filesFromSelection() const
{
    std::vector<juce::File> out;
    const int start = juce::jmax (0, table.getSelectedRow());
    for (int r = start; r < (int) visible.size(); ++r) out.emplace_back (all[(size_t) visible[(size_t) r]].path);
    return out;
}

const LibEntry* LibraryView::entryForRow (int row) const
{
    if (row < 0 || row >= (int) visible.size()) return nullptr;
    return &all[(size_t) visible[(size_t) row]];
}

juce::File LibraryView::selectedFile() const
{
    if (const auto* e = entryForRow (table.getSelectedRow())) return juce::File (e->path);
    return {};
}

void LibraryView::updateEntry (const LibEntry& e)
{
    for (auto& x : all)
        if (x.path == e.path) { x = e; break; }
    table.repaint();
}

void LibraryView::refreshFromLibrary()
{
    for (auto& x : all) { LibEntry e; if (ctx.library.lookupFast (x.path, e)) x = e; }
    applyFilter();
}

void LibraryView::updateBeatgrid (const juce::File& f, double bpm)
{
    for (auto& x : all)
        if (x.path == f.getFullPathName()) { x.analysis.bpm = bpm; break; }
    table.repaint();
}

void LibraryView::startAnalysis()
{
    juce::Array<juce::File> files;
    juce::Array<juce::File> loudnessOnly;
    for (int i : visible)
    {
        const auto& e = all[(size_t) i];
        if (cdsource::isCdTrackPath (e.path)) continue;   // pistas de CD de audio: se analizan al cargarlas
        if (! e.analyzed) files.add (juce::File (e.path));
        else if (e.analysis.lufs == 0.0f) loudnessOnly.add (juce::File (e.path));   // analizadas con una versión anterior
    }
    if (! loudnessOnly.isEmpty())
    {
        // solo la sonoridad (EBU R128), el tono y los silencios: el BPM, la rejilla y los cues no se tocan
        ctx.notify (T ("Midiendo la sonoridad de ") + juce::String (loudnessOnly.size()) + T (" canciones ya analizadas…"));
        juce::Component::SafePointer<LibraryView> safe (this);
        auto* lib = &ctx.library;
        auto stop = std::make_shared<std::atomic<bool>> (false);
        const int task = ctx.tasks.begin (T ("Medir sonoridad de ") + juce::String (loudnessOnly.size()) + T (" canciones"), [stop] { stop->store (true); });
        auto* tasks = &ctx.tasks;
        launchBackground ([safe, lib, loudnessOnly, stop, task, tasks]
        {
            juce::AudioFormatManager fm; fm.registerBasicFormats();
            int done = 0, k = 0;
            for (auto& f : loudnessOnly)
            {
                if (safe == nullptr || stop->load()) break;
                tasks->progress (task, (float) k++ / (float) loudnessOnly.size(), f.getFileNameWithoutExtension());
                juce::AudioBuffer<float> audio; double sr = 0; juce::String err;
                if (! analyzer::decodeFile (fm, f, audio, sr, err, nullptr)) continue;
                const auto ld = analyzer::measureLoudness (audio, sr);
                float s0 = 0, s1 = 0; analyzer::soundBounds (audio, sr, s0, s1);
                if (ld.valid) { lib->storeLoudness (f, ld.lufs, ld.peakDb, ld.toneLow, ld.toneHigh, analyzer::gainForLoudness (ld), s0, s1); ++done; }
            }
            tasks->end (task, juce::String (done) + T (" medidas"));
            juce::MessageManager::callAsync ([safe, done]
            {
                if (safe == nullptr) return;
                safe->ctx.library.save();
                safe->ctx.notifyDone (T ("Sonoridad medida en ") + juce::String (done) + T (" canciones (auto-gain EBU R128 y Sonido parejo listos)"));
                for (auto& a : safe->all) { LibEntry e; if (safe->ctx.library.lookup (juce::File (a.path), e)) a = e; }
                safe->table.repaint();
            });
        }, 12);
    }
    if (files.isEmpty()) { if (loudnessOnly.isEmpty()) ctx.notify (T ("Todas las canciones de la lista ya están analizadas")); return; }
    analyze.setButtonText ("Detener");
    juce::Component::SafePointer<LibraryView> safe (this);
    auto* lib = &ctx.library;
    const int task = ctx.tasks.begin (T ("Analizar ") + juce::String (files.size()) + T (" canciones (BPM, tono, sonoridad)"), [lib] { lib->cancelAnalysis(); });
    ctx.library.analyzeFiles (files,
        [safe] (LibEntry e) { if (safe != nullptr) safe->updateEntry (e); },
        [safe, task] (int done, int total)
        {
            if (safe == nullptr) return;
            safe->ctx.tasks.progress (task, total > 0 ? (float) done / (float) total : -1.0f, juce::String (done) + "/" + juce::String (total));
            if (done >= total)
            {
                safe->ctx.tasks.end (task, juce::String (total) + T (" analizadas"));
                if (total >= 3) safe->ctx.notifyDone (T ("Análisis terminado: ") + juce::String (total) + T (" canciones con BPM, tono y sonoridad"));
                safe->resized();
                safe->applyFilter();
            }
            else safe->status.setText (T ("Analizando ") + juce::String (done + 1) + "/" + juce::String (total) + T ("…"), juce::dontSendNotification);
        });
}

// ------------------------------------------------------------------------------------------------
void LibraryView::paint (juce::Graphics& g)
{
    for (auto area : { leftPanel, rightPanel })
    {
        g.setColour (colours::panel);
        g.fillRoundedRectangle (area.toFloat(), 8.0f);
        g.setColour (colours::line);
        g.drawRoundedRectangle (area.toFloat().reduced (0.5f), 8.0f, 1.0f);
    }

    if (all.empty() && ! scanning)
    {
        auto r = table.getBounds().withTrimmedTop (30);
        g.setColour (colours::dim);
        g.setFont (uiFont (14.0f));
        g.drawFittedText (T ("No hay canciones en esta carpeta.\nAñade otra carpeta a la izquierda o arrastra aquí archivos de audio (MP3, WAV, FLAC, OGG, AIFF)."),
                          r.reduced (20), juce::Justification::centred, 3);
    }
}

void LibraryView::resized()
{
    auto r = getLocalBounds();
    leftPanel = r.removeFromLeft (juce::jlimit (190, 250, getWidth() / 5));
    r.removeFromLeft (8);
    rightPanel = r;

    auto l = leftPanel.reduced (8);
    auto btns = l.removeFromTop (30);
    removeFolder.setBounds (btns.removeFromRight (70));
    btns.removeFromRight (6);
    addFolder.setBounds (btns);
    l.removeFromTop (4);
    recursive.setBounds (l.removeFromBottom (26));
    l.removeFromBottom (4);
    tree.setBounds (l);

    auto rr = rightPanel.reduced (8);
    auto bar = rr.removeFromTop (32);
    const bool narrow = bar.getWidth() < 640;
    if (! ctx.library.isAnalyzing()) analyze.setButtonText (narrow ? T ("Analizar") : T ("Analizar BPM y tono"));
    analyze.setBounds (bar.removeFromRight (narrow ? 84 : 170));
    bar.removeFromRight (6);
    tools.setBounds (bar.removeFromRight (narrow ? 34 : 120));
    tools.setButtonText (narrow ? T ("⋯") : T ("Herramientas ▾"));
    bar.removeFromRight (6);
    if (narrow) { search.setBounds (bar); status.setBounds ({}); }
    bar.removeFromRight (10);
    if (! narrow)
    {
        search.setBounds (bar.removeFromLeft (juce::jmin (420, bar.getWidth() / 2)));
        status.setBounds (bar);
    }
    rr.removeFromTop (6);
    table.setBounds (rr);
}

// ------------------------------------------------------------------------------------------------
void LibraryView::applyTextScale()
{
    table.setRowHeight (juce::roundToInt (26 * textScale));
    auto& h = table.getHeader();
    h.setColumnWidth (10, juce::roundToInt (86 * textScale));   // estrellas
    h.setColumnWidth (11, juce::roundToInt (30 * textScale));   // corazón
    table.updateContent();
    table.repaint();
}

void LibraryView::changeTextSize (int step)
{
    static const float sizes[] = { 0.85f, 1.0f, 1.15f, 1.3f, 1.5f, 1.75f };
    int i = 1;
    for (int k = 0; k < 6; ++k) if (std::abs (sizes[k] - textScale) < 0.01f) i = k;
    i = step == 0 ? 1 : juce::jlimit (0, 5, i + step);
    if (std::abs (sizes[i] - textScale) < 0.01f) return;
    textScale = sizes[i];
    ctx.props.getUserSettings()->setValue ("libTextScale", (double) textScale);
    applyTextScale();
    if (ctx.notify) ctx.notify (T ("Texto de la lista: ") + juce::String (juce::roundToInt (textScale * 100)) + T (" %  (Ctrl + rueda o Ctrl +/-; Ctrl+0 normal)"));
}

void LibraryView::paintRowBackground (juce::Graphics& g, int row, int w, int h, bool selected)
{
    if (selected) g.fillAll (colours::panel2.brighter (0.08f));
    else if (row % 2) g.fillAll (colours::panel.brighter (0.025f));
    if (const auto* e = entryForRow (row))
        for (int d = 0; d < kNumDecks; ++d)
            if (auto t = ctx.engine.getTrack (d); t != nullptr && t->file.getFullPathName() == e->path)
            {
                g.setColour (colours::forDeck (d));
                g.fillRect (d % 2 == 0 ? (d == 0 ? 0 : 3) : (d == 1 ? w - 3 : w - 6), 0, 3, h);
            }
}

void LibraryView::paintCell (juce::Graphics& g, int row, int col, int w, int h, bool)
{
    const auto* e = entryForRow (row);
    if (e == nullptr) return;
    juce::String text;
    auto just = juce::Justification::centredLeft;
    juce::Colour c = colours::text;
    const int marks = col == 2 ? ctx.marks.get (e->path) : 0;
    if (col == 2) c = MediaMarks::colourFor (marks, c);
    for (int d = 0; d < kNumDecks; ++d)
        if (auto t = ctx.engine.getTrack (d); col == 2 && t != nullptr && t->file.getFullPathName() == e->path) c = colours::forDeck (d);
    switch (col)
    {
        case 2:
            text = e->title;
            if (marks != 0)
            {
                // título + pastillas «LETRA» / «IA»
                const int bw = ((marks & MediaMarks::Lyrics) ? 44 : 0) + ((marks & MediaMarks::HqStems) ? 24 : 0);
                MediaMarks::drawBadges (g, marks, juce::Rectangle<int> (w - bw - 4, 0, bw, h));
                g.setColour (c); g.setFont (cellFont (13.0f));
                g.drawText (text, 4, 0, w - bw - 12, h, just, true);
                return;
            }
            break;
        case 3: text = e->artist; c = colours::text.withAlpha (0.8f); break;
        case 4: text = e->analysis.bpm > 0 ? juce::String (e->analysis.bpm, 1) : juce::String(); just = juce::Justification::centredRight; break;
        case 5:
            if (e->analysis.key >= 0)
            {
                // color del círculo de quintas (Camelot)
                const int num = keyCamelot (e->analysis.key).getIntValue();
                g.setColour (juce::Colour::fromHSV ((num - 1) / 12.0f, 0.55f, 0.85f, 1.0f));
                g.fillEllipse (6.0f, h * 0.5f - 4.0f, 8.0f, 8.0f);
                g.setColour (colours::text);
                g.setFont (cellFont (13.0f));
                g.drawText (keyCamelot (e->analysis.key) + "  " + keyName (e->analysis.key), 20, 0, w - 22, h, juce::Justification::centredLeft, true);
            }
            return;
        case 6: text = e->duration > 0 ? formatTime (e->duration, false) : juce::String(); just = juce::Justification::centredRight; break;
        case 7: text = e->album; c = colours::text.withAlpha (0.75f); break;
        case 8: text = e->genre; c = colours::text.withAlpha (0.75f); break;
        case 9: text = e->year; c = colours::text.withAlpha (0.75f); break;
        case 11:
            g.setFont (cellFont (14.0f));
            g.setColour (e->favourite ? colours::deckB : colours::line);
            g.drawText (T ("♥"), 0, 0, w, h, juce::Justification::centred);
            return;
        case 12: text = e->added > 0 ? juce::Time (e->added).formatted ("%d/%m/%Y") : juce::String(); c = colours::dim; break;
        case 14:
            if (e->analysis.energy > 0)
            {
                const float en = e->analysis.energy;
                g.setColour (juce::Colour::fromHSV (0.62f - 0.62f * juce::jlimit (0.0f, 1.0f, (en - 1.0f) / 9.0f), 0.75f, 0.95f, 1.0f));
                g.fillRoundedRectangle (6.0f, h * 0.3f, (w - 30.0f) * en / 10.0f, h * 0.4f, 2.0f);
                g.setColour (colours::dim);
                g.setFont (cellFont (11.0f));
                g.drawText (juce::String (en, 1), w - 26, 0, 22, h, juce::Justification::centredRight);
            }
            return;
        case 13: text = e->playCount > 0 ? juce::String (e->playCount) : juce::String(); c = colours::dim; just = juce::Justification::centredRight; break;
        case 16:
            // ámbar si es «NC» (no sirve para eventos pagados)
            text = e->license; c = e->licenseCommercialOk() ? colours::loop : colours::cue; break;
        case 15:
        {
            // ● verde sana · ● ámbar revisar · ● roja dañada · nada = sin revisar
            if (e->health < 0) return;
            const int l = e->healthOk ? 0 : e->health;
            const auto col = l >= 2 ? juce::Colour (0xffff5a5a) : l == 1 ? juce::Colour (0xffffb347) : juce::Colour (0xff4cd964);
            g.setColour (col);
            g.fillEllipse (6.0f, h * 0.5f - 4.0f, 8.0f, 8.0f);
            g.setFont (cellFont (11.5f));
            g.drawText (l >= 2 ? T ("Dañada") : l == 1 ? T ("Revisar") : T ("Sana"), 18, 0, w - 20, h, juce::Justification::centredLeft);
            return;
        }
        case 10:
        {
            g.setFont (cellFont (14.0f));
            const float sw = juce::jmin (15.0f * textScale, (w - 6) / 5.0f);
            for (int s = 0; s < 5; ++s)
            {
                g.setColour (s < e->rating ? colours::hot : colours::line);
                g.drawText (T ("★"), juce::roundToInt (4 + s * sw), 0, juce::roundToInt (sw), h, juce::Justification::centred);
            }
            return;
        }
        default: return;
    }
    g.setColour (c);
    g.setFont (cellFont (13.5f, col == 2 && c != colours::text));
    g.drawText (text, 6, 0, w - 12, h, just, true);
}

juce::Component* LibraryView::refreshComponentForCell (int row, int col, bool, juce::Component* existing)
{
    if (col != 1) { delete existing; return nullptr; }
    auto* lb = dynamic_cast<LoadButtons*> (existing);
    if (lb == nullptr) { delete existing; lb = new LoadButtons (*this); }
    lb->row = row;
    return lb;
}

juce::String LibraryView::getCellTooltip (int row, int col)
{
    if (const auto* e = entryForRow (row))
    {
        if (col == 15 && e->health >= 0) return health::decode (e->healthInfo).summary();
        if (col == 16 && e->license.isNotEmpty())
            return Library::readAttribution (juce::File (e->path)) + "\n"
                   + (e->licenseCommercialOk() ? T ("Se puede usar en eventos pagados citando al artista.") : T ("No comercial (NC): no sirve para eventos pagados sin permiso del artista."));
        return e->path;
    }
    return {};
}

void LibraryView::cellDoubleClicked (int row, int, const juce::MouseEvent&)
{
    const auto* e = entryForRow (row);
    if (e == nullptr) return;
    // al primer plato que no esté sonando
    for (int d = 0; d < kNumDecks; ++d)
        if (! ctx.engine.state (d).playing.load()) { ctx.loadFile (d, juce::File (e->path)); return; }
    ctx.notify (T ("Los dos platos están sonando: usa los botones A o B o arrastra la canción"));
}

void LibraryView::cellClicked (int row, int col, const juce::MouseEvent& m)
{
    if (m.mods.isPopupMenu()) { if (! table.isRowSelected (row)) table.selectRow (row); showRowMenu (row); return; }
    if (col == 11)
    {
        if (const auto* e = entryForRow (row))
        {
            const bool on = ! e->favourite;
            ctx.library.setFavourite ({ e->path }, on);
            for (auto& a : all) if (a.path == e->path) a.favourite = on;
            table.repaint();
            if (source == Source::Favourites && ! on) showFavourites();
        }
        return;
    }
    if (col == 10)
    {
        if (const auto* e = entryForRow (row))
        {
            const auto colRect = table.getHeader().getColumnPosition (table.getHeader().getIndexOfColumnId (10, true));
            const int x = table.getLocalPoint (m.eventComponent, m.getPosition()).x - colRect.getX() + table.getViewport()->getViewPositionX();
            const float sw = juce::jmin (15.0f * textScale, (colRect.getWidth() - 6) / 5.0f);   // igual que al dibujarlas
            int stars = juce::jlimit (0, 5, (int) ((x - 4) / sw) + 1);
            if (stars == e->rating) stars = 0;   // clic en la misma estrella: quita la valoración
            ctx.library.storeRating (juce::File (e->path), stars);
            for (auto& a : all) if (a.path == e->path) a.rating = stars;
            table.repaint();
        }
    }
}

void LibraryView::showRowMenu (int row)
{
    const auto* e = entryForRow (row);
    if (e == nullptr) return;
    const juce::File f (e->path);
    juce::PopupMenu menu;
    const auto paths = selectedPaths();
    menu.addItem (T ("Cargar en el plato A"), [this, f] { ctx.loadFile (0, f); });
    menu.addItem (T ("Cargar en el plato B"), [this, f] { ctx.loadFile (1, f); });
    if (cdsource::isCdTrackPath (e->path) || ctx.library.isTransient (e->path))
    {
        // canción del CD de la unidad: no es de la biblioteca (listas, etiquetas… no tendrían sentido al sacar el disco)
        menu.addItem (T ("Añadir a la cola del automix"), [this, paths] { if (onAutomixPaths) onAutomixPaths (paths, false); });
        menu.addSeparator();
        menu.addItem (T ("Copiar este disco a mi biblioteca, expulsar…"), [this] { cdMenu(); });
        menu.showMenuAsync ({});
        return;
    }
    menu.addSeparator();
    juce::PopupMenu add;
    for (const auto& p : ctx.library.playlists())
        if (! p.smart && p.name != kTray) add.addItem (p.name, [this, name = p.name, paths]
        {
            ctx.library.addToPlaylist (name, paths);
            ctx.notify (juce::String (paths.size()) + T (" canción(es) añadida(s) a «") + name + T ("»"));
        });
    if (add.getNumItems() > 0) add.addSeparator();
    add.addItem (T ("Nueva lista…"), [this, paths] { newPlaylistDialog (paths); });
    menu.addSubMenu (T ("Añadir a una lista"), add);
    menu.addItem (T ("A la bandeja (apartarla para después)"), [this, paths]
    {
        ctx.library.createPlaylist (kTray);
        ctx.library.addToPlaylist (kTray, paths);
        ctx.notify (juce::String (paths.size()) + T (" canción(es) en la bandeja (Favoritas ▸ Bandeja)"));
        if (source == Source::Playlist && currentList == kTray) showPlaylist (kTray);
    });
    menu.addItem (T ("Añadir a la cola de automix"), [this, paths] { if (onAutomixPaths) onAutomixPaths (paths, false); });
    if (ctx.checkHealth)
        menu.addItem (paths.size() > 1 ? T ("Revisar la salud de las ") + juce::String (paths.size()) : T ("Revisar la salud (¿suena bien el archivo?)"),
                      [this, paths] { ctx.checkHealth (paths, paths.size() > 1 ? juce::String (paths.size()) + T (" canciones") : juce::File (paths[0]).getFileNameWithoutExtension()); });
    menu.addSubMenu (paths.size() > 1 ? T ("Exportar o grabar estas ") + juce::String (paths.size()) : T ("Exportar o grabar esta canción"),
                     exportMenu (T ("Selección"), paths));
    if (paths.size() == 1 && (e->duration >= 15 * 60 || f.withFileExtension ("cue").existsAsFile()))
        menu.addItem (T ("Grabar esta mezcla en CD de audio con pistas automáticas…"), [this, f] { burnMix (f); });
    {
        const bool fav = entryForRow (row) != nullptr && entryForRow (row)->favourite;
        menu.addItem (fav ? T ("Quitar de favoritas") : T ("♥ Marcar como favorita"), [this, paths, fav]
        {
            ctx.library.setFavourite (paths, ! fav);
            for (auto& a : all) if (paths.contains (a.path)) a.favourite = ! fav;
            table.repaint();
        });
    }
    if (source == Source::Missing)
    {
        menu.addItem (T ("Quitar de la biblioteca y de las listas"), [this, paths]
        {
            ctx.library.removeEntries (paths);
            all.erase (std::remove_if (all.begin(), all.end(), [&] (const LibEntry& e) { return paths.contains (e.path); }), all.end());
            applyFilter();
        });
        menu.addItem (T ("La moví: buscar el archivo…"), [this, p = paths[0]]
        {
            chooser = std::make_unique<juce::FileChooser> (T ("¿Dónde está ahora «") + juce::File (p).getFileName() + T ("»?"),
                                                           juce::File::getSpecialLocation (juce::File::userMusicDirectory), supportedWildcard());
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this, p] (const juce::FileChooser& fc)
            {
                if (! fc.getResult().existsAsFile()) return;
                ctx.library.replacePath (p, fc.getResult().getFullPathName());
                ctx.notify (T ("Actualizada en la biblioteca, las listas y el historial"));
                all.erase (std::remove_if (all.begin(), all.end(), [&] (const LibEntry& e) { return e.path == p; }), all.end());
                applyFilter();
            });
        });
    }
    if (source == Source::Playlist)
    {
        bool smart = false;
        for (const auto& p : ctx.library.playlists()) if (p.name == currentList) smart = p.smart;
        if (! smart)
        {
            const int idx = row;   // en las listas el orden de la tabla es el de la lista
            menu.addItem (T ("Quitar de esta lista"), [this, idx] { ctx.library.removeFromPlaylist (currentList, idx); showPlaylist (currentList); });
            menu.addItem (T ("Subir"), sortColumn == 0, false, [this, idx] { ctx.library.moveInPlaylist (currentList, idx, -1); showPlaylist (currentList); });
            menu.addItem (T ("Bajar"), sortColumn == 0, false, [this, idx] { ctx.library.moveInPlaylist (currentList, idx, 1); showPlaylist (currentList); });
        }
    }
    menu.addSeparator();
    menu.addItem (T ("Editar etiquetas…"), [this, paths] { editTags (paths); });
    menu.addItem (T ("Mis etiquetas (boda, lenta, para bailar…)…"), [this, paths] { editMyTags (paths); });
    {
        LibEntry first;
        const bool isEx = ctx.library.lookupFast (paths[0], first) && first.tags.toLowerCase().contains (juce::String::fromUTF8 ("explícita"));
        menu.addItem (isEx ? T ("Quitar la marca de explícita") : T ("Marcar como explícita (para el filtro del modo bar)"), [this, paths, isEx]
        {
            for (const auto& p : paths)
            {
                LibEntry e;
                if (! ctx.library.lookupFast (p, e)) continue;
                juce::StringArray t = juce::StringArray::fromTokens (e.tags, ",", {});
                t.trim(); t.removeEmptyStrings();
                t.removeString (juce::String::fromUTF8 ("explícita"), true);
                if (! isEx) t.add (juce::String::fromUTF8 ("explícita"));
                ctx.library.storeTags (juce::File (p), t.joinIntoString (", "));
            }
            applyFilter();
        });
    }
    menu.addItem (T ("Exportar stems (acapella, instrumental…)…"), [this, paths] { exportStems (paths); });
    {
        juce::PopupMenu snd;
        snd.addItem (T ("Ver su curva y comparar antes y después…"), [this, paths] { if (ctx.openSoundLab) ctx.openSoundLab (paths); });
        snd.addItem (T ("Crear una curva de género con estas canciones…"), [this, paths] { if (ctx.openSoundLab) ctx.openSoundLab (paths); });
        snd.addItem (T ("Guardar copias procesadas (ecualizadas y con el volumen igualado)…"), [this, paths] { if (ctx.openSoundLab) ctx.openSoundLab (paths); });
        if (ctx.curves != nullptr)
        {
            const bool ex = ctx.curves->isExcluded (paths[0]);
            snd.addItem (T ("No ecualizar (ya suena perfecta)"), true, ex, [this, paths, ex]
            {
                for (const auto& p : paths) ctx.curves->setExcluded (p, ! ex);
                if (ctx.curvesChanged) ctx.curvesChanged();
            });
        }
        menu.addSubMenu (T ("Sonido parejo (ecualización por género)"), snd);
    }
    if (paths.size() == 1) menu.addItem (T ("Restaurar (clics, fritura, soplido, zumbido…)…"), [this, paths] { if (ctx.openRestore) ctx.openRestore (paths); });
    menu.addItem (T ("Convertir a otro formato (MP3, FLAC, WAV…)…"), [this, paths] { if (ctx.openConverter) ctx.openConverter (paths); });
    menu.addItem (paths.size() == 1 ? T ("Buscar la letra en Internet (LRCLIB)") : T ("Buscar la letra de las ") + juce::String (paths.size()) + T (" canciones en Internet"),
                  ctx.fetchLyrics != nullptr, false, [this, paths] { ctx.fetchLyrics (paths); });
    if (paths.size() == 1 && ctx.makeLyrics) menu.addItem (T ("Crear la letra con IA (karaoke, sin Internet)…"), [this, p = paths[0]] { ctx.makeLyrics (juce::File (p)); });
    if (paths.size() == 1 && ctx.editLyrics) menu.addItem (T ("Escribir o corregir la letra…"), [this, p = paths[0]] { ctx.editLyrics (juce::File (p)); });
    if (paths.size() == 1)
    {
        const juce::File song (paths[0]);
        const auto own = Lyrics::cachedFileFor (song);
        menu.addItem (T ("Quitar la letra de esta canción"), own.existsAsFile(), false, [this, song, own]
        {
            own.deleteFile();   // solo la de TornaDJ; un .lrc tuyo junto a la canción no se toca
            ctx.marks.invalidate (song.getFullPathName());
            if (ctx.marksChanged) ctx.marksChanged();
            ctx.notify (T ("Letra quitada: ") + song.getFileNameWithoutExtension());
        });
    }
    if (paths.size() == 1 && ctx.karaokeSignUp) menu.addItem (T ("Karaoke: apuntar un cantante con esta canción…"), [this, p = paths[0]] { ctx.karaokeSignUp (juce::File (p)); });
    juce::PopupMenu stars;
    for (int s = 0; s <= 5; ++s)
        stars.addItem (s == 0 ? T ("Sin valoración") : juce::String::repeatedString (T ("★"), s), [this, paths, s]
        {
            for (const auto& p : paths) ctx.library.storeRating (juce::File (p), s);
            for (auto& a : all) if (paths.contains (a.path)) a.rating = s;
            table.repaint();
        });
    menu.addSubMenu (T ("Valoración"), stars);
    menu.addItem (T ("Preparar stems de alta calidad (Demucs)"), components::demucsExecutable().existsAsFile(), false,
                  [this, paths] { if (onPrepareStems) onPrepareStems (paths); });
    {
        // si el resultado no gustó: se borran los stems de IA guardados y se vuelven a separar
        bool any = false;
        for (const auto& pth : paths) any = any || (ctx.marks.get (pth) & MediaMarks::HqStems) != 0;
        if (any)
            menu.addItem (T ("Rehacer los stems de alta calidad"), components::demucsExecutable().existsAsFile(), false, [this, paths]
            {
                for (const auto& pth : paths) { stems::demucsCacheDir (juce::File (pth)).deleteRecursively(); ctx.marks.invalidate (pth); }
                table.repaint();
                if (onPrepareStems) onPrepareStems (paths);
            });
    }
    menu.addSeparator();
    menu.addItem (T ("Exportar la selección a USB o carpeta…"), [this, paths] { exportList (T ("Selección"), paths, 0); });
    menu.addItem (T ("Mostrar en la carpeta"), [f] { revealInFileManager (f); });
    if (source != Source::Missing)
    {
        menu.addSeparator();
        const auto n = paths.size() > 1 ? juce::String (paths.size()) + " " : juce::String();
        menu.addItem (paths.size() > 1 ? T ("Quitar estas ") + n + T ("de la biblioteca (los archivos no se tocan)   Supr")
                                       : T ("Quitar de la biblioteca (el archivo no se toca)   Supr"),
                      [this, paths] { removeSongs (paths, false); });
        menu.addItem (paths.size() > 1 ? T ("Eliminar estas ") + n + T ("del disco (a la papelera)…   Mayús+Supr")
                                       : T ("Eliminar del disco (a la papelera)…   Mayús+Supr"),
                      [this, paths] { removeSongs (paths, true); });
    }
    menu.showMenuAsync (juce::PopupMenu::Options());
}

void LibraryView::sortOrderChanged (int col, bool forwards)
{
    sortColumn = col; sortForwards = forwards;
    applyFilter();
}

juce::var LibraryView::getDragSourceDescription (const juce::SparseSet<int>& rows)
{
    if (rows.isEmpty()) return {};
    juce::StringArray paths;
    for (int i = 0; i < rows.size(); ++i)
        if (const auto* e = entryForRow (rows[i])) paths.add (e->path);
    return paths.isEmpty() ? juce::var() : juce::var ("tracks:" + paths.joinIntoString ("\n"));
}

void LibraryView::filesDropped (const juce::StringArray& files, int, int)
{
    for (const auto& path : files)
    {
        const juce::File f (path);
        if (f.isDirectory()) { addFavourite (f); return; }
    }
    if (files.size() > 0)
    {
        const auto parent = juce::File (files[0]).getParentDirectory();
        addFavourite (parent);
    }
}
} // namespace torna

namespace torna
{
// ------------------------------------------------------------------------------------------------
// Listas, historial, etiquetas y exportación
juce::StringArray LibraryView::selectedPaths() const
{
    juce::StringArray out;
    const auto rows = table.getSelectedRows();
    for (int i = 0; i < rows.size(); ++i)
        if (const auto* e = entryForRow (rows[i])) out.add (e->path);
    return out;
}

std::vector<LibEntry> LibraryView::entriesFor (const juce::StringArray& paths) const
{
    std::vector<LibEntry> out;
    for (const auto& p : paths)
    {
        LibEntry e;
        if (! ctx.library.lookup (juce::File (p), e))
        {
            bool found = false;
            for (const auto& a : all) if (a.path == p) { e = a; found = true; break; }
            if (! found) { e.path = p; e.title = juce::File (p).getFileNameWithoutExtension(); }
        }
        out.push_back (e);
    }
    return out;
}

void LibraryView::showPaths (const juce::StringArray& paths, const juce::String& label)
{
    all.clear(); visible.clear();
    sortColumn = 0;
    table.getHeader().setSortColumnId (0, true);
    table.updateContent();
    scanning = true;
    status.setText (label, juce::dontSendNotification);
    const int gen = ++generation;
    juce::Component::SafePointer<LibraryView> safe (this);
    ctx.library.describeFiles (paths, gen, [safe] (int g, std::vector<LibEntry> batch, bool finished)
    {
        if (safe == nullptr || g != safe->generation) return;
        for (auto& e : batch) safe->all.push_back (std::move (e));
        safe->scanning = ! finished;
        safe->applyFilter();
    });
    repaint();
}

void LibraryView::showPlaylist (const juce::String& name)
{
    source = Source::Playlist;
    currentList = name;
    showPaths (ctx.library.playlistPaths (name), T ("Lista «") + name + T ("»…"));
}

void LibraryView::showHistory (int index)
{
    const auto sessions = ctx.library.history();
    if (index < 0 || index >= (int) sessions.size()) return;
    source = Source::History;
    currentSession = index;
    juce::StringArray paths;
    for (const auto& it : sessions[(size_t) index].items) paths.add (it.path);
    showPaths (paths, T ("Historial…"));
}

void LibraryView::showView (int kind, const juce::String& genre)
{
    // VISTAS: recién añadidas, más sonadas, compatibles con lo que suena y por género (se calculan al momento)
    auto entries = ctx.library.allEntries();
    juce::StringArray paths;
    juce::String label;
    if (kind == 0)
    {
        std::sort (entries.begin(), entries.end(), [] (const LibEntry& a, const LibEntry& b) { return a.added > b.added; });
        const auto since = juce::Time::currentTimeMillis() - (juce::int64) 30 * 24 * 3600 * 1000;
        for (const auto& e : entries) if (e.added >= since) paths.add (e.path);
        if (paths.isEmpty()) for (size_t i = 0; i < entries.size() && i < 100; ++i) paths.add (entries[i].path);   // si no hay de este mes, las 100 últimas
        label = T ("Recién añadidas…");
    }
    else if (kind == 1)
    {
        std::sort (entries.begin(), entries.end(), [] (const LibEntry& a, const LibEntry& b) { return a.playCount != b.playCount ? a.playCount > b.playCount : a.lastPlayed > b.lastPlayed; });
        for (const auto& e : entries) if (e.playCount > 0 && paths.size() < 200) paths.add (e.path);
        label = T ("Las más sonadas…");
    }
    else if (kind == 2)
    {
        // la que suena (o la cargada) en el plato principal: misma tonalidad o vecinas en la rueda de Camelot, BPM parecido
        TrackData::Ptr ref;
        for (int d = 0; d < kNumDecks && ref == nullptr; ++d)
            if (auto t = ctx.engine.getTrack (d); t != nullptr && ctx.engine.state (d).playing.load()) ref = t;
        for (int d = 0; d < kNumDecks && ref == nullptr; ++d) if (auto t = ctx.engine.getTrack (d)) ref = t;
        if (ref == nullptr) { ctx.notify (T ("Carga o pon a sonar una canción: «Compatibles» busca las que mezclan bien con ella")); return; }
        const int k = ref->analysis.key;
        const double bpm = ref->analysis.bpm;
        auto keyOk = [k] (int other)
        {
            if (k < 0 || other < 0) return k < 0;   // sin tonalidad conocida: solo cuenta el BPM
            const auto a = keyCamelot (k), b = keyCamelot (other);
            const int na = a.getIntValue(), nb = b.getIntValue();
            const bool sameLetter = a.getLastCharacter() == b.getLastCharacter();
            const int dn = std::abs (na - nb);
            return (sameLetter && (dn == 0 || dn == 1 || dn == 11)) || (! sameLetter && na == nb);
        };
        auto bpmOk = [bpm] (double other)
        {
            if (bpm <= 0 || other <= 0) return bpm <= 0;
            for (double f : { 1.0, 2.0, 0.5 }) if (std::abs (other * f - bpm) / bpm <= 0.06) return true;
            return false;
        };
        const auto refPath = ref->file.getFullPathName();
        for (const auto& e : entries)
            if (e.path != refPath && e.analyzed && keyOk (e.analysis.key) && bpmOk (e.analysis.bpm)) paths.add (e.path);
        label = T ("Compatibles con «") + ref->file.getFileNameWithoutExtension() + T ("» (tonalidad vecina y BPM ±6 %)…");
    }
    else
    {
        for (const auto& e : entries)
            if ((genre.isEmpty() && e.genre.trim().isEmpty()) || (genre.isNotEmpty() && e.genre.trim().equalsIgnoreCase (genre))) paths.add (e.path);
        label = (genre.isEmpty() ? T ("Sin género") : T ("Género «") + genre + T ("»")) + T ("…");
    }
    source = Source::History;   // una lista de solo lectura, como un periodo del historial
    currentSession = -1;
    showPaths (paths, label);
}

void LibraryView::showHistoryPeriod (int year, int month)
{
    const auto sessions = ctx.library.history();
    source = Source::History;
    currentSession = -1;
    juce::StringArray paths;
    for (const auto& se : sessions)
    {
        const auto t = juce::Time (se.start);
        if (t.getYear() != year || (month >= 0 && t.getMonth() != month)) continue;
        for (const auto& it : se.items) paths.add (it.path);
    }
    showPaths (paths, T ("Historial…"));
}

void LibraryView::newPlaylistDialog (const juce::StringArray& initialPaths)
{
    auto* w = new juce::AlertWindow (T ("Nueva lista"), T ("Nombre de la lista:"), juce::MessageBoxIconType::NoIcon, this);
    w->addTextEditor ("name", T ("Mi lista"));
    w->addButton ("Crear", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Cancelar", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    juce::Component::SafePointer<LibraryView> safe (this);
    w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w, initialPaths] (int r)
    {
        if (r != 1 || safe == nullptr) return;
        const auto name = w->getTextEditorContents ("name").trim();
        if (! safe->ctx.library.createPlaylist (name)) { safe->ctx.notify (T ("Ya existe una lista con ese nombre o el nombre está vacío")); return; }
        if (! initialPaths.isEmpty()) safe->ctx.library.addToPlaylist (name, initialPaths);
        safe->rebuildTree();
        safe->showPlaylist (name);
    }), true);
}

void LibraryView::editMyTags (const juce::StringArray& paths)
{
    juce::String current;
    for (const auto& a : all) if (paths.size() > 0 && a.path == paths[0]) current = a.tags;
    const auto known = ctx.library.allTags();
    auto* w = new juce::AlertWindow (T ("Mis etiquetas"),
                                     T ("Separadas por comas. Sirven para buscar y para las listas inteligentes («boda», «lenta», «hora loca», «infantil»…).")
                                         + (known.isEmpty() ? juce::String() : T ("\n\nYa usas: ") + known.joinIntoString (", ")),
                                     juce::MessageBoxIconType::NoIcon, this);
    w->addTextEditor ("t", current, paths.size() == 1 ? T ("Etiquetas:") : T ("Etiquetas (para las ") + juce::String (paths.size()) + T (" canciones):"));
    w->addButton (T ("Guardar"), 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton (T ("Cancelar"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
    juce::Component::SafePointer<LibraryView> safe (this);
    w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w, paths] (int r)
    {
        if (r != 1 || safe == nullptr) return;
        const auto t = splitTags (w->getTextEditorContents ("t")).joinIntoString (", ");
        for (const auto& p : paths) safe->ctx.library.storeTags (juce::File (p), t);
        for (auto& a : safe->all) if (paths.contains (a.path)) a.tags = t;
        safe->table.repaint();
        safe->ctx.notify (t.isEmpty() ? T ("Etiquetas quitadas") : T ("Etiquetas: ") + t);
    }), true);
}

namespace
{
// Editor de lista inteligente: dos columnas que caben en pantallas pequeñas (antes era una ventana de
// aviso con 15 campos uno debajo de otro, más alta que muchas pantallas)
class SmartListEditor : public juce::Component
{
public:
    std::function<void (bool save)> onDone;
    juce::OwnedArray<juce::TextEditor> eds;
    juce::OwnedArray<juce::ComboBox> combos;
    std::map<juce::String, juce::Component*> byId;
    std::vector<std::pair<juce::String, juce::Component*>> fields;   // etiqueta, control (en orden)
    juce::TextButton ok { T ("Guardar") }, cancel { T ("Cancelar") };
    juce::String intro;

    juce::TextEditor& text (const juce::String& id, const juce::String& label, const juce::String& value, const juce::String& hint = {})
    {
        auto* e = eds.add (new juce::TextEditor());
        e->setText (value, false);
        if (hint.isNotEmpty()) e->setTextToShowWhenEmpty (hint, colours::dim);
        addAndMakeVisible (e); byId[id] = e; fields.push_back ({ label, e });
        return *e;
    }
    juce::ComboBox& combo (const juce::String& id, const juce::String& label, const juce::StringArray& items, int sel)
    {
        auto* c = combos.add (new juce::ComboBox());
        c->addItemList (items, 1); c->setSelectedItemIndex (sel, juce::dontSendNotification);
        addAndMakeVisible (c); byId[id] = c; fields.push_back ({ label, c });
        return *c;
    }
    juce::String get (const juce::String& id) const { if (auto* e = dynamic_cast<juce::TextEditor*> (byId.at (id))) return e->getText(); return {}; }
    int sel (const juce::String& id) const { if (auto* c = dynamic_cast<juce::ComboBox*> (byId.at (id))) return c->getSelectedItemIndex(); return 0; }

    SmartListEditor()
    {
        ok.onClick = [this] { if (onDone) onDone (true); };
        cancel.onClick = [this] { if (onDone) onDone (false); };
        setAccent (ok, colours::loop);
        addAndMakeVisible (ok); addAndMakeVisible (cancel);
    }
    int rowsNeeded() const { return ((int) fields.size() + 1) / 2; }
    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        g.setColour (colours::dim); g.setFont (uiFont (13.0f));
        g.drawFittedText (intro, 20, 12, getWidth() - 40, 34, juce::Justification::topLeft, 2);
        g.setFont (uiFont (12.0f));
        for (auto& [lab, comp] : fields) g.drawText (lab, comp->getX(), comp->getY() - 18, comp->getWidth(), 16, juce::Justification::bottomLeft);
    }
    void resized() override
    {
        const int colW = (getWidth() - 60) / 2, rowH = 54;
        for (size_t i = 0; i < fields.size(); ++i)
        {
            const int col = (int) i % 2, row = (int) i / 2;
            fields[i].second->setBounds (20 + col * (colW + 20), 70 + row * rowH, colW, 28);
        }
        ok.setBounds (getWidth() - 150, getHeight() - 48, 130, 32);
        cancel.setBounds (getWidth() - 290, getHeight() - 48, 130, 32);
    }
};
} // namespace

void LibraryView::smartListDialog (const juce::String& existing)
{
    SmartRule rule;
    for (const auto& p : ctx.library.playlists()) if (p.name == existing) rule = p.rule;
    auto* ed = new SmartListEditor();
    ed->intro = T ("Se llena sola con todas las canciones analizadas que cumplan las condiciones. Deja vacío lo que no te importe.");
    ed->text ("name", T ("Nombre"), existing.isEmpty() ? T ("House 120-126") : existing);
    ed->text ("text", T ("Contiene el texto"), rule.text, T ("título, artista o álbum"));
    ed->text ("genre", T ("Género contiene"), rule.genre, T ("salsa, house…"));
    ed->text ("tags", T ("Con las etiquetas (separadas por comas)"), rule.tags, T ("boda, apertura…"));
    ed->text ("min", T ("BPM mínimo"), rule.bpmMin > 0 ? juce::String (rule.bpmMin) : juce::String());
    ed->text ("max", T ("BPM máximo"), rule.bpmMax > 0 ? juce::String (rule.bpmMax) : juce::String());
    ed->text ("key", T ("Tono Camelot (por ejemplo 8A)"), rule.key >= 0 ? keyCamelot (rule.key) : juce::String());
    ed->combo ("compat", T ("Tonos"), { T ("Incluir tonos compatibles"), T ("Solo ese tono exacto") }, rule.compatibleKeys ? 0 : 1);
    ed->text ("emin", T ("Energía mínima (1-10)"), rule.energyMin > 0 ? juce::String (rule.energyMin, 1) : juce::String());
    ed->text ("emax", T ("Energía máxima (1-10)"), rule.energyMax > 0 ? juce::String (rule.energyMax, 1) : juce::String());
    ed->combo ("rating", T ("Valoración"), { T ("Cualquier valoración"), T ("★ o más"), T ("★★ o más"), T ("★★★ o más"), T ("★★★★ o más"), T ("★★★★★") }, rule.minRating);
    ed->text ("days", T ("Que no haya sonado en los últimos … días"), rule.notPlayedDays > 0 ? juce::String (rule.notPlayedDays) : juce::String());
    ed->combo ("lyr", T ("Letra"), { T ("Con o sin letra"), T ("Solo con letra sincronizada"), T ("Solo sin letra") }, rule.lyrics);
    ed->combo ("health", T ("Salud del archivo"), { T ("Da igual"), T ("Solo con problemas (para cambiar)"), T ("Solo sanas"), T ("Solo sin revisar") }, rule.health);
    ed->combo ("lic", T ("Licencia"), { T ("Da igual"), T ("Solo música libre (Creative Commons)"), T ("Solo libre para eventos pagados (sin «NC»)"), T ("Solo sin licencia libre") }, rule.license);
    ed->combo ("ai", T ("Stems de IA"), { T ("Con o sin stems de IA"), T ("Solo con stems de IA (karaoke de calidad)"), T ("Solo sin stems de IA") }, rule.aiStems);
    const int h = 70 + ed->rowsNeeded() * 54 + 70;
    ed->setSize (720, h);

    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned (ed);
    o.dialogTitle = existing.isEmpty() ? T ("Nueva lista inteligente") : T ("Editar lista inteligente");
    o.dialogBackgroundColour = colours::panel;
    o.componentToCentreAround = this;
    o.useNativeTitleBar = false;
    o.resizable = true;
    auto* dw = launchWithAllButtons (o);
    if (dw == nullptr) return;
    // si la pantalla es baja, la ventana se ajusta a ella
    if (auto* disp = juce::Desktop::getInstance().getDisplays().getDisplayForRect (getScreenBounds()))
        if (dw->getHeight() > disp->userArea.getHeight() - 40) dw->setSize (dw->getWidth(), disp->userArea.getHeight() - 40);
    juce::Component::SafePointer<LibraryView> safe (this);
    juce::Component::SafePointer<juce::DialogWindow> win (dw);
    ed->onDone = [safe, ed, win, existing] (bool save)
    {
        if (save && safe != nullptr)
        {
            SmartRule nr;
            nr.text = ed->get ("text").trim();
            nr.genre = ed->get ("genre").trim();
            nr.bpmMin = ed->get ("min").replaceCharacter (',', '.').getDoubleValue();
            nr.bpmMax = ed->get ("max").replaceCharacter (',', '.').getDoubleValue();
            nr.compatibleKeys = ed->sel ("compat") == 0;
            nr.minRating = ed->sel ("rating");
            nr.energyMin = (float) juce::jlimit (0.0, 10.0, ed->get ("emin").replaceCharacter (',', '.').getDoubleValue());
            nr.energyMax = (float) juce::jlimit (0.0, 10.0, ed->get ("emax").replaceCharacter (',', '.').getDoubleValue());
            nr.lyrics = ed->sel ("lyr");
            nr.aiStems = ed->sel ("ai");
            nr.health = ed->sel ("health");
            nr.license = ed->sel ("lic");
            nr.tags = splitTags (ed->get ("tags")).joinIntoString (", ");
            nr.notPlayedDays = juce::jmax (0, ed->get ("days").getIntValue());
            const auto k = ed->get ("key").trim().toUpperCase();
            for (int i = 0; i < 24; ++i) if (k.isNotEmpty() && (keyCamelot (i) == k || keyName (i).equalsIgnoreCase (k))) nr.key = i;
            const auto name = ed->get ("name").trim();
            if (existing.isEmpty())
            {
                if (! safe->ctx.library.createPlaylist (name, true, nr)) { safe->ctx.notify (T ("Ya existe una lista con ese nombre o el nombre está vacío")); return; }
            }
            else
            {
                safe->ctx.library.setSmartRule (existing, nr);
                if (name != existing) safe->ctx.library.renamePlaylist (existing, name);
            }
            safe->rebuildTree();
            safe->showPlaylist (name);
        }
        if (win != nullptr) ToolDialog::closeLater (win.getComponent());
    };
}

void LibraryView::playlistMenu (const juce::String& name)
{
    bool smart = false;
    for (const auto& p : ctx.library.playlists()) if (p.name == name) smart = p.smart;
    juce::PopupMenu m;
    const auto paths = ctx.library.playlistPaths (name);
    m.addItem (T ("Automix con esta lista"), [this, paths] { if (onAutomixPaths) onAutomixPaths (paths, true); });
    m.addItem (T ("Añadir la lista a la cola de automix"), [this, paths] { if (onAutomixPaths) onAutomixPaths (paths, false); });
    m.addSeparator();
    m.addSubMenu (T ("Exportar a USB o grabar CD"), exportMenu (name, paths));
    if (ctx.checkHealth) m.addItem (T ("Revisar la salud de esta lista"), ! paths.isEmpty(), false, [this, name, paths] { ctx.checkHealth (paths, T ("«") + name + T ("»")); });
    m.addItem (T ("Preparar stems de alta calidad (Demucs)"), components::demucsExecutable().existsAsFile(), false,
               [this, paths] { if (onPrepareStems) onPrepareStems (paths); });
    m.addItem (T ("Buscar la letra de toda la lista en Internet"), ctx.fetchLyrics != nullptr, false, [this, paths] { ctx.fetchLyrics (paths); });
    m.addSeparator();
    if (name == kTray)
    {
        // la bandeja no se renombra ni se borra: solo se vacía
        m.addItem (T ("Vaciar la bandeja"), ! paths.isEmpty(), false, [this]
        {
            ctx.library.deletePlaylist (kTray); ctx.library.createPlaylist (kTray);
            if (source == Source::Playlist && currentList == kTray) showPlaylist (kTray);
        });
        m.addItem (T ("Guardarla como lista nueva…"), ! paths.isEmpty(), false, [this, paths] { newPlaylistDialog (paths); });
        m.showMenuAsync ({});
        return;
    }
    if (smart) m.addItem (T ("Editar condiciones…"), [this, name] { smartListDialog (name); });
    m.addItem (T ("Renombrar…"), [this, name]
    {
        auto* w = new juce::AlertWindow (T ("Renombrar lista"), {}, juce::MessageBoxIconType::NoIcon, this);
        w->addTextEditor ("name", name);
        w->addButton ("Aceptar", 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton ("Cancelar", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        juce::Component::SafePointer<LibraryView> safe (this);
        w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w, name] (int r)
        {
            if (r == 1 && safe != nullptr) { safe->ctx.library.renamePlaylist (name, w->getTextEditorContents ("name")); safe->rebuildTree(); }
        }), true);
    });
    m.addItem (T ("Borrar la lista (no borra las canciones)"), [this, name]
    {
        ctx.library.deletePlaylist (name);
        rebuildTree();
        if (source == Source::Playlist && currentList == name) showFolder (currentFolder);
    });
    m.showMenuAsync ({});
}

void LibraryView::sessionMenu (int index)
{
    const auto sessions = ctx.library.history();
    if (index < 0 || index >= (int) sessions.size()) return;
    juce::StringArray paths;
    for (const auto& it : sessions[(size_t) index].items) paths.add (it.path);
    const auto label = T ("Sesión ") + juce::Time (sessions[(size_t) index].start).formatted ("%Y-%m-%d %H-%M");
    juce::PopupMenu m;
    m.addItem (T ("Guardar como lista"), [this, paths, label]
    {
        if (ctx.library.createPlaylist (label)) { ctx.library.addToPlaylist (label, paths); rebuildTree(); showPlaylist (label); }
    });
    m.addSubMenu (T ("Exportar a USB o grabar CD"), exportMenu (label, paths));
    m.addItem (T ("Copiar la lista de canciones (para redes)"), [sessions, index]
    {
        juce::String txt;
        int n = 0;
        for (const auto& it : sessions[(size_t) index].items)
            txt << ++n << ". " << (it.artist.isNotEmpty() ? it.artist + " - " : juce::String()) << it.title << "\n";
        juce::SystemClipboard::copyTextToClipboard (txt);
    });
    m.showMenuAsync ({});
}

juce::PopupMenu LibraryView::exportMenu (const juce::String& title, const juce::StringArray& paths)
{
    // las mismas opciones en todas partes: listas, selección, cola del automix y Herramientas
    juce::PopupMenu m;
    const auto n = juce::String (paths.size());
    m.addItem (T ("Copiar a una memoria USB o carpeta… (") + n + ")", [this, title, paths] { exportList (title, paths, 0); });
    m.addItem (T ("Grabar CD de audio (hasta 80 minutos, suena en cualquier equipo)…"), [this, title, paths] { exportList (title, paths, 1); });
    m.addItem (T ("Grabar CD de MP3 (unas 150 canciones por disco)…"), [this, title, paths] { exportList (title, paths, 3); });
    m.addItem (T ("Grabar CD/DVD de datos con los archivos originales…"), [this, title, paths] { exportList (title, paths, 2); });
    m.addSeparator();
    m.addItem (T ("Lista de canciones en texto (.txt), para Excel (.csv) o como lista M3U… (") + n + ")", ! paths.isEmpty(), false,
               [this, title, paths] { exportSongList (title, paths); });
    // créditos de la música libre (CC BY obliga a citar al artista: para la descripción de una mezcla, un vídeo o el programa del evento)
    int free = 0;
    for (const auto& e : entriesFor (paths)) free += e.license.isNotEmpty() ? 1 : 0;
    m.addSeparator();
    m.addItem (T ("Créditos de la música libre (") + juce::String (free) + T (" con licencia)…"), free > 0, false, [this, title, paths] { exportCredits (title, paths); });
    return m;
}

juce::String LibraryView::creditsText (const juce::String& title, const juce::StringArray& paths) const
{
    juce::String out, nc;
    int n = 0;
    out << T ("Música de «") << title << T ("» con licencia libre (Creative Commons)\n\n");
    for (const auto& e : entriesFor (paths))
    {
        if (e.license.isEmpty()) continue;
        auto line = Library::readAttribution (juce::File (e.path));
        if (line.isEmpty()) line = "\"" + e.title + "\" - " + e.artist + T (" · Licencia: ") + e.license;
        out << "- " << line << "\n";
        ++n;
        if (! e.licenseCommercialOk()) nc << "- " << e.artist << " - " << e.title << "\n";
    }
    out << "\n" << n << T (" canciones. Texto preparado por TornaDJ para la descripción de la mezcla, del vídeo o del programa del evento.\n");
    if (nc.isNotEmpty()) out << T ("\nAtención: estas son «no comerciales» (NC) y no sirven para un evento pagado sin permiso del artista:\n") << nc;
    return out;
}

void LibraryView::exportSongList (const juce::String& title, const juce::StringArray& paths)
{
    // .txt: «Artista - Título (3:45)» numerado · .csv: columnas para Excel o LibreOffice · .m3u: lista para otros reproductores
    const auto safeTitle = title.replaceCharacters ("/\\:*?\"<>|", "---------").trim();
    chooser = std::make_unique<juce::FileChooser> (T ("Guardar la lista de canciones (elige .txt, .csv o .m3u al final del nombre)"),
        juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile (T ("Canciones - ") + (safeTitle.isNotEmpty() ? safeTitle : T ("TornaDJ")) + ".txt"),
        "*.txt;*.csv;*.m3u;*.m3u8");
    const auto entries = entriesFor (paths);
    juce::Component::SafePointer<LibraryView> safe (this);
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting, [safe, entries, title] (const juce::FileChooser& fc)
    {
        if (safe == nullptr) return;
        auto f = fc.getResult();
        if (f == juce::File()) return;
        const auto ext = f.getFileExtension().toLowerCase();
        auto dur = [] (double s) { const int t = juce::roundToInt (s); return t <= 0 ? juce::String() : juce::String (t / 60) + ":" + juce::String (t % 60).paddedLeft ('0', 2); };
        auto csv = [] (juce::String v) { return "\"" + v.replace ("\"", "\"\"") + "\""; };
        juce::String out;
        if (ext == ".csv")
        {
            out << juce::String::charToString ((juce::juce_wchar) 0xFEFF);   // para que Excel lea bien las tildes
            out << T ("N.º;Artista;Título;Álbum;Género;Año;Duración;BPM;Tono;Archivo\n");
            int i = 0;
            for (const auto& e : entries)
                out << ++i << ";" << csv (e.artist) << ";" << csv (e.title.isNotEmpty() ? e.title : juce::File (e.path).getFileNameWithoutExtension()) << ";"
                    << csv (e.album) << ";" << csv (e.genre) << ";" << e.year << ";" << dur (e.duration) << ";"
                    << (e.analysis.bpm > 0 ? juce::String (e.analysis.bpm, 1) : juce::String()) << ";" << csv (e.analysis.key >= 0 ? keyName (e.analysis.key) : juce::String()) << ";" << csv (e.path) << "\n";
        }
        else if (ext == ".m3u" || ext == ".m3u8")
        {
            out << "#EXTM3U\n";
            for (const auto& e : entries)
                out << "#EXTINF:" << juce::roundToInt (e.duration) << "," << e.artist << " - " << e.title << "\n" << e.path << "\n";
        }
        else
        {
            if (f.getFileExtension().isEmpty()) f = f.withFileExtension (".txt");
            out << title << T ("  ·  ") << (int) entries.size() << T (" canciones\n\n");
            int i = 0;
            for (const auto& e : entries)
            {
                const auto name = e.title.isNotEmpty() ? e.title : juce::File (e.path).getFileNameWithoutExtension();
                const auto d = dur (e.duration);
                out << ++i << ". " << (e.artist.isNotEmpty() ? e.artist + " - " : juce::String()) << name << (d.isNotEmpty() ? " (" + d + ")" : juce::String()) << "\n";
            }
        }
        if (f.replaceWithText (out, false, false, ext == ".m3u" ? "\n" : "\r\n"))
        {
            safe->ctx.notify (juce::String ((int) entries.size()) + T (" canciones guardadas en ") + f.getFileName());
            revealInFileManager (f);
        }
        else safe->ctx.notify (T ("No se pudo guardar en ") + f.getFullPathName());
    });
}

void LibraryView::exportCredits (const juce::String& title, const juce::StringArray& paths)
{
    const auto text = creditsText (title, paths);
    juce::SystemClipboard::copyTextToClipboard (text);
    chooser = std::make_unique<juce::FileChooser> (T ("Guardar los créditos"),
        juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile (T ("Créditos - ") + title.replaceCharacters ("/\\:", "---") + ".txt"), "*.txt");
    juce::Component::SafePointer<LibraryView> safe (this);
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting, [safe, text] (const juce::FileChooser& fc)
    {
        if (safe == nullptr) return;
        if (fc.getResult() != juce::File() && fc.getResult().replaceWithText (text, false, false, "\n"))
            safe->ctx.notify (T ("Créditos guardados (y copiados: pégalos donde quieras)"));
        else safe->ctx.notify (T ("Créditos copiados: pégalos en la descripción de tu mezcla"));
    });
}

void LibraryView::exportList (const juce::String& title, const juce::StringArray& paths, int what)
{
    if (paths.isEmpty()) { ctx.notify (T ("La lista está vacía")); return; }
    const auto tracks = entriesFor (paths);
    juce::Component::SafePointer<LibraryView> safe (this);
    auto progress = [safe] (const juce::String& m) { if (safe != nullptr) safe->status.setText (m, juce::dontSendNotification); };
    auto done = [safe] (bool, const juce::String& m) { if (safe != nullptr) { safe->ctx.notify (m); safe->applyFilter(); } };
    if (what == 0)
    {
        chooser = std::make_unique<juce::FileChooser> (T ("Elige la memoria USB o la carpeta de destino"),
                                                       juce::File ("/run/media").isDirectory() ? juce::File ("/run/media") : juce::File ("/media"));
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
            [title, tracks, progress, done] (const juce::FileChooser& fc)
            {
                if (fc.getResult().isDirectory()) exporter::toFolder (title, tracks, fc.getResult(), progress, done);
            });
        return;
    }
    const auto mode = what == 1 ? exporter::CdMode::Audio : what == 3 ? exporter::CdMode::Mp3 : exporter::CdMode::Data;
    const auto missing = exporter::missingBurnTools (mode);
    if (missing.isNotEmpty())
    {
        juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, T ("Faltan las herramientas de grabación"),
            T ("Para grabar discos TornaDJ usa las herramientas libres cdrskin y xorriso. ¿Instalarlas ahora? (pedirá tu contraseña)"),
            "Instalar", "Cancelar", this, juce::ModalCallbackFunction::create ([safe] (int r)
            {
                if (r != 1 || safe == nullptr) return;
                components::sharedInstaller().start (components::Installer::Task::InstallBurnTools, {},
                    [safe] (bool, const juce::String& s) { if (safe != nullptr) safe->ctx.notify (s + T (" Vuelve a pulsar grabar.")); });
            }));
        return;
    }
    const auto drives = exporter::opticalDrives();
    if (drives.isEmpty()) { ctx.notify (T ("No se encontró ninguna grabadora de CD/DVD conectada")); return; }
    juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, what == 1 ? T ("Grabar CD de audio") : what == 3 ? T ("Grabar CD de MP3") : T ("Grabar disco de datos"),
        T ("Introduce un disco grabable vacío en ") + drives[0] + T (" y pulsa Grabar.\n\n") + juce::String ((int) tracks.size()) + T (" canciones de «") + title + T ("»."),
        "Grabar", "Cancelar", this, juce::ModalCallbackFunction::create ([=] (int r)
        {
            if (r == 1) exporter::burnCd (mode, title, tracks, drives[0], progress, done);
        }));
}

void LibraryView::burnMix (const juce::File& f)
{
    const auto missing = exporter::missingBurnTools (exporter::CdMode::Audio);
    if (missing.isNotEmpty()) { exportList (f.getFileNameWithoutExtension(), { f.getFullPathName() }, 1); return; }   // ofrece instalarlas
    const auto drives = exporter::opticalDrives();
    if (drives.isEmpty()) { ctx.notify (T ("No se encontró ninguna grabadora de CD/DVD conectada")); return; }
    const bool hasCue = f.withFileExtension ("cue").existsAsFile();
    auto* w = new juce::AlertWindow (T ("Grabar la mezcla en CD"),
        T ("Una mezcla continua se graba como CD de audio de varias pistas, sin silencios entre ellas: suena seguida y además se puede saltar de pista.\n\n")
        + (hasCue ? T ("Las pistas serán las canciones anotadas al grabar (") + f.withFileExtension ("cue").getFileName() + ").\n"
                  : T ("Esta grabación no tiene lista de canciones (.cue): se pondrá un corte cada tantos minutos, en el momento más tranquilo.\n"))
        + T ("Introduce un CD-R vacío en ") + drives[0] + T ("."), juce::MessageBoxIconType::QuestionIcon, this);
    if (! hasCue) w->addComboBox ("every", { T ("Cada 3 minutos"), T ("Cada 4 minutos"), T ("Cada 5 minutos"), T ("Cada 8 minutos") }, T ("Pistas:"));
    if (! hasCue) w->getComboBoxComponent ("every")->setSelectedItemIndex (2);
    w->addButton ("Grabar", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Cancelar", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    juce::Component::SafePointer<LibraryView> safe (this);
    w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w, f, hasCue, drive = drives[0]] (int r)
    {
        if (r != 1 || safe == nullptr) return;
        const double mins[] = { 3, 4, 5, 8 };
        const double every = hasCue ? 5.0 : mins[juce::jlimit (0, 3, w->getComboBoxComponent ("every")->getSelectedItemIndex())];
        auto progress = [safe] (const juce::String& m) { if (safe != nullptr) safe->status.setText (m, juce::dontSendNotification); };
        auto done = [safe] (bool, const juce::String& m) { if (safe != nullptr) { safe->ctx.notify (m); safe->applyFilter(); } };
        exporter::burnMixCd (f, drive, every, progress, done);
    }), true);
}

namespace
{
/** Carátula dentro del editor de etiquetas: vista previa, elegir una imagen o quitarla. */
class CoverEditor : public juce::Component
{
public:
    explicit CoverEditor (const juce::File& song) : file (song)
    {
        // la carátula se lee en segundo plano (FFmpeg tarda ~1 s en arrancar en Windows y congelaba la ventana)
        {
            juce::Component::SafePointer<CoverEditor> safe (this);
            launchBackground ([safe, song]
            {
                auto img = ffmpeg::readCover (song);
                juce::MessageManager::callAsync ([safe, img]
                {
                    if (safe == nullptr || safe->changed) return;   // si ya eligió otra, no se pisa
                    safe->current = img;
                    if (img.isValid())
                        safe->info = juce::String (img.getWidth()) + T ("×") + juce::String (img.getHeight()) + " px"
                                     + (ffmpeg::supportsEmbeddedCover (safe->file) ? juce::String() : T (" · en este formato se guarda como imagen al lado"));
                    safe->repaint();
                });
            }, 4);
        }
        choose.setButtonText (T ("Elegir imagen…"));
        remove.setButtonText (T ("Quitar carátula"));
        choose.onClick = [this]
        {
            chooser = std::make_unique<juce::FileChooser> (T ("Imagen para la carátula"), file.getParentDirectory(), "*.jpg;*.jpeg;*.png;*.gif;*.bmp;*.webp");
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& fc)
            {
                const auto f = fc.getResult();
                if (! f.existsAsFile()) return;
                auto im = juce::ImageFileFormat::loadFrom (f);
                if (! im.isValid()) { info = T ("No se pudo abrir esa imagen (prueba con JPG o PNG)"); repaint(); return; }
                current = im; changed = true; removed = false;
                info = juce::String (im.getWidth()) + T ("×") + juce::String (im.getHeight()) + " px";
                repaint();
            });
        };
        remove.onClick = [this] { current = {}; removed = true; changed = true; info = T ("Se quitará al guardar"); repaint(); };
        addAndMakeVisible (choose); addAndMakeVisible (remove);
        if (current.isValid()) info = juce::String (current.getWidth()) + T ("×") + juce::String (current.getHeight()) + " px";
        else info = T ("Sin carátula");
        if (! ffmpeg::supportsEmbeddedCover (song)) info += T (" · en este formato se guarda como imagen al lado");
        setSize (420, 130);
    }
    void paint (juce::Graphics& g) override
    {
        auto r = juce::Rectangle<int> (0, 4, 120, 120);
        g.setColour (colours::well);
        g.fillRoundedRectangle (r.toFloat(), 6.0f);
        if (current.isValid()) g.drawImageWithin (current, r.getX(), r.getY(), r.getWidth(), r.getHeight(), juce::RectanglePlacement::centred);
        else { g.setColour (colours::dim); g.setFont (uiFont (30.0f)); g.drawText (T ("♪"), r, juce::Justification::centred); }
        g.setColour (colours::dim);
        g.setFont (uiFont (11.5f));
        g.drawFittedText (T ("Carátula del álbum\n") + info, 132, 70, getWidth() - 134, 54, juce::Justification::topLeft, 3);
    }
    void resized() override
    {
        choose.setBounds (132, 6, 140, 26); remove.setBounds (132, 38, 140, 26);
        identifyBtn.setBounds (280, 6, getWidth() - 282, 26);
    }
    /** Botón «Identificar…» (solo con una canción): rellena los campos y la carátula. */
    void enableIdentify (std::function<void()> fn)
    {
        identifyBtn.setButtonText (T ("Identificar en Internet…"));
        identifyBtn.setTooltip (T ("Busca título, artista, álbum, año y portada en MusicBrainz, o reconoce la canción por el sonido"));
        identifyBtn.onClick = std::move (fn);
        addAndMakeVisible (identifyBtn);
    }
    void setCover (const juce::Image& im) { current = im; changed = true; removed = false; info = juce::String (im.getWidth()) + T ("×") + juce::String (im.getHeight()) + T (" px · de Internet"); repaint(); }
    juce::TextButton identifyBtn;
    juce::Image current;
    bool changed = false, removed = false;
private:
    juce::File file;
    juce::TextButton choose, remove;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::String info;
};
}

void LibraryView::exportStems (const juce::StringArray& paths)
{
    if (paths.isEmpty()) return;
    auto* w = new juce::AlertWindow (T ("Exportar stems"), paths.size() == 1 ? juce::File (paths[0]).getFileName() : juce::String (paths.size()) + T (" canciones"),
                                     juce::MessageBoxIconType::NoIcon, this);
    w->addComboBox ("what", { T ("Acapella e instrumental"), T ("Las 4 partes: voz, batería, bajo y melodía"), T ("Todo: acapella, instrumental y las 4 partes"),
                              T ("Solo el acapella (la voz)"), T ("Solo el instrumental (sin voz)") }, T ("Qué guardar"));
    w->addComboBox ("fmt", { T ("WAV 24 bits"), T ("FLAC 24 bits (ocupa la mitad)") }, T ("Formato"));
    const bool dm = stems::findDemucs().existsAsFile();
    w->addTextBlock (dm ? T ("Se separa con IA (Demucs), calidad de estudio. Se guardan en Música/TornaDJ Stems.")
                        : T ("Se separa con la separación propia (Demucs no está instalado: Ajustes → Componentes). Se guardan en Música/TornaDJ Stems."));
    w->addButton (T ("Exportar"), 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton (T ("Cancelar"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
    juce::Component::SafePointer<LibraryView> safe (this);
    w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w, paths] (int r)
    {
        if (r != 1 || safe == nullptr) return;
        stemexport::Options o;
        const int what = w->getComboBoxComponent ("what")->getSelectedItemIndex();
        o.acapella = what == 0 || what == 2 || what == 3;
        o.instrumental = what == 0 || what == 2 || what == 4;
        o.drums = o.bass = o.melody = what == 1 || what == 2;
        o.flac = w->getComboBoxComponent ("fmt")->getSelectedItemIndex() == 1;
        safe->ctx.notify (T ("Exportando stems… (sigue trabajando, te aviso al terminar)"));
        launchBackground ([safe, paths, o]
        {
            std::atomic<bool> cancel { false };
            int done = 0; juce::String lastErr; juce::File folder;
            for (int i = 0; i < paths.size(); ++i)
            {
                juce::StringArray written; juce::String err;
                const juce::File f (paths[i]);
                int lastPct = -1;
                const bool ok = stemexport::run (f, o, cancel, [&] (float p, const juce::String&)
                {
                    const int pct = (int) ((i + p) * 100.0f / (float) paths.size());
                    if (pct / 10 != lastPct / 10)
                    {
                        lastPct = pct;
                        juce::MessageManager::callAsync ([safe, pct] { if (safe != nullptr) safe->ctx.notify (T ("Exportando stems: ") + juce::String (pct) + " %"); });
                    }
                }, written, err);
                if (ok) { ++done; folder = juce::File (written[0]).getParentDirectory(); } else lastErr = err;
            }
            juce::MessageManager::callAsync ([safe, done, n = paths.size(), lastErr, folder]
            {
                if (safe == nullptr) return;
                safe->ctx.notify (done == n ? T ("Stems guardados en ") + folder.getParentDirectory().getFullPathName()
                                            : T ("Stems: ") + juce::String (done) + "/" + juce::String (n) + T (" · ") + lastErr);
                if (done > 0 && folder.isDirectory()) folder.revealToUser();
            });
        }, 12);
    }), true);
}

void LibraryView::editTags (const juce::StringArray& paths)
{
    if (paths.isEmpty()) return;
    const auto first = entriesFor ({ paths[0] })[0];
    const bool many = paths.size() > 1;
    auto* w = new juce::AlertWindow (many ? T ("Editar etiquetas de ") + juce::String (paths.size()) + T (" canciones") : T ("Editar etiquetas"),
                                     many ? T ("Los campos que dejes vacíos no se cambian.") : juce::File (paths[0]).getFileName(),
                                     juce::MessageBoxIconType::NoIcon, this);
    w->addTextEditor ("title", many ? juce::String() : first.title, T ("Título:"));
    w->addTextEditor ("artist", many ? juce::String() : first.artist, T ("Artista:"));
    w->addTextEditor ("album", many ? juce::String() : first.album, T ("Álbum:"));
    w->addTextEditor ("genre", many ? juce::String() : first.genre, T ("Género:"));
    w->addTextEditor ("year", many ? juce::String() : first.year, T ("Año:"));
    w->addTextEditor ("comment", many ? juce::String() : first.comment, T ("Comentario:"));
    // la carátula se puede poner a una canción o a varias a la vez (un álbum entero)
    auto* cover = new CoverEditor (juce::File (paths[0]));
    if (! many)
    {
        juce::Component::SafePointer<juce::AlertWindow> sw (w);
        juce::Component::SafePointer<CoverEditor> sc (cover);
        const auto song = juce::File (paths[0]);
        const double dur = first.duration;
        cover->enableIdentify ([this, sw, sc, song, dur]
        {
            if (sw == nullptr) return;
            IdentifyPanel::show (ctx, song, sw->getTextEditorContents ("artist"), sw->getTextEditorContents ("title"), dur,
                                 [sw, sc] (const identify::Candidate& c, const juce::Image& img)
            {
                if (sw == nullptr) return;
                auto set = [&] (const char* id, const juce::String& v) { if (auto* te = sw->getTextEditor (id); te != nullptr && v.isNotEmpty()) te->setText (v); };
                set ("title", c.title); set ("artist", c.artist); set ("album", c.album); set ("year", c.year); set ("genre", c.genre);
                if (sc != nullptr && img.isValid()) sc->setCover (img);
            });
        });
    }
    w->addCustomComponent (cover);
    w->addButton ("Guardar", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Cancelar", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    juce::Component::SafePointer<LibraryView> safe (this);
    w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w, paths, many, cover] (int r)
    {
        std::unique_ptr<CoverEditor> coverOwner (cover);   // AlertWindow no es dueña de los componentes añadidos
        w->removeCustomComponent (0);
        if (r != 1 || safe == nullptr) return;
        juce::File coverJpeg;
        const bool removeCover = cover->changed && cover->removed;
        if (cover->changed && ! cover->removed && cover->current.isValid())
        {
            coverJpeg = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tornadj-caratula-" + juce::String::toHexString (juce::Random::getSystemRandom().nextInt()) + ".jpg");
            if (! ffmpeg::makeCoverJpeg (cover->current, coverJpeg)) coverJpeg = juce::File();
        }
        juce::StringPairArray tags;
        auto put = [&] (const char* id, const char* key) { const auto v = w->getTextEditorContents (id).trim(); if (! many || v.isNotEmpty()) tags.set (key, v); };
        put ("title", "title"); put ("artist", "artist"); put ("album", "album");
        put ("genre", "genre"); put ("year", "date"); put ("comment", "comment");
        if (many) tags.remove ("title");   // el título no se pone igual a varias canciones
        safe->ctx.notify (T ("Guardando etiquetas…"));
        launchBackground ([safe, paths, tags, coverJpeg, removeCover]
        {
            int ok = 0; juce::String lastError;
            const juce::ScopeGuard cleanup { [coverJpeg] { coverJpeg.deleteFile(); } };
            for (const auto& p : paths)
            {
                juce::String err;
                if (ffmpeg::writeTags (juce::File (p), tags, err, coverJpeg, removeCover))
                {
                    ++ok;
                    juce::MessageManager::callAsync ([safe, p, tags]
                    {
                        if (safe == nullptr) return;
                        LibEntry e = safe->entriesFor ({ p })[0];
                        if (tags.containsKey ("title")) e.title = tags["title"];
                        if (tags.containsKey ("artist")) e.artist = tags["artist"];
                        if (tags.containsKey ("album")) e.album = tags["album"];
                        if (tags.containsKey ("genre")) e.genre = tags["genre"];
                        if (tags.containsKey ("date")) e.year = tags["date"];
                        if (tags.containsKey ("comment")) e.comment = tags["comment"];
                        safe->ctx.library.storeTags (juce::File (p), e);
                        safe->updateEntry (e);
                    });
                }
                else lastError = err;
            }
            juce::MessageManager::callAsync ([safe, ok, n = paths.size(), lastError]
            {
                if (safe != nullptr)
                    safe->ctx.notify (ok == n ? T ("Etiquetas guardadas en ") + juce::String (ok) + T (" archivo(s)")
                                              : T ("Guardadas ") + juce::String (ok) + "/" + juce::String (n) + ". " + lastError);
            });
        });
    }), true);
}
} // namespace torna

namespace torna
{
// ------------------------------------------------------------------------------------------------
void LibraryView::revealFile (const juce::String& path)
{
    search.setText ({}, juce::dontSendNotification);
    showAllLibrary();
    int row = -1;
    for (int i = 0; i < (int) visible.size(); ++i) if (all[(size_t) visible[(size_t) i]].path == path) { row = i; break; }
    if (row < 0)
    {
        // aún no está en la biblioteca (archivo suelto): se muestra solo
        showPaths ({ path }, T ("La canción de la cola"));
        return;
    }
    table.selectRow (row);
    table.scrollToEnsureRowIsOnscreen (row);
    if (! table.getHeader().isColumnVisible (15)) table.getHeader().setColumnVisible (15, true);   // que se vea su salud
}

// Toda la biblioteca, favoritas, desaparecidas
void LibraryView::showCd()
{
    if (ctx.cd == nullptr) return;
    const auto d = ctx.cd->disc();
    if (! d.present()) { showAllLibrary(); return; }
    if (d.kind == cdsource::Disc::Kind::Data)
    {
        if (! d.root.isDirectory()) { status.setText (d.note, juce::dontSendNotification); return; }
        const bool rec = recursive.getToggleState();
        recursive.setToggleState (true, juce::dontSendNotification);   // un CD de MP3 suele venir por carpetas
        showFolder (d.root, false);
        recursive.setToggleState (rec, juce::dontSendNotification);
        source = Source::Cd;
        status.setText (T ("Disco de datos «") + d.label + T ("»: estas canciones suenan desde el disco y no se guardan en la biblioteca"), juce::dontSendNotification);
        return;
    }
    source = Source::Cd;
    ++generation;
    scanning = false;
    all.clear();
    for (const auto& t : d.tracks)
    {
        LibEntry e;
        if (! ctx.library.lookupFast (t.wav.getFullPathName(), e))
        {
            e.path = t.wav.getFullPathName(); e.title = t.title; e.artist = t.artist; e.album = d.album; e.duration = t.seconds;
        }
        all.push_back (e);
    }
    sortColumn = 0;   // en el orden del disco
    applyFilter();
    status.setText (d.note.isNotEmpty() ? d.note
                                        : T ("CD de audio: ") + juce::String ((int) d.tracks.size()) + T (" pistas. Cada pista se lee del disco al cargarla (unos segundos); ")
                                          + T ("con el automix, la siguiente se lee por adelantado"),
                    juce::dontSendNotification);
}

void LibraryView::cdChanged()
{
    rebuildTree();
    const bool showing = source == Source::Cd;
    if (! showing) return;
    if (ctx.cd != nullptr && ctx.cd->disc().present()) showCd();
    else { showAllLibrary(); status.setText (T ("Se sacó el CD"), juce::dontSendNotification); }
}

void LibraryView::cdMenu()
{
    if (ctx.cd == nullptr) return;
    const auto d = ctx.cd->disc();
    juce::PopupMenu m;
    juce::StringArray paths;
    if (d.kind == cdsource::Disc::Kind::Audio) for (const auto& t : d.tracks) paths.add (t.wav.getFullPathName());
    if (d.kind == cdsource::Disc::Kind::Audio)
        m.addItem (T ("Automix con este CD (en orden)"), ! paths.isEmpty() && d.note.isEmpty(), false, [this, paths] { if (onAutomixPaths) onAutomixPaths (paths, true); });
    if (d.kind == cdsource::Disc::Kind::Data && d.root.isDirectory())
        m.addItem (T ("Automix con las canciones de este disco"), [this]
        {
            showCd();
            juce::Component::SafePointer<LibraryView> safe (this);
            // se espera a que termine de leer la lista del disco
            juce::Timer::callAfterDelay (1500, [safe]
            {
                if (safe == nullptr || safe->source != Source::Cd) return;
                juce::StringArray ps;
                for (int i : safe->visible) ps.add (safe->all[(size_t) i].path);
                if (safe->onAutomixPaths && ! ps.isEmpty()) safe->onAutomixPaths (ps, true);
            });
        });
    m.addSeparator();
    if (d.kind == cdsource::Disc::Kind::Audio)
        m.addItem (T ("Copiar este CD a mi biblioteca (Pasar un CD a música)…"), [this] { if (ctx.openRipCd) ctx.openRipCd(); });
    if (d.kind == cdsource::Disc::Kind::Data && d.root.isDirectory())
        m.addItem (T ("Copiar las canciones de este disco a mi biblioteca…"), [this] { copyDataCd(); });
    m.addSeparator();
    {
        // qué hacer al meter un CD (lo pregunta el aviso; aquí se cambia)
        const int act = ctx.props.getUserSettings()->getIntValue ("cdAction", 0);
        juce::PopupMenu w;
        const char* names[] = { "Preguntar qué hacer", "Solo reproducirlo (sin copiar nada)", "Copiarlo a mi biblioteca" };
        for (int i = 0; i < 3; ++i)
            w.addItem (T (names[i]), true, act == i, [this, i] { ctx.props.getUserSettings()->setValue ("cdAction", i); });
        m.addSubMenu (T ("Al meter un CD"), w);
    }
    m.addItem (T ("Volver a leer el disco"), [this] { if (ctx.cd != nullptr) ctx.cd->rescanNow(); });
    m.addItem (T ("Expulsar"), [this] { if (ctx.cd != nullptr) ctx.cd->eject(); });
    m.showMenuAsync ({});
}

void LibraryView::copyDataCd()
{
    if (ctx.cd == nullptr) return;
    const auto d = ctx.cd->disc();
    if (d.kind != cdsource::Disc::Kind::Data || ! d.root.isDirectory()) return;
    const auto dest = juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile (cdrip::safeName (d.label.isNotEmpty() ? d.label : juce::String ("CD")));
    const int task = ctx.tasks.begin (T ("Copiar el disco «") + d.label + T ("»"), {});
    auto* tasks = &ctx.tasks;
    juce::Component::SafePointer<LibraryView> safe (this);
    const auto root = d.root;
    launchBackground ([safe, root, dest, task, tasks]
    {
        juce::Array<juce::File> files;
        for (const auto& it : juce::RangedDirectoryIterator (root, true, "*", juce::File::findFiles))
            if (isSupportedAudioFile (it.getFile())) files.add (it.getFile());
        int done = 0, failed = 0;
        for (const auto& f : files)
        {
            const auto target = dest.getChildFile (f.getRelativePathFrom (root));
            target.getParentDirectory().createDirectory();
            if (! target.existsAsFile() && ! f.copyFileTo (target)) ++failed;
            ++done;
            const float frac = (float) done / (float) juce::jmax (1, files.size());
            juce::MessageManager::callAsync ([tasks, task, frac] { tasks->progress (task, frac); });
        }
        juce::MessageManager::callAsync ([safe, dest, task, tasks, done, failed]
        {
            tasks->end (task, juce::String (done - failed) + T (" canciones copiadas"), failed > 0);
            if (safe == nullptr) return;
            safe->addFolderQuietly (dest);
            safe->ctx.notify (juce::String (done - failed) + T (" canciones copiadas a ") + dest.getFullPathName()
                              + (failed > 0 ? T (" (") + juce::String (failed) + T (" no se pudieron copiar)") : juce::String()));
        });
    }, 10);
}

void LibraryView::showAllLibrary()
{
    source = Source::All;
    ++generation;
    all = ctx.library.allEntries();
    scanning = false;
    applyFilter();
    status.setText (juce::String ((int) all.size()) + T (" canciones en la biblioteca"), juce::dontSendNotification);
}

void LibraryView::showFavourites()
{
    source = Source::Favourites;
    ++generation;
    all.clear();
    for (auto& e : ctx.library.allEntries()) if (e.favourite) all.push_back (e);
    scanning = false;
    applyFilter();
}

void LibraryView::showMissing (const juce::StringArray& paths)
{
    source = Source::Missing;
    ++generation;
    all.clear();
    for (auto& e : ctx.library.allEntries()) if (paths.contains (e.path)) all.push_back (e);
    scanning = false;
    tree.clearSelectedItems();
    applyFilter();
    status.setText (juce::String ((int) all.size()) + T (" desaparecidas · clic derecho para quitarlas o buscarlas"), juce::dontSendNotification);
}

void LibraryView::folderMenu (const juce::File& folder, bool isRoot)
{
    juce::PopupMenu m;
    auto collect = [folder]
    {
        juce::StringArray paths;
        for (const auto& it : juce::RangedDirectoryIterator (folder, true, "*", juce::File::findFiles))
            if (isSupportedAudioFile (it.getFile())) paths.add (it.getFile().getFullPathName());
        paths.sortNatural();
        return paths;
    };
    m.addItem (T ("Automix con esta carpeta"), [this, collect] { if (onAutomixPaths) onAutomixPaths (collect(), true); });
    m.addItem (T ("Añadir la carpeta a la cola de automix"), [this, collect] { if (onAutomixPaths) onAutomixPaths (collect(), false); });
    m.addItem (T ("Crear una lista con esta carpeta…"), [this, collect] { newPlaylistDialog (collect()); });
    m.addItem (T ("Exportar la carpeta a USB…"), [this, collect, folder] { exportList (folder.getFileName(), collect(), 0); });
    m.addItem (T ("Lista de canciones de esta carpeta (.txt, .csv o .m3u)…"), [this, collect, folder] { exportSongList (folder.getFileName(), collect()); });
    m.addSeparator();
    const bool fav = favFolders.contains (folder.getFullPathName());
    m.addItem (fav ? T ("Quitar de carpetas favoritas") : T ("★ Añadir a carpetas favoritas"), [this, folder, fav]
    {
        if (fav) favFolders.removeString (folder.getFullPathName()); else favFolders.addIfNotAlreadyThere (folder.getFullPathName());
        ctx.props.getUserSettings()->setValue ("favFolders", favFolders.joinIntoString ("\n"));
        rebuildTree();
    });
    if (isRoot)
        m.addItem (T ("Dejar de vigilar esta carpeta de música (no borra nada)"), [this, folder]
        {
            favourites.removeString (folder.getFullPathName());
            saveFavourites();
            rebuildTree();
        });
    m.addItem (T ("Abrir en el gestor de archivos"), [folder] { openExternal (folder.getFullPathName()); });
    m.addSeparator();
    m.addItem (T ("Quitar la carpeta de la biblioteca (los archivos no se tocan)"), [this, folder] { removeFolderFrom (folder, false); });
    m.addItem (T ("Eliminar la carpeta del disco (a la papelera)…"), ! trash::isProtectedFolder (folder), false, [this, folder] { removeFolderFrom (folder, true); });
    m.showMenuAsync ({});
}

void LibraryView::toolsMenu()
{
    juce::PopupMenu m;
    {
        juce::StringArray shown;
        for (int i : visible) shown.add (all[(size_t) i].path);
        m.addSubMenu (T ("Exportar o grabar las ") + juce::String (shown.size()) + T (" canciones que se ven"), exportMenu (T ("Biblioteca"), shown), ! shown.isEmpty());
        if (ctx.checkHealth)
        {
            juce::PopupMenu hm;
            juce::StringArray unchecked;
            for (int i : visible) if (all[(size_t) i].health < 0) unchecked.add (all[(size_t) i].path);
            hm.addItem (T ("Las que aún no se han revisado (") + juce::String (unchecked.size()) + ")", ! unchecked.isEmpty(), false,
                        [this, unchecked] { ctx.checkHealth (unchecked, T ("la biblioteca")); });
            hm.addItem (T ("Todas las que se ven (") + juce::String (shown.size()) + ")", ! shown.isEmpty(), false,
                        [this, shown] { ctx.checkHealth (shown, T ("la biblioteca")); });
            hm.addSeparator();
            hm.addItem (T ("Ver el informe (las que tienen problemas)…"), [this] { if (ctx.healthReport) ctx.healthReport(); });
            m.addSubMenu (T ("Revisar la salud de las canciones (dañadas, cortadas, gangosas…)"), hm);
        }
        m.addSeparator();
    }
    m.addItem (T ("Buscar canciones nuevas y desaparecidas ahora"), [this] { syncNow (true); });
    m.addItem (T ("Buscar canciones duplicadas…"), [this] { showDuplicates(); });
    {
        const auto n = (int) ctx.library.ignoredItems().size();
        m.addItem (T ("Canciones quitadas de la biblioteca (") + juce::String (n) + T ("): verlas y devolverlas…"),
                   [this] { showSettingsAt (ctx, getTopLevelComponent(), 8, 0); });
    }
    // «Pasar un CD», «Sonido parejo» y «Restaurar» están en MÚSICA ▾ (arriba) y en el clic derecho de las canciones
    m.addItem (T ("Reparar nombres de archivo con caracteres raros…"), [this]
    {
        juce::Component::SafePointer<LibraryView> safe (this);
        const auto folders = favourites;
        launchBackground ([safe, folders]
        {
            std::vector<std::string> bad;
            for (const auto& f : folders) for (auto& b : filenames::findBadNames (juce::File (f), true)) bad.push_back (b);
            juce::MessageManager::callAsync ([safe, bad]
            {
                if (safe == nullptr) return;
                if (bad.empty()) safe->ctx.notify (T ("Todos los nombres de archivo están bien"));
                else safe->repairNames (bad);
            });
        });
    });
    m.addItem (T ("Reparar letras dañadas en las etiquetas (CanciÃ³n → Canción)…"), [this] { repairMojibake(); });
    m.addItem (T ("Ver toda la biblioteca"), [this] { showAllLibrary(); });
    m.addSeparator();
    m.addItem (T ("Copias de seguridad de la biblioteca…"), [this] { showBackups(); });
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&tools));
}

void LibraryView::repairMojibake()
{
    std::vector<LibEntry> bad;
    for (const auto& e : ctx.library.allEntries())
        if (health::looksMojibake (e.title) || health::looksMojibake (e.artist) || health::looksMojibake (e.album) || health::looksMojibake (e.genre))
            bad.push_back (e);
    if (bad.empty()) { ctx.notify (T ("No hay letras dañadas en las etiquetas de tu biblioteca")); return; }
    const auto& ex = bad.front();
    const auto sample = health::looksMojibake (ex.title) ? ex.title : health::looksMojibake (ex.artist) ? ex.artist : health::looksMojibake (ex.album) ? ex.album : ex.genre;
    juce::Component::SafePointer<LibraryView> safe (this);
    juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, T ("Reparar letras dañadas"),
        juce::String ((int) bad.size()) + T (" canciones tienen letras dañadas en sus datos, por ejemplo «") + sample + T ("» → «") + health::fixMojibake (sample)
        + T ("».\n\nSe corrige el título, el artista, el álbum y el género dentro de cada archivo (sin tocar el sonido). Solo se cambian las que se pueden arreglar con seguridad."),
        T ("Reparar"), T ("Cancelar"), nullptr, juce::ModalCallbackFunction::create ([safe, bad] (int r)
        {
            if (safe == nullptr || r == 0) return;
            auto* lib = &safe->ctx.library;
            auto* tasks = &safe->ctx.tasks;
            const int task = tasks->begin (T ("Reparar letras dañadas: ") + juce::String ((int) bad.size()) + T (" canciones"));
            auto notify = safe->ctx.notify;
            launchBackground ([bad, lib, tasks, task, notify]
            {
                int fixed = 0, failed = 0;
                for (size_t i = 0; i < bad.size(); ++i)
                {
                    auto e = bad[i];
                    juce::StringPairArray tags;
                    auto fix = [&] (juce::String& v, const char* key) { const auto f = health::fixMojibake (v); if (f != v) { v = f; tags.set (key, f); } };
                    fix (e.title, "title"); fix (e.artist, "artist"); fix (e.album, "album"); fix (e.genre, "genre");
                    if (tags.size() == 0) continue;
                    juce::String err;
                    bool ok = true;
                    if (ffmpeg::available()) ok = ffmpeg::writeTags (juce::File (e.path), tags, err);
                    if (ok) { lib->store (e); ++fixed; } else ++failed;
                    const float fr = (float) (i + 1) / (float) bad.size();
                    juce::MessageManager::callAsync ([tasks, task, fr] { tasks->progress (task, fr); });
                }
                juce::MessageManager::callAsync ([=]
                {
                    const juce::String res = juce::String (fixed) + T (" reparadas") + (failed > 0 ? T (", ") + juce::String (failed) + T (" no se pudieron escribir") : juce::String());
                    tasks->end (task, res, failed > 0);
                    if (notify) notify (T ("Letras dañadas: ") + res);
                });
            }, 10);
        }));
}

void LibraryView::syncNow (bool userAsked)
{
    if (syncBusy.exchange (true)) { if (userAsked) ctx.notify (T ("Ya se están revisando las carpetas…")); return; }
    if (userAsked) ctx.notify (T ("Revisando tus carpetas de música…"));
    juce::Component::SafePointer<LibraryView> safe (this);
    const auto folders = favourites;
    auto* busy = &syncBusy; auto* cancel = &syncCancel; auto* lib = &ctx.library;
    const bool atStartup = ! startupChecked;
    startupChecked = true;
    launchBackground ([safe, folders, busy, cancel, lib, userAsked, atStartup]
    {
        auto rep = lib->syncFolders (folders, *cancel);
        lib->save();
        // al abrir TornaDJ también se cuentan los duplicados, para el resumen de «todo sigue bien»
        int dupGroups = -1, dupFiles = 0;
        if (atStartup && ! cancel->load())
        {
            const auto groups = lib->findDuplicates (*cancel);
            dupGroups = (int) groups.size();
            for (auto& g : groups) dupFiles += (int) g.items.size() - 1;
        }
        busy->store (false);
        if (cancel->load()) return;
        juce::MessageManager::callAsync ([safe, rep, userAsked, atStartup, dupGroups, dupFiles]
        {
            if (safe == nullptr) return;
            auto& v = *safe;
            if (atStartup && dupGroups >= 0)
            {
                // resumen al abrir: lo nuevo, lo que falta y los duplicados (los que falten se preguntan aparte)
                juce::StringArray parts;
                parts.add (T ("Biblioteca revisada: ") + juce::String (rep.total) + T (" canciones"));
                parts.add (rep.added.isEmpty() ? T ("ninguna nueva") : juce::String (rep.added.size()) + T (" nueva(s)"));
                parts.add (rep.missing.isEmpty() ? T ("ninguna desaparecida") : juce::String (rep.missing.size()) + T (" desaparecida(s)"));
                parts.add (dupFiles == 0 ? T ("sin duplicados") : juce::String (dupFiles) + T (" duplicada(s): Herramientas ▾ › Buscar duplicados"));
                const auto summary = parts.joinIntoString (" · ") + (rep.added.isEmpty() && rep.missing.isEmpty() && dupFiles == 0 ? T (" · todo en orden") : juce::String())
                                     + T ("  (clic para cerrar · queda en AJUSTES ▾ › Actividad)");
                if (v.ctx.notifyImportant) v.ctx.notifyImportant (summary); else v.ctx.notify (summary);
            }
            juce::StringArray msg;
            if (rep.added.size() > 0 && ! atStartup) msg.add (juce::String (rep.added.size()) + T (" canción(es) nueva(s) añadida(s) a la biblioteca"));
            if (rep.relinkedFrom.size() > 0) msg.add (juce::String (rep.relinkedFrom.size()) + T (" cambiaron de sitio y se actualizaron solas"));
            if (msg.isEmpty() && userAsked && rep.missing.isEmpty() && rep.badNames.isEmpty())
                msg.add (T ("Biblioteca al día: ") + juce::String (rep.total) + T (" canciones, nada nuevo ni desaparecido"));
            if (! msg.isEmpty()) v.ctx.notify (msg.joinIntoString (" · "));
            if (rep.added.size() > 0)
            {
                if (v.source == Source::Folder && v.currentFolder.isDirectory()) v.showFolder (v.currentFolder);
                else if (v.source == Source::All) v.showAllLibrary();
                // las nuevas se analizan solas en segundo plano (BPM, tono, volumen)
                if (! v.ctx.library.isAnalyzing())
                {
                    juce::Array<juce::File> files;
                    for (const auto& p : rep.added) files.add (juce::File (p));
                    juce::Component::SafePointer<LibraryView> s2 (safe);
                    v.ctx.library.analyzeFiles (files, [s2] (LibEntry e) { if (s2 != nullptr) s2->updateEntry (e); }, [] (int, int) {});
                }
            }
            if (rep.missing.size() > 0)
            {
                juce::String list;
                for (int i = 0; i < juce::jmin (8, rep.missing.size()); ++i) list << T ("•  ") << juce::File (rep.missing[i]).getFileName() << "\n";
                if (rep.missing.size() > 8) list << T ("…y ") << (rep.missing.size() - 8) << T (" más\n");
                // un aviso cada vez: si ya hay otro abierto (p. ej. «TornaDJ se cerró de golpe»), espera a que se cierre
                const auto missing = rep.missing;
                showWhenNoModal ([safe, missing, list]
                {
                    if (safe == nullptr) return;
                auto* w = new juce::AlertWindow (T ("Canciones que ya no están"),
                    juce::String (missing.size()) + T (" canción(es) de tu biblioteca ya no están en tus carpetas de música "
                    "(se borraron, se movieron fuera o se renombraron):\n\n") + list
                    + T ("\nSi las borraste por error, recupéralas de la papelera y vuelve a buscar. Nada se quita sin tu permiso."),
                    juce::MessageBoxIconType::QuestionIcon, safe.getComponent());
                w->addButton (T ("Quitarlas de la biblioteca y las listas"), 1);
                w->addButton (T ("Ver cuáles son"), 2);
                w->addButton (T ("Dejarlas por ahora"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
                w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, missing] (int r)
                {
                    if (safe == nullptr) return;
                    if (r == 1)
                    {
                        safe->ctx.library.makeBackup (T ("Antes de quitar ") + juce::String (missing.size()) + T (" canciones desaparecidas"));
                        safe->ctx.library.removeEntries (missing);
                        safe->ctx.library.save();
                        safe->ctx.notify (T ("Quitadas. Hay una copia de seguridad por si las necesitas (Herramientas › Copias de seguridad)"));
                        safe->rebuildTree();
                    }
                    else if (r == 2) safe->showMissing (missing);
                }), true);
                });
            }
            else if (rep.badNames.size() > 0 && userAsked)
            {
                std::vector<std::string> bad;
                for (const auto& f : safe->favourites) for (auto& b : filenames::findBadNames (juce::File (f), true)) bad.push_back (b);
                safe->repairNames (bad);
            }
            else if (rep.badNames.size() > 0)
                v.ctx.notify (juce::String (rep.badNames.size()) + T (" archivo(s) tienen nombres con caracteres de Windows que Linux no puede abrir: Herramientas › Reparar nombres"));
        });
    });
}

void LibraryView::repairNames (const std::vector<std::string>& raw)
{
    juce::String list;
    for (size_t i = 0; i < juce::jmin ((size_t) 8, raw.size()); ++i) list << T ("•  ") << juce::File (filenames::readable (raw[i])).getFileName() << "\n";
    if (raw.size() > 8) list << T ("…y ") << (int) (raw.size() - 8) << T (" más\n");
    juce::Component::SafePointer<LibraryView> safe (this);
    juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, T ("Nombres de archivo con caracteres raros"),
        juce::String ((int) raw.size()) + T (" archivo(s) o carpeta(s) tienen el nombre guardado con la codificación antigua de Windows. "
        "Linux no puede abrirlos por su nombre (por eso salían como «no se encuentra» o vacíos):\n\n") + list
        + T ("\nTornaDJ puede renombrarlos a UTF-8 (las tildes y eñes se ven bien). El contenido no se toca."),
        T ("Reparar nombres"), "Cancelar", this, juce::ModalCallbackFunction::create ([safe, raw] (int r)
        {
            if (r != 1 || safe == nullptr) return;
            juce::StringArray problems;
            const int n = filenames::repair (raw, problems);
            safe->ctx.notify (juce::String (n) + T (" nombre(s) reparado(s)") + (problems.isEmpty() ? juce::String() : T (" · ") + juce::String (problems.size()) + T (" no se pudieron (") + problems[0] + ")"));
            safe->rebuildTree();
            safe->syncNow (false);
        }));
}

// ------------------------------------------------------------------------------------------------
// Duplicados
namespace
{
class DuplicatesView : public juce::Component, public juce::ListBoxModel
{
public:
    DuplicatesView (Library& l, std::vector<Library::DuplicateGroup> g, std::function<void (const juce::String&)> n)
        : lib (l), groups (std::move (g)), notify (std::move (n))
    {
        for (int gi = 0; gi < (int) groups.size(); ++gi)
        {
            rows.push_back ({ gi, -1 });
            for (int i = 0; i < (int) groups[(size_t) gi].items.size(); ++i)
            {
                rows.push_back ({ gi, i });
                marked.push_back (i != groups[(size_t) gi].keep);
            }
        }
        list.setRowHeight (30);
        list.setColour (juce::ListBox::backgroundColourId, colours::well);
        addAndMakeVisible (list);
        trash.setButtonText (T ("Mover las marcadas a la papelera"));
        forget.setButtonText (T ("Solo quitarlas de la biblioteca"));
        trash.onClick = [this] { apply (true); };
        forget.onClick = [this] { apply (false); };
        addAndMakeVisible (trash); addAndMakeVisible (forget);
        setSize (900, 560);
    }
    int getNumRows() override { return (int) rows.size(); }
    int markIndex (int row) const
    {
        int k = 0;
        for (int r = 0; r < row; ++r) if (rows[(size_t) r].second >= 0) ++k;
        return k;
    }
    void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool) override
    {
        if (row < 0 || row >= (int) rows.size()) return;
        const auto [gi, i] = rows[(size_t) row];
        const auto& grp = groups[(size_t) gi];
        if (i < 0)
        {
            g.fillAll (colours::panel2);
            g.setColour (colours::cue);
            g.setFont (uiFont (12.0f, true));
            g.drawText (grp.reason, 10, 0, w - 20, h, juce::Justification::centredLeft);
            return;
        }
        const auto& e = grp.items[(size_t) i];
        const bool m = marked[(size_t) markIndex (row)];
        g.fillAll (m ? colours::rec.withAlpha (0.10f) : colours::loop.withAlpha (0.08f));
        g.setColour (m ? colours::rec : colours::loop);
        g.setFont (uiFont (14.0f, true));
        g.drawText (m ? T ("☒ borrar") : T ("☑ conservar"), 10, 0, 100, h, juce::Justification::centredLeft);
        g.setColour (colours::text);
        g.setFont (uiFont (12.5f));
        const double kbps = e.duration > 0 ? e.size * 8.0 / e.duration / 1000.0 : 0;
        g.drawText (juce::File (e.path).getFileName(), 116, 0, w - 420, h / 2 + 4, juce::Justification::bottomLeft, true);
        g.setColour (colours::dim);
        g.setFont (uiFont (11.0f));
        g.drawText (juce::File (e.path).getParentDirectory().getFullPathName(), 116, h / 2 + 2, w - 420, h / 2 - 2, juce::Justification::topLeft, true);
        g.drawText (formatTime (e.duration, false) + T ("  ·  ") + juce::String (e.size / 1048576.0, 1) + " MB  ·  ~" + juce::String ((int) kbps) + " kbps"
                        + (e.rating > 0 ? T ("  ·  ") + juce::String::repeatedString (T ("★"), e.rating) : juce::String()),
                    w - 300, 0, 290, h, juce::Justification::centredRight);
        // salud de esa copia (si se revisó): ayuda a elegir la buena
        if (e.health >= 0)
        {
            const bool bad = e.health >= 2 && ! e.healthOk, warn = e.health == 1 && ! e.healthOk;
            g.setColour (bad ? colours::rec : warn ? colours::cue : colours::loop);
            g.setFont (uiFont (11.0f, true));
            g.drawText (bad ? T ("DAÑADA") : warn ? T ("REVISAR") : T ("SANA"), w - 400, 0, 90, h, juce::Justification::centredRight);
        }
    }
    void listBoxItemClicked (int row, const juce::MouseEvent&) override
    {
        if (row < 0 || rows[(size_t) row].second < 0) return;
        auto idx = (size_t) markIndex (row);
        marked[idx] = ! marked[idx];
        list.repaintRow (row);
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced (10);
        auto b = r.removeFromBottom (34);
        trash.setBounds (b.removeFromRight (280)); b.removeFromRight (8);
        forget.setBounds (b.removeFromRight (240));
        r.removeFromBottom (8);
        list.setBounds (r);
    }
    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        g.setColour (colours::dim);
        g.setFont (uiFont (12.0f));
        g.drawText (T ("Clic en una fila para cambiar entre conservar y borrar. Se propone conservar la sana de mejor calidad."),
                    getLocalBounds().reduced (12).removeFromBottom (34).withTrimmedRight (540), juce::Justification::centredLeft, true);
    }
private:
    void apply (bool toTrash)
    {
        lib.makeBackup (T ("Antes de limpiar duplicados"));
        int done = 0, failed = 0, row = 0;
        juce::StringArray removed;
        for (auto& grp : groups)
        {
            ++row;
            juce::String keep;
            std::vector<juce::String> drop;
            for (size_t i = 0; i < grp.items.size(); ++i, ++row)
            {
                if (marked[(size_t) markIndex (row)]) drop.push_back (grp.items[i].path);
                else if (keep.isEmpty()) keep = grp.items[i].path;
            }
            if (keep.isEmpty()) { failed += (int) drop.size(); continue; }   // nunca se borran todas las copias
            for (const auto& p : drop)
            {
                const juce::File f (p);
                if (toTrash && f.existsAsFile() && ! f.moveToTrash()) { ++failed; continue; }
                lib.replacePath (p, keep);   // las listas y el historial pasan a apuntar a la que se queda
                removed.add (p);
                ++done;
            }
        }
        lib.save();
        notify (juce::String (done) + (toTrash ? T (" duplicado(s) movidos a la papelera") : T (" duplicado(s) quitados de la biblioteca"))
                + (failed > 0 ? T (" · ") + juce::String (failed) + T (" no se pudieron") : juce::String()));
        ToolDialog::closeLater (this);
    }
    Library& lib;
    std::vector<Library::DuplicateGroup> groups;
    std::function<void (const juce::String&)> notify;
    std::vector<std::pair<int, int>> rows;
    std::vector<bool> marked;
    juce::ListBox list { "duplicados", this };
    juce::TextButton trash, forget;
};
} // namespace

void LibraryView::showDuplicates()
{
    ctx.notify (T ("Buscando duplicados en la biblioteca…"));
    juce::Component::SafePointer<LibraryView> safe (this);
    auto* lib = &ctx.library;
    auto* cancel = &syncCancel;
    launchBackground ([safe, lib, cancel]
    {
        auto groups = lib->findDuplicates (*cancel);
        juce::MessageManager::callAsync ([safe, groups]
        {
            if (safe == nullptr) return;
            if (groups.empty()) { safe->ctx.notify (T ("No hay canciones duplicadas. ¡Tu música está ordenada!")); return; }
            int files = 0;
            for (auto& g : groups) files += (int) g.items.size() - 1;
            juce::DialogWindow::LaunchOptions o;
            o.content.setOwned (new DuplicatesView (safe->ctx.library, groups, [safe] (const juce::String& m)
            {
                if (safe == nullptr) return;
                safe->ctx.notify (m);
                safe->rebuildTree();
                if (safe->currentFolder.isDirectory() && safe->source == Source::Folder) safe->showFolder (safe->currentFolder);
            }));
            o.dialogTitle = T ("Duplicados: ") + juce::String ((int) groups.size()) + T (" grupos, ") + juce::String (files) + T (" copias de más");
            o.dialogBackgroundColour = colours::panel;
            o.useNativeTitleBar = false;
            o.resizable = true;
            o.componentToCentreAround = safe.getComponent();
            launchWithAllButtons (o);
        });
    });
}

// ------------------------------------------------------------------------------------------------
void LibraryView::showBackups()
{
    const auto list = ctx.library.backups();
    auto* w = new juce::AlertWindow (T ("Copias de seguridad de la biblioteca"),
        T ("TornaDJ guarda una copia de la biblioteca (BPM, tonos, cues, valoraciones, favoritas), las listas, el historial y la cola de automix "
           "cada día que lo abres y antes de cada cambio grande. Se conservan las 20 más recientes.\n\n"
           "Si algo falla, elige una copia y restáurala (antes se guarda el estado actual, así que nada se pierde)."),
        juce::MessageBoxIconType::NoIcon, this);
    juce::StringArray items;
    for (const auto& b : list)
        items.add (dateTimeText (b.when) + T ("  ·  ") + juce::String (b.tracks) + T (" canciones, ") + juce::String (b.lists) + T (" listas")
                   + (b.reason.isNotEmpty() ? T ("  ·  ") + b.reason : juce::String()));
    if (items.isEmpty()) items.add (T ("(todavía no hay copias)"));
    w->addComboBox ("copy", items, T ("Copia:"));
    w->addButton (T ("Restaurar esta copia"), 1);
    w->addButton (T ("Hacer una copia ahora"), 2);
    w->addButton (T ("Abrir la carpeta"), 3);
    w->addButton ("Cerrar", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    juce::Component::SafePointer<LibraryView> safe (this);
    w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w, list] (int r)
    {
        if (safe == nullptr) return;
        auto& lib = safe->ctx.library;
        if (r == 1)
        {
            const int i = w->getComboBoxComponent ("copy")->getSelectedItemIndex();
            if (i < 0 || i >= (int) list.size()) return;
            if (lib.restoreBackup (list[(size_t) i].dir))
            {
                safe->ctx.notify (T ("Biblioteca restaurada a la copia del ") + dateTimeText (list[(size_t) i].when));
                safe->rebuildTree();
                if (safe->currentFolder.isDirectory()) safe->showFolder (safe->currentFolder);
            }
            else safe->ctx.notify (T ("Esa copia está dañada: elige otra"));
        }
        else if (r == 2) safe->ctx.notify (lib.makeBackup (T ("Copia manual")) ? T ("Copia de seguridad hecha") : T ("No se pudo hacer la copia"));
        else if (r == 3) { Library::backupDirectory().createDirectory(); openExternal (Library::backupDirectory().getFullPathName()); }
    }), true);
}

// ------------------------------------------------------------------------------------------------
// Quitar canciones y carpetas: de la biblioteca (el archivo no se toca) o del disco (a la papelera)
juce::String LibraryView::loadedInDeck (const juce::StringArray& files, const juce::File& folder) const
{
    for (int d = 0; d < kNumDecks; ++d)
        if (auto t = ctx.engine.getTrack (d))
        {
            const auto p = t->file.getFullPathName();
            if (files.contains (p) || (folder != juce::File() && t->file.isAChildOf (folder)))
                return T ("«") + t->file.getFileNameWithoutExtension() + T ("» está cargada en el plato ") + juce::String::charToString ((juce::juce_wchar) ('A' + d));
        }
    return {};
}

void LibraryView::deleteKeyPressed (int)
{
    const auto paths = selectedPaths();
    if (paths.isEmpty() || source == Source::Cd) return;
    for (const auto& p : paths) if (cdsource::isCdTrackPath (p) || ctx.library.isTransient (p)) return;
    const bool shift = juce::ModifierKeys::currentModifiers.isShiftDown();
    if (source == Source::Missing)
    {
        // ya no existen: lo mismo que «Quitar de la biblioteca y de las listas» de su menú
        ctx.library.removeEntries (paths);
        all.erase (std::remove_if (all.begin(), all.end(), [&] (const LibEntry& e) { return paths.contains (e.path); }), all.end());
        applyFilter();
        return;
    }
    if (source == Source::Playlist && ! shift)
    {
        // en una lista tuya, Supr la saca de la lista (la canción sigue en la biblioteca)
        bool smart = false;
        for (const auto& pl : ctx.library.playlists()) if (pl.name == currentList) smart = pl.smart;
        if (! smart)
        {
            auto listPaths = ctx.library.playlistPaths (currentList);
            juce::Array<int> idx;
            for (const auto& p : paths) if (const int i = listPaths.indexOf (p); i >= 0) { idx.add (i); listPaths.set (i, {}); }
            idx.sort();
            for (int k = idx.size(); --k >= 0;) ctx.library.removeFromPlaylist (currentList, idx[k]);
            ctx.notify (juce::String (idx.size()) + T (" canción(es) quitada(s) de la lista «") + currentList + T ("» (siguen en la biblioteca)"));
            showPlaylist (currentList);
            return;
        }
    }
    removeSongs (paths, shift);
}

void LibraryView::afterRemoval (const juce::StringArray& files, const juce::StringArray& folders)
{
    auto gone = [&] (const juce::String& p)
    {
        if (files.contains (p)) return true;
        for (const auto& f : folders) if (juce::File (p).isAChildOf (juce::File (f))) return true;
        return false;
    };
    all.erase (std::remove_if (all.begin(), all.end(), [&] (const LibEntry& e) { return gone (e.path); }), all.end());
    table.deselectAllRows();
    applyFilter();
    if (onRemoved) onRemoved (files, folders);
    if (! folders.isEmpty())
    {
        bool favChanged = false;
        for (const auto& f : folders)
            for (int i = favFolders.size(); --i >= 0;)
                if (juce::File (favFolders[i]) == juce::File (f) || juce::File (favFolders[i]).isAChildOf (juce::File (f))) { favFolders.remove (i); favChanged = true; }
        if (favChanged) ctx.props.getUserSettings()->setValue ("favFolders", favFolders.joinIntoString ("\n"));
        rebuildTree();
        bool showing = false;
        for (const auto& f : folders) if (currentFolder == juce::File (f) || currentFolder.isAChildOf (juce::File (f))) showing = true;
        if (source == Source::Folder && showing) showAllLibrary();
    }
}

void LibraryView::removeSongs (const juce::StringArray& pathsIn, bool fromDisk)
{
    juce::StringArray paths;
    for (const auto& p : pathsIn) if (p.isNotEmpty() && ! cdsource::isCdTrackPath (p) && ! ctx.library.isTransient (p)) paths.addIfNotAlreadyThere (p);
    if (paths.isEmpty()) return;
    if (const auto busy = loadedInDeck (paths, {}); busy.isNotEmpty())
    {
        ctx.notify (T ("No se puede quitar: ") + busy + T (". Carga otra en ese plato (o espera a que termine) y vuelve a intentarlo."));
        return;
    }
    const auto name = [] (const juce::String& p) { return juce::File (p).getFileNameWithoutExtension(); };
    if (! fromDisk)
    {
        ctx.library.makeBackup (paths.size() == 1 ? T ("Antes de quitar «") + name (paths[0]) + T ("» de la biblioteca")
                                                  : T ("Antes de quitar ") + juce::String (paths.size()) + T (" canciones de la biblioteca"));
        ctx.library.forget (paths);
        afterRemoval (paths, {});
        ctx.notify ((paths.size() == 1 ? T ("«") + name (paths[0]) + T ("» quitada de la biblioteca")
                                       : juce::String (paths.size()) + T (" canciones quitadas de la biblioteca"))
                    + T (". Los archivos siguen en tu disco y no volverán a entrar solos. Para devolverlas: Herramientas ▾ › Canciones quitadas de la biblioteca."));
        return;
    }
    // del disco: la canción y lo que la acompaña (portada, letra, .cue, licencia)
    juce::Array<juce::File> items;
    int extra = 0, noTrash = 0;
    for (const auto& p : paths)
    {
        const juce::File f (p);
        if (! f.existsAsFile()) continue;
        items.add (f);
        if (! trash::hasTrash (f)) ++noTrash;
        for (const auto& c : trash::companions (f, paths)) { items.addIfNotAlreadyThere (c); ++extra; }
    }
    if (items.isEmpty()) { ctx.notify (T ("Esos archivos ya no están en el disco")); return; }
    juce::String msg;
    for (int i = 0; i < juce::jmin (8, paths.size()); ++i) msg << T ("•  ") << name (paths[i]) << "\n";
    if (paths.size() > 8) msg << T ("…y ") << (paths.size() - 8) << T (" más\n");
    msg << "\n";
    if (extra > 0) msg << T ("También se ") << (extra == 1 ? T ("va ") : T ("van ")) << extra << (extra == 1 ? T (" archivo que ") : T (" archivos que "))
                       << (paths.size() == 1 ? T ("la ") : T ("las ")) << (extra == 1 ? T ("acompaña") : T ("acompañan"))
                       << T (" (portada, letra, índice de pistas o licencia).\n");
    msg << T ("Salen también de la biblioteca, de las listas y de la cola del automix (el historial las conserva).\n");
    if (noTrash == 0) msg << T ("\nVan a la papelera de tu sistema: desde ahí las puedes recuperar.");
    else msg << T ("\n¡Atención! ") << (noTrash == paths.size() ? T ("Están") : juce::String (noTrash) + T (" están"))
             << T (" en una unidad sin papelera (memoria USB, tarjeta o unidad de red): se borrarán PARA SIEMPRE.");
    juce::Component::SafePointer<LibraryView> safe (this);
    juce::AlertWindow::showOkCancelBox (noTrash > 0 ? juce::MessageBoxIconType::WarningIcon : juce::MessageBoxIconType::QuestionIcon,
        paths.size() == 1 ? T ("¿Eliminar «") + name (paths[0]) + T ("» del disco?") : T ("¿Eliminar ") + juce::String (paths.size()) + T (" canciones del disco?"),
        msg, noTrash > 0 ? T ("Sí, eliminar") : T ("Mover a la papelera"), T ("Cancelar"), nullptr,
        juce::ModalCallbackFunction::create ([safe, items, paths] (int r)
        {
            if (safe == nullptr || r == 0) return;
            safe->ctx.library.makeBackup (paths.size() == 1 ? T ("Antes de eliminar «") + juce::File (paths[0]).getFileNameWithoutExtension() + T ("» del disco")
                                                            : T ("Antes de eliminar ") + juce::String (paths.size()) + T (" canciones del disco"));
            safe->trashInBackground (items, paths, {}, false);
        }));
}

void LibraryView::removeFolderFrom (const juce::File& folder, bool fromDisk)
{
    if (! folder.isDirectory()) return;
    if (const auto busy = loadedInDeck ({}, folder); busy.isNotEmpty())
    {
        ctx.notify (T ("No se puede quitar la carpeta: ") + busy + T (". Carga otra en ese plato (o espera a que termine) y vuelve a intentarlo."));
        return;
    }
    int songs = 0, others = 0;
    for (const auto& it : juce::RangedDirectoryIterator (folder, true, "*", juce::File::findFiles))
    {
        if (isSupportedAudioFile (it.getFile())) ++songs; else ++others;
        if (songs + others > 200000) break;
    }
    const bool isRoot = favourites.contains (folder.getFullPathName());
    const auto title = folder.getFileName();
    if (! fromDisk)
    {
        ctx.library.makeBackup (T ("Antes de quitar la carpeta «") + title + T ("» de la biblioteca"));
        if (isRoot) { favourites.removeString (folder.getFullPathName()); saveFavourites(); }   // y deja de vigilarse
        ctx.library.forget ({}, { folder.getFullPathName() });
        afterRemoval ({}, { folder.getFullPathName() });
        ctx.notify (T ("Carpeta «") + title + T ("» quitada de la biblioteca (") + juce::String (songs) + T (" canciones). Los archivos siguen en tu disco y no volverán a entrar solos. ")
                    + T ("Para devolverla: Herramientas ▾ › Canciones quitadas de la biblioteca, o «+ Añadir carpeta»."));
        return;
    }
    if (trash::isProtectedFolder (folder))
    {
        ctx.notify (T ("«") + title + T ("» es una carpeta del sistema (tu carpeta personal, Música, Escritorio…): TornaDJ no la manda entera a la papelera. Puedes quitarla de la biblioteca."));
        return;
    }
    const bool noTrash = ! trash::hasTrash (folder);
    juce::String msg;
    msg << T ("Contiene ") << songs << (songs == 1 ? T (" canción") : T (" canciones"));
    if (others > 0) msg << T (" y ") << others << (others == 1 ? T (" archivo más") : T (" archivos más")) << T (" (portadas, letras u otros)");
    msg << T (". Todo lo que hay dentro, con sus subcarpetas, se va con ella.\n")
        << T ("Sale también de la biblioteca, de las listas y de la cola del automix (el historial las conserva).\n")
        << T ("Carpeta: ") << folder.getFullPathName() << "\n";
    msg << (noTrash ? T ("\n¡Atención! Está en una unidad sin papelera (memoria USB, tarjeta o unidad de red): se borrará PARA SIEMPRE.")
                    : T ("\nVa a la papelera de tu sistema: desde ahí la puedes recuperar."));
    juce::Component::SafePointer<LibraryView> safe (this);
    juce::AlertWindow::showOkCancelBox (noTrash ? juce::MessageBoxIconType::WarningIcon : juce::MessageBoxIconType::QuestionIcon,
        T ("¿Eliminar la carpeta «") + title + T ("» del disco?"), msg, noTrash ? T ("Sí, eliminar") : T ("Mover a la papelera"), T ("Cancelar"), nullptr,
        juce::ModalCallbackFunction::create ([safe, folder, isRoot, title] (int r)
        {
            if (safe == nullptr || r == 0) return;
            safe->ctx.library.makeBackup (T ("Antes de eliminar la carpeta «") + title + T ("» del disco"));
            if (isRoot) { safe->favourites.removeString (folder.getFullPathName()); safe->saveFavourites(); }
            safe->trashInBackground ({ folder }, {}, { folder.getFullPathName() }, false);
        }));
}

void LibraryView::trashInBackground (juce::Array<juce::File> items, juce::StringArray songs, juce::StringArray folders, bool forever)
{
    juce::Component::SafePointer<LibraryView> safe (this);
    ctx.notify (forever ? T ("Borrando…") : T ("Mandando a la papelera…"));
    juce::Thread::launch ([safe, items, songs, folders, forever]
    {
        juce::Array<juce::File> failed;
        juce::String why;
        for (const auto& f : items)
        {
            juce::String err;
            // sin papelera en esa unidad, la persona ya aceptó que se borra para siempre
            const bool ok = forever || ! trash::hasTrash (f) ? trash::deleteForever (f) : trash::moveToTrash (f, err);
            if (! ok || f.exists()) { failed.add (f); if (why.isEmpty()) why = err; }
        }
        juce::MessageManager::callAsync ([safe, items, songs, folders, forever, failed, why]
        {
            if (safe == nullptr) return;
            juce::StringArray goneSongs, goneFolders;
            for (const auto& p : songs) if (! juce::File (p).exists()) goneSongs.add (p);
            for (const auto& p : folders) if (! juce::File (p).exists()) goneFolders.add (p);
            safe->ctx.library.forgetDeleted (goneSongs, goneFolders);
            safe->afterRemoval (goneSongs, goneFolders);
            const int n = goneSongs.size(), nf = goneFolders.size();
            if (n + nf > 0)
                safe->ctx.notify ((nf > 0 ? T ("Carpeta «") + juce::File (goneFolders[0]).getFileName() + T ("»") : n == 1 ? T ("«") + juce::File (goneSongs[0]).getFileNameWithoutExtension() + T ("»")
                                                                                                                        : juce::String (n) + T (" canciones"))
                                  + (forever ? T (" borrada(s) para siempre") : T (" en la papelera (desde ahí se puede recuperar)")));
            if (failed.isEmpty()) return;
            juce::StringArray fSongs, fFolders;
            for (const auto& f : failed) { if (songs.contains (f.getFullPathName())) fSongs.add (f.getFullPathName()); if (folders.contains (f.getFullPathName())) fFolders.add (f.getFullPathName()); }
            if (forever || (fSongs.isEmpty() && fFolders.isEmpty()))
            {
                safe->ctx.notify (T ("No se pudo eliminar «") + failed[0].getFileName() + T ("»") + (failed.size() > 1 ? T (" (y ") + juce::String (failed.size() - 1) + T (" más)") : juce::String())
                                  + T (". ¿Está abierto en otro programa o no tienes permiso en esa carpeta?"));
                return;
            }
            // no hubo papelera: se pregunta otra vez, ahora para borrar para siempre
            juce::String msg;
            msg << T ("No se pudo mandar a la papelera «") << failed[0].getFileName() << T ("»")
                << (failed.size() > 1 ? T (" ni ") + juce::String (failed.size() - 1) + T (" archivo(s) más") : juce::String()) << ".\n";
            if (why.isNotEmpty()) msg << T ("Motivo: ") << why << "\n";
            msg << T ("\n¿Borrarlo PARA SIEMPRE? No se podrá recuperar.");
            juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::WarningIcon, T ("Sin papelera"), msg, T ("Borrar para siempre"), T ("Cancelar"), nullptr,
                juce::ModalCallbackFunction::create ([safe, failed, fSongs, fFolders] (int r)
                {
                    if (safe != nullptr && r != 0) safe->trashInBackground (failed, fSongs, fFolders, true);
                }));
        });
    });
}
} // namespace torna
