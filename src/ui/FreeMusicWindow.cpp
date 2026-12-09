// TornaDJ — música libre
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "FreeMusicWindow.h"
#include "Fullscreen.h"
#include "free/FreeMusic.h"
#include "library/Library.h"

namespace torna
{
using namespace freemusic;

class FreeMusicWindow::Content : public juce::Component, public juce::TableListBoxModel
{
public:
    explicit Content (AppContext& c) : ctx (c)
    {
        auto* st = ctx.props.getUserSettings();
        source.addItemList ({ T ("Jamendo (600.000 canciones, todo Creative Commons)"), T ("Internet Archive (netlabels y grabaciones libres)"),
                              T ("ccMixter (remezclas, acapellas e instrumentales)") }, 1);
        source.setSelectedItemIndex (st->getIntValue ("freeSource", 0), juce::dontSendNotification);
        source.onChange = [this] { ctx.props.getUserSettings()->setValue ("freeSource", source.getSelectedItemIndex()); layoutKey(); };
        query.setTextToShowWhenEmpty (T ("Busca un género, un ambiente o un artista: cumbia, salsa, house, lo-fi, boda…"), colours::dim);
        query.onEscapeKey = [this] { query.clearSearch(); };   // Esc o la ✕ vacían la búsqueda
        query.onReturnKey = [this] { runSearch(); };
        searchBtn.setButtonText (T ("Buscar")); setAccent (searchBtn, colours::loop);
        searchBtn.onClick = [this] { runSearch(); };
        key.setText (st->getValue ("jamendoKey"), juce::dontSendNotification);
        key.setTextToShowWhenEmpty (T ("Clave gratuita de Jamendo (client_id): créala en devportal.jamendo.com"), colours::dim);
        key.onTextChange = [this] { ctx.props.getUserSettings()->setValue ("jamendoKey", key.getText().trim()); };
        onlyCommercial.setButtonText (T ("Solo las que puedo usar en eventos pagados (sin «NC»)"));
        onlyCommercial.setToggleState (st->getBoolValue ("freeCommercial", true), juce::dontSendNotification);
        onlyCommercial.onClick = [this] { ctx.props.getUserSettings()->setValue ("freeCommercial", onlyCommercial.getToggleState()); refilter(); };
        get.setButtonText (T ("Descargar a mi música"));
        getA.setButtonText (T ("Descargar a A")); getB.setButtonText (T ("Descargar a B"));
        get.onClick = [this] { fetchSelected (-1); };
        getA.onClick = [this] { fetchSelected (0); };
        getB.onClick = [this] { fetchSelected (1); };
        getAll.setButtonText (T ("Descargar todas"));
        getAll.onClick = [this] { table.selectRangeOfRows (0, (int) shown.size()); fetchSelected (-1); };
        credits.setButtonText (T ("Créditos…"));
        credits.setTooltip (T ("Texto con la atribución de las canciones elegidas (o de todas las de la lista), para la descripción de una mezcla o el programa del evento."));
        credits.onClick = [this] { copyCredits(); };
        fillLists();
        toList.onChange = [this]
        {
            if (toList.getSelectedId() == 2)   // nueva lista
            {
                auto* aw = new juce::AlertWindow (T ("Nueva lista"), T ("Nombre de la lista para las canciones descargadas:"), juce::MessageBoxIconType::NoIcon);
                aw->addTextEditor ("n", query.getText().trim().isNotEmpty() ? T ("Libre: ") + query.getText().trim() : T ("Música libre"));
                aw->addButton (T ("Crear"), 1, juce::KeyPress (juce::KeyPress::returnKey));
                aw->addButton (T ("Cancelar"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
                juce::Component::SafePointer<Content> safe (this);
                aw->enterModalState (true, juce::ModalCallbackFunction::create ([safe, aw] (int r)
                {
                    if (safe == nullptr) return;
                    const auto name = aw->getTextEditorContents ("n").trim();
                    if (r == 1 && name.isNotEmpty())
                    {
                        safe->ctx.library.createPlaylist (name);
                        if (safe->ctx.listsChanged) safe->ctx.listsChanged();
                        safe->fillLists (name);
                    }
                    else safe->toList.setSelectedId (1, juce::dontSendNotification);
                }), true);
            }
        };
        openFolder.setButtonText (T ("Abrir la carpeta"));
        openFolder.onClick = [] { auto f = folderFor (Source::Jamendo).getParentDirectory(); f.createDirectory(); openExternal (f.getFullPathName()); };
        auto& h = table.getHeader();
        h.addColumn (T ("Título"), 1, 260); h.addColumn (T ("Artista"), 2, 170); h.addColumn (T ("Duración"), 3, 70);
        h.addColumn (T ("Licencia"), 4, 130); h.addColumn (T ("Género / álbum"), 5, 160);
        h.setStretchToFitActive (true);
        table.setRowHeight (26); table.setMultipleSelectionEnabled (true);
        table.setColour (juce::ListBox::backgroundColourId, colours::well);
        for (auto* x : std::initializer_list<juce::Component*> { &source, &query, &searchBtn, &key, &onlyCommercial, &get, &getA, &getB, &getAll, &credits, &toList, &openFolder, &table }) addAndMakeVisible (x);
        layoutKey();
        setSize (960, 640);
    }

    void layoutKey() { key.setVisible (source.getSelectedItemIndex() == 0); resized(); }

    void fillLists (const juce::String& select = {})
    {
        toList.clear (juce::dontSendNotification);
        toList.addItem (T ("Solo a mi música (sin lista)"), 1);
        toList.addItem (T ("Nueva lista…"), 2);
        int id = 3;
        for (const auto& p : ctx.library.playlists())
            if (! p.smart) { toList.addItem (T ("Y a la lista «") + p.name + T ("»"), id); if (p.name == select) toList.setSelectedId (id, juce::dontSendNotification); ++id; }
        if (toList.getSelectedId() == 0) toList.setSelectedId (1, juce::dontSendNotification);
    }
    juce::String targetList() const
    {
        if (toList.getSelectedId() < 3) return {};
        return toList.getText().fromFirstOccurrenceOf (T ("«"), false, false).upToLastOccurrenceOf (T ("»"), false, false);
    }

    void copyCredits()
    {
        std::vector<Item> items;
        for (int i = 0; i < table.getNumSelectedRows(); ++i) { const int r = table.getSelectedRow (i); if (r >= 0 && r < (int) shown.size()) items.push_back (shown[(size_t) r]); }
        if (items.empty()) items = shown;
        if (items.empty()) { status = T ("Busca canciones primero"); repaint(); return; }
        juce::String text;
        for (auto& it : items) text << "- " << attribution (it) << "\n";
        juce::SystemClipboard::copyTextToClipboard (text);
        status = T ("Créditos de ") + juce::String ((int) items.size()) + T (" canciones copiados: pégalos donde quieras. (De tus listas: menú de la lista › Exportar › Créditos de la música libre.)");
        repaint();
    }

    void runSearch()
    {
        if (busy) return;
        busy = true; status = T ("Buscando en ") + sourceName ((Source) source.getSelectedItemIndex()) + T ("…"); repaint();
        const auto src = (Source) source.getSelectedItemIndex();
        const auto q = query.getText(), k = key.getText();
        juce::Component::SafePointer<Content> safe (this);
        launchBackground ([safe, src, q, k]
        {
            juce::String err;
            auto res = search (src, q, k, err);
            juce::MessageManager::callAsync ([safe, res = std::move (res), err]
            {
                if (safe == nullptr) return;
                safe->busy = false;
                safe->found = res;
                safe->refilter();
                safe->status = err.isNotEmpty() ? err : juce::String (safe->shown.size()) + T (" canciones. Elige una o varias y descárgalas: quedan en Música/TornaDJ Música libre con su licencia al lado.");
                safe->repaint();
            });
        }, 8);
    }

    void refilter()
    {
        shown.clear();
        for (auto& it : found) if (! onlyCommercial.getToggleState() || it.commercialOk()) shown.push_back (it);
        table.updateContent(); table.repaint();
    }

    void fetchSelected (int deck)
    {
        std::vector<Item> items;
        for (int i = 0; i < table.getNumSelectedRows(); ++i) { const int r = table.getSelectedRow (i); if (r >= 0 && r < (int) shown.size()) items.push_back (shown[(size_t) r]); }
        if (items.empty()) { status = T ("Elige una canción de la lista"); repaint(); return; }
        if (deck >= 0) items.resize (1);
        status = T ("Descargando ") + juce::String ((int) items.size()) + T (" canción(es)…"); repaint();
        juce::Component::SafePointer<Content> safe (this);
        auto stop = std::make_shared<std::atomic<bool>> (false);
        const int task = ctx.tasks.begin (T ("Música libre: ") + juce::String ((int) items.size()) + T (" canción(es)"), [stop] { stop->store (true); });
        auto* tasks = &ctx.tasks;
        const auto list = targetList();
        launchBackground ([safe, items, deck, stop, task, tasks, list]
        {
            juce::Array<juce::File> ok; juce::String lastErr; juce::StringArray failed, blockedPages;
            int k = 0;
            for (auto& it : items)
            {
                if (stop->load()) break;
                tasks->progress (task, (float) k++ / (float) items.size(), it.title);
                juce::File f; juce::String err;
                if (download (it, f, err, [stop] { return stop->load(); })) ok.add (f);
                else
                {
                    failed.add (T ("«") + it.title + T ("»"));
                    lastErr = err;
                    if (it.source == Source::CcMixter && err.startsWith (T ("ccMixter no deja")) && it.pageUrl.isNotEmpty()) blockedPages.add (it.pageUrl);
                }
            }
            const int total = (int) items.size();
            tasks->end (task, juce::String (ok.size()) + "/" + juce::String ((int) items.size()), ok.isEmpty() && ! items.empty());
            juce::MessageManager::callAsync ([safe, ok, lastErr, failed, blockedPages, total, deck, list]
            {
                if (safe == nullptr) return;
                auto& c = safe->ctx;
                if (! ok.isEmpty())
                {
                    c.library.analyzeSoon (ok, [] (LibEntry) {});
                    if (deck >= 0) c.loadFile (deck, ok[0]);
                    // la carpeta aparece sola en «Carpetas de música» y, si se eligió, las canciones van a la lista
                    if (c.addLibraryFolder) c.addLibraryFolder (ok[0].getParentDirectory().getParentDirectory());
                    if (list.isNotEmpty())
                    {
                        juce::StringArray paths;
                        for (auto& f : ok) paths.add (f.getFullPathName());
                        c.library.addToPlaylist (list, paths);
                        if (c.listsChanged) c.listsChanged();
                    }
                }
                // siempre dice cuántas se agregaron de cuántas, y por qué fallaron las demás
                juce::String st = T ("Descargadas ") + juce::String (ok.size()) + T (" de ") + juce::String (total);
                if (! ok.isEmpty())
                    st << T (" (ya están en tu biblioteca, carpeta Música/TornaDJ Música libre")
                       << (list.isNotEmpty() ? T (", y en la lista «") + list + T ("»") : juce::String()) << ")";
                st << ". ";
                if (! failed.isEmpty())
                    st << T ("No se pudieron descargar: ") << failed.joinIntoString (", ") << T (". Motivo: ") << lastErr << ".";
                safe->status = st;
                // la primera bloqueada se abre en su página para bajarla a mano
                if (! blockedPages.isEmpty()) openExternal (blockedPages[0]);
                c.notify (safe->status);
                safe->repaint();
            });
        }, 8);
    }

    int getNumRows() override { return (int) shown.size(); }
    void paintRowBackground (juce::Graphics& g, int row, int, int, bool sel) override
    { g.fillAll (sel ? colours::panel2 : (row % 2 ? colours::well : colours::well.brighter (0.03f))); }
    void paintCell (juce::Graphics& g, int row, int col, int w, int h, bool) override
    {
        if (row < 0 || row >= (int) shown.size()) return;
        const auto& it = shown[(size_t) row];
        juce::String s;
        switch (col)
        {
            case 1: s = it.title; break;
            case 2: s = it.artist; break;
            case 3: s = it.duration > 0 ? juce::String ((int) it.duration / 60) + ":" + juce::String ((int) it.duration % 60).paddedLeft ('0', 2) : juce::String(); break;
            case 4: s = it.license; break;
            case 5: s = it.genre.isNotEmpty() ? it.genre : it.album; break;
            default: break;
        }
        g.setColour (col == 4 && ! it.commercialOk() ? colours::cue : colours::text);
        g.setFont (uiFont (12.5f));
        g.drawText (s, 6, 0, w - 8, h, juce::Justification::centredLeft, true);
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        g.setColour (colours::text); g.setFont (uiFont (12.5f));
        g.drawFittedText (status, statusArea, juce::Justification::topLeft, 2);
        g.setColour (colours::dim); g.setFont (uiFont (11.5f));
        g.drawFittedText (T ("Música con licencia Creative Commons: gratis y legal para mezclar. Con «BY» hay que citar al artista (TornaDJ guarda el texto en un .txt junto a cada canción). ")
                          + T ("«NC» (no comercial) no sirve para eventos pagados. «ND» no permite publicar mezclas que la modifiquen."), help.withTrimmedTop (6), juce::Justification::topLeft, 3, 1.0f);
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced (12);
        auto top = r.removeFromTop (28);
        source.setBounds (top.removeFromLeft (360)); top.removeFromLeft (8);
        searchBtn.setBounds (top.removeFromRight (100)); top.removeFromRight (8);
        query.setBounds (top);
        r.removeFromTop (6);
        if (key.isVisible()) { key.setBounds (r.removeFromTop (26)); r.removeFromTop (6); }
        onlyCommercial.setBounds (r.removeFromTop (24));
        r.removeFromTop (6);
        help = r.removeFromBottom (44);
        auto bottom = r.removeFromBottom (30);
        get.setBounds (bottom.removeFromLeft (170)); bottom.removeFromLeft (6);
        getAll.setBounds (bottom.removeFromLeft (130)); bottom.removeFromLeft (6);
        getA.setBounds (bottom.removeFromLeft (150)); bottom.removeFromLeft (6);
        getB.setBounds (bottom.removeFromLeft (150));
        openFolder.setBounds (bottom.removeFromRight (130)); bottom.removeFromRight (6);
        credits.setBounds (bottom.removeFromRight (100));
        r.removeFromBottom (6);
        toList.setBounds (r.removeFromBottom (26).removeFromLeft (420));
        r.removeFromBottom (6);
        statusArea = r.removeFromBottom (36);
        r.removeFromBottom (4);
        table.setBounds (r);
    }
private:
    AppContext& ctx;
    juce::ComboBox source;
    SearchBox query;
    juce::TextEditor key;
    juce::TextButton searchBtn, get, getA, getB, getAll, credits, openFolder;
    juce::ComboBox toList;
    juce::ToggleButton onlyCommercial;
    juce::TableListBox table { "libre", this };
    std::vector<Item> found, shown;
    juce::String status;
    juce::Rectangle<int> statusArea, help;
    bool busy = false;
};

FreeMusicWindow::FreeMusicWindow (AppContext& c)
    : juce::DocumentWindow (T ("TornaDJ · Música libre"), colours::panel, juce::DocumentWindow::allButtons)
{
    setUsingNativeTitleBar (true);
    setContentOwned (new Content (c), true);
    setResizable (true, false);
    centreWithSize (getWidth(), getHeight()); setupToolWindow (*this);
}
} // namespace torna
