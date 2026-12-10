#pragma once

#include "Ui.h"
#include "library/Library.h"

namespace torna
{
/** La tabla de canciones: Ctrl + rueda cambia el tamaño del texto en vez de desplazar. */
struct ZoomTable : juce::TableListBox
{
    using juce::TableListBox::TableListBox;
    std::function<void (int step)> onZoom;
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        if ((e.mods.isCtrlDown() || e.mods.isCommandDown()) && onZoom != nullptr)
        {
            if (w.deltaY != 0.0f) onZoom (w.deltaY > 0 ? 1 : -1);
            return;
        }
        juce::TableListBox::mouseWheelMove (e, w);
    }
};

class LibraryView : public juce::Component,
                    public juce::TableListBoxModel,
                    public juce::FileDragAndDropTarget,
                    private juce::Timer
{
public:
    explicit LibraryView (AppContext& c);
    ~LibraryView() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    void showFolder (const juce::File& folder, bool remember = true);
    /** El CD de la unidad cambió (se metió, se sacó o llegaron los nombres). */
    void cdChanged();
    /** Ver lo que hay en el CD de la unidad. */
    void showCd();
    /** Copia las canciones del disco de datos de la unidad a Música/<nombre del disco> y las añade a la biblioteca. */
    void copyDataCd();
    /** «CanciÃ³n» → «Canción» en las etiquetas de toda la biblioteca. */
    void repairMojibake();
    /** Tamaño del texto de la lista: +1 más grande, -1 más pequeño, 0 normal (se guarda; Ctrl + rueda, Ctrl +/-, Ctrl+0). */
    void changeTextSize (int step);
    /** «Ver en la biblioteca»: toda la biblioteca, sin búsqueda, con esa canción elegida y a la vista. */
    void revealFile (const juce::String& path);
    void addFavourite (const juce::File& folder);
    /** Añade la carpeta a «Carpetas de música» sin cambiar lo que se ve (si ya está dentro de otra, no hace nada). */
    void addFolderQuietly (const juce::File& folder);
    void analyzeLibrary() { startAnalysis(); }
    void updateEntry (const LibEntry& e);
    /** Vuelve a leer de la biblioteca las canciones que se ven (tras revisar su salud, moverlas…). */
    void refreshFromLibrary();
    void updateBeatgrid (const juce::File& f, double bpm);
    void refreshLoadedMarks() { table.repaint(); }
    /** Con 4 platos, la columna «Cargar» tiene botones A B C D. */
    void setFourDecks (bool four) { table.getHeader().setColumnWidth (1, four ? 108 : 70); table.updateContent(); table.repaint(); }
    juce::File selectedFile() const;
    void focusSearch() { search.grabKeyboardFocus(); }
    std::vector<juce::File> filesFromSelection() const;
    /** Enviar canciones a la cola de automix (replace = sustituir la cola y empezar). */
    std::function<void (const juce::StringArray& paths, bool replace)> onAutomixPaths;
    void setAutomixState (bool, const juce::String& text) { if (text.isNotEmpty()) status.setText (text, juce::dontSendNotification); }

    // mantenimiento
    void syncNow (bool userAsked);
    bool startupChecked = false;   // la primera revisión (al abrir) da un resumen con los duplicados
    void showDuplicates();
    void showBackups();
    void repairNames (const std::vector<std::string>& raw);
    void showAllLibrary();
    void exportStems (const juce::StringArray& paths);
    void showFavourites();
    void showMissing (const juce::StringArray& paths);

    // TableListBoxModel
    int getNumRows() override { return (int) visible.size(); }
    void paintRowBackground (juce::Graphics&, int row, int w, int h, bool selected) override;
    void paintCell (juce::Graphics&, int row, int col, int w, int h, bool selected) override;
    juce::Component* refreshComponentForCell (int row, int col, bool selected, juce::Component* existing) override;
    void cellDoubleClicked (int row, int col, const juce::MouseEvent&) override;
    void cellClicked (int row, int col, const juce::MouseEvent&) override;
    void sortOrderChanged (int col, bool forwards) override;
    juce::var getDragSourceDescription (const juce::SparseSet<int>& rows) override;
    juce::String getCellTooltip (int row, int col) override;

    // FileDragAndDropTarget
    bool isInterestedInFileDrag (const juce::StringArray&) override { return true; }
    void filesDropped (const juce::StringArray& files, int, int) override;

    const LibEntry* entryForRow (int row) const;
    void deleteKeyPressed (int lastRowSelected) override;   // Supr: quitar de la biblioteca · Mayús+Supr: a la papelera

    /** Quitar canciones de la biblioteca (fromDisk = false: el archivo no se toca y no vuelve a entrar solo) o
        mandarlas a la papelera con sus acompañantes (portada, letra…). Pregunta antes de tocar el disco. */
    void removeSongs (const juce::StringArray& paths, bool fromDisk);
    /** Lo mismo con una carpeta entera del árbol. */
    void removeFolderFrom (const juce::File& folder, bool fromDisk);
    /** Lo quitado salió también de la cola del automix (lo pone la ventana principal). */
    std::function<void (const juce::StringArray& files, const juce::StringArray& folders)> onRemoved;

    // listas, historial y exportación
    void showPlaylist (const juce::String& name);
    void showHistory (int sessionIndex);
    static inline const juce::String kTray { "Bandeja" };   // la «sidelist»: una lista fija para apartar canciones
    void showHistoryPeriod (int year, int month);
    /** VISTAS: 0 recién añadidas · 1 más sonadas · 2 compatibles con lo que suena · 3 un género (vacío = sin género). */
    void showView (int kind, const juce::String& genre = {});
    void setSearchText (const juce::String& t) { search.setText (t, true); }   // pruebas y capturas
    void burnMix (const juce::File& recording);   // mezcla larga → CD de audio con pistas automáticas   // month -1: el año entero
    void rebuildTree();
    /** El árbol de la izquierda recuerda qué está abierto o cerrado (ajuste «treeOpenness», igual en todos los perfiles). */
    void noteOpenness (juce::TreeViewItem& item);
    void newPlaylistDialog (const juce::StringArray& initialPaths = {});
    void smartListDialog (const juce::String& existing = {});
    void playlistMenu (const juce::String& name);
    void sessionMenu (int index);
    juce::String creditsText (const juce::String& title, const juce::StringArray& paths) const;
    void exportSongList (const juce::String& title, const juce::StringArray& paths);
    void exportCredits (const juce::String& title, const juce::StringArray& paths);
    void exportList (const juce::String& title, const juce::StringArray& paths, int what);   // 0 USB, 1 CD audio, 2 disco de datos, 3 CD de MP3
    juce::PopupMenu exportMenu (const juce::String& title, const juce::StringArray& paths);
    void editTags (const juce::StringArray& paths);
    std::function<void (const juce::StringArray& paths)> onPrepareStems;

private:
    void loadOpenness();
    void restoreOpenness (juce::TreeViewItem* item);
    std::map<juce::String, bool> opennessMap;
    bool opennessLoaded = false, applyingTree = false;
    class FolderItem;
    class LoadButtons;
    class SectionItem;
    class PlaylistItem;
    class SessionItem;
    enum class Source { Folder, Playlist, History, All, Favourites, Missing, Cd };
    class LibraryItem;
    class CdItem;
    void cdMenu();
    void timerCallback() override { syncNow (false); }
    void folderMenu (const juce::File& folder, bool isRoot);
    void toolsMenu();
    juce::StringArray favFolders;
    std::atomic<bool> syncBusy { false }, syncCancel { false };
    juce::String lastSyncText;
    Source source = Source::Folder;
    juce::String currentList;
    int currentSession = -1;
    std::vector<LibEntry> entriesFor (const juce::StringArray& paths) const;
    juce::StringArray selectedPaths() const;
    void showPaths (const juce::StringArray& paths, const juce::String& label);
    void applyFilter();
    void saveFavourites();
    void startAnalysis();
    void editMyTags (const juce::StringArray& paths);
    void showRowMenu (int row);
    juce::String loadedInDeck (const juce::StringArray& files, const juce::File& folder) const;   // «plato A» si está cargada
    void afterRemoval (const juce::StringArray& files, const juce::StringArray& folders);
    void trashInBackground (juce::Array<juce::File> items, juce::StringArray songs, juce::StringArray folders, bool forever);

    AppContext& ctx;
    std::vector<LibEntry> all;
    std::vector<int> visible;
    int sortColumn = 0; bool sortForwards = true;
    int generation = 0;
    bool scanning = false;
    juce::File currentFolder;
    juce::StringArray favourites;

    juce::TreeView tree;
    std::unique_ptr<juce::TreeViewItem> treeRoot;
    juce::TextButton addFolder { T ("+ Añadir carpeta") }, removeFolder { "Quitar" }, analyze { T ("Analizar BPM y tono") };
    juce::ToggleButton recursive { "Incluir subcarpetas" };
    SearchBox search;
    ZoomTable table { "pistas", this };
    float textScale = 1.0f;
    juce::Font cellFont (float h, bool bold = false) const { return uiFont (h * textScale, bold); }
    void applyTextScale();
    juce::Label status;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::Rectangle<int> leftPanel, rightPanel;
    juce::TextButton tools { T ("Herramientas ▾") };
};
} // namespace torna
