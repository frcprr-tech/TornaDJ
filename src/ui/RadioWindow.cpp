// TornaDJ — radios por Internet
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "RadioWindow.h"
#include "Fullscreen.h"
#include "library/Library.h"

namespace torna
{
std::vector<radio::Station> RadioWindow::loadFavourites()
{
    std::vector<radio::Station> v;
    const auto f = Library::dataDirectory().getChildFile ("radios.json");
    // el var tiene que vivir mientras se recorre la lista (antes era un temporal: TornaDJ se cerraba al abrir las radios)
    const auto parsed = juce::JSON::parse (f);
    if (auto* arr = parsed.getArray())
        for (auto& x : *arr) v.push_back (radio::Station::fromVar (x));
    return v;
}

void RadioWindow::saveFavourites (const std::vector<radio::Station>& v)
{
    juce::Array<juce::var> arr;
    for (auto& s : v) arr.add (s.toVar());
    Library::dataDirectory().getChildFile ("radios.json").replaceWithText (juce::JSON::toString (juce::var (arr)));
}

class RadioWindow::Content : public juce::Component, public juce::ListBoxModel
{
public:
    Content (AppContext& c, Hooks& h) : ctx (c), hooks (h)
    {
        favourites = loadFavourites();
        search.setTextToShowWhenEmpty (T ("Nombre o género: salsa, vallenato, noticias, Tropicana…"), colours::dim);
        search.onEscapeKey = [this] { search.clearSearch(); };   // Esc o la ✕ vacían la búsqueda
        search.onReturnKey = [this] { runSearch(); };
        addAndMakeVisible (search);
        country.addItem (T ("Todos los países"), 1);
        country.addItem ("Colombia", 2);
        country.addItem (T ("México"), 3);
        country.addItem (T ("España"), 4);
        country.addItem ("Argentina", 5);
        country.addItem ("Venezuela", 6);
        country.addItem ("Estados Unidos", 7);
        country.setSelectedId (ctx.props.getUserSettings()->getIntValue ("radioCountry", 2), juce::dontSendNotification);
        country.onChange = [this] { ctx.props.getUserSettings()->setValue ("radioCountry", country.getSelectedId()); };
        addAndMakeVisible (country);
        go.setButtonText (T ("Buscar"));
        go.onClick = [this] { runSearch(); };
        addAndMakeVisible (go);
        mine.setButtonText (T ("★ Mis emisoras"));
        mine.setClickingTogglesState (false);
        mine.onClick = [this] { showingFavourites = true; refreshList(); };
        addAndMakeVisible (mine);
        byUrl.setButtonText (T ("+ Por dirección…"));
        byUrl.onClick = [this] { addByUrl(); };
        addAndMakeVisible (byUrl);
        list.setRowHeight (44);
        list.setColour (juce::ListBox::backgroundColourId, colours::well);
        addAndMakeVisible (list);
        setSize (820, 560);
        showingFavourites = true;
        refreshList();
    }

    void runSearch()
    {
        static const char* codes[] = { "", "", "CO", "MX", "ES", "AR", "VE", "US" };
        const auto q = search.getText();
        const juce::String cc = codes[juce::jlimit (0, 7, country.getSelectedId())];
        status = T ("Buscando en el directorio libre radio-browser.info…");
        repaint();
        juce::Component::SafePointer<Content> safe (this);
        launchBackground ([safe, q, cc]
        {
            juce::String err;
            auto found = radio::search (q, cc, err);
            juce::MessageManager::callAsync ([safe, found, err]
            {
                if (safe == nullptr) return;
                safe->results = found;
                safe->showingFavourites = false;
                safe->status = err.isNotEmpty() ? T ("No se pudo buscar: ") + err
                                                : juce::String ((int) found.size()) + T (" emisoras encontradas · ★ para guardarla · A/B para ponerla en un plato");
                safe->refreshList();
            });
        }, 5);
    }

    void addByUrl()
    {
        auto* w = new juce::AlertWindow (T ("Emisora por dirección"), T ("Pega la dirección del flujo de la emisora (http… o https…, también .pls y .m3u)."), juce::MessageBoxIconType::NoIcon);
        w->addTextEditor ("name", {}, T ("Nombre"));
        w->addTextEditor ("url", {}, T ("Dirección"));
        w->addButton (T ("Guardar"), 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton (T ("Cancelar"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
        juce::Component::SafePointer<Content> safe (this);
        w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w] (int r)
        {
            if (safe == nullptr || r != 1) return;
            radio::Station s;
            s.name = w->getTextEditorContents ("name").trim();
            s.url = w->getTextEditorContents ("url").trim();
            if (! s.url.startsWithIgnoreCase ("http")) { safe->ctx.notify (T ("La dirección debe empezar por http:// o https://")); return; }
            if (s.name.isEmpty()) s.name = s.url.fromFirstOccurrenceOf ("//", false, false).upToFirstOccurrenceOf ("/", false, false);
            safe->favourites.push_back (s);
            saveFavourites (safe->favourites);
            safe->showingFavourites = true;
            safe->refreshList();
        }), true);
    }

    std::vector<radio::Station>& shown() { return showingFavourites ? favourites : results; }
    bool isFavourite (const radio::Station& s) const
    {
        return std::any_of (favourites.begin(), favourites.end(), [&] (const radio::Station& f) { return f.url == s.url; });
    }
    void toggleFavourite (const radio::Station& s)
    {
        // un doble clic en la ★ (o dos clics seguidos) la guardaba y la volvía a quitar al instante: parecía que
        // «no se guardaba». Ahora el segundo clic en menos de medio segundo sobre la misma emisora no cuenta.
        const auto now = juce::Time::getMillisecondCounterHiRes();
        if (s.url == lastToggledUrl && now - lastToggleMs < 500.0) return;
        lastToggledUrl = s.url; lastToggleMs = now;
        auto it = std::find_if (favourites.begin(), favourites.end(), [&] (const radio::Station& f) { return f.url == s.url; });
        const bool removing = it != favourites.end();
        if (removing) favourites.erase (it); else favourites.push_back (s);
        saveFavourites (favourites);
        // comprobar que de verdad quedó guardada (disco lleno, carpeta sin permiso…)
        const auto back = loadFavourites();
        const bool there = std::any_of (back.begin(), back.end(), [&] (const radio::Station& f) { return f.url == s.url; });
        if (removing == there) ctx.notify (T ("No se pudo guardar la lista de emisoras en ") + Library::dataDirectory().getChildFile ("radios.json").getFullPathName());
        else ctx.notify (removing ? T ("Quitada de ★ Mis emisoras: ") + s.name : T ("Guardada en ★ Mis emisoras: ") + s.name);
        refreshList();
    }
    juce::String lastToggledUrl;
    double lastToggleMs = 0;

    void refreshList()
    {
        mine.setToggleState (showingFavourites, juce::dontSendNotification);
        if (showingFavourites && favourites.empty()) status = T ("Aún no tienes emisoras guardadas: busca una arriba (por ejemplo «salsa» o «Tropicana») y pulsa ★.");
        else if (showingFavourites) status = juce::String ((int) favourites.size()) + T (" emisoras guardadas · A/B: ponerla en un plato · clic derecho: quitar");
        list.updateContent();
        list.repaint();
        repaint();
    }

    int getNumRows() override { return (int) shown().size(); }
    void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected) override
    {
        auto& v = shown();
        if (row < 0 || row >= (int) v.size()) return;
        const auto& s = v[(size_t) row];
        g.fillAll (selected ? colours::panel2 : (row % 2 ? colours::well : colours::well.brighter (0.03f)));
        const int nb = ctx.fourDecks ? 4 : 2;
        const int right = 40 + nb * 34;
        g.setColour (isFavourite (s) ? colours::hot : colours::dim);
        g.setFont (uiFont (18.0f));
        g.drawText (T ("★"), w - 38, 0, 30, h, juce::Justification::centred);
        for (int d = 0; d < nb; ++d)
        {
            auto r = juce::Rectangle<int> (w - right + d * 34, 9, 30, h - 18);
            g.setColour (colours::forDeck (d).withAlpha (0.25f));
            g.fillRoundedRectangle (r.toFloat(), 4.0f);
            g.setColour (colours::forDeck (d));
            g.setFont (uiFont (13.0f, true));
            g.drawText (deckLetter (d), r, juce::Justification::centred);
        }
        g.setColour (colours::text);
        g.setFont (uiFont (14.0f, true));
        g.drawText (s.name, 12, 4, w - right - 20, h / 2, juce::Justification::centredLeft, true);
        g.setColour (colours::dim);
        g.setFont (uiFont (11.5f));
        juce::StringArray bits;
        if (s.country.isNotEmpty()) bits.add (s.country);
        if (s.tags.isNotEmpty()) bits.add (s.tags.replace (",", ", ").substring (0, 60));
        if (s.codec.isNotEmpty()) bits.add (s.codec + (s.bitrate > 0 ? " " + juce::String (s.bitrate) + " kbps" : juce::String()));
        g.drawText (bits.joinIntoString (T ("  ·  ")), 12, h / 2, w - right - 20, h / 2 - 4, juce::Justification::centredLeft, true);
    }
    void listBoxItemClicked (int row, const juce::MouseEvent& e) override
    {
        auto& v = shown();
        if (row < 0 || row >= (int) v.size()) return;
        const auto s = v[(size_t) row];
        const int w = list.getWidth() - list.getVerticalScrollBar().getWidth();
        const int nb = ctx.fourDecks ? 4 : 2;
        const int right = 40 + nb * 34;
        if (e.mods.isPopupMenu())
        {
            juce::PopupMenu m;
            for (int d = 0; d < nb; ++d) m.addItem (T ("Poner en el plato ") + deckLetter (d), [this, d, s] { if (hooks.play) hooks.play (d, s); });
            m.addItem (isFavourite (s) ? T ("Quitar de mis emisoras") : T ("Guardar en mis emisoras"), [this, s] { toggleFavourite (s); });
            if (s.homepage.isNotEmpty()) m.addItem (T ("Abrir la página de la emisora"), [s] { openExternal (s.homepage); });
            m.showMenuAsync ({});
            return;
        }
        if (e.x >= w - 40) { toggleFavourite (s); return; }
        for (int d = 0; d < nb; ++d)
            if (e.x >= w - right + d * 34 && e.x < w - right + d * 34 + 30) { if (hooks.play) hooks.play (d, s); return; }
    }
    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override
    {
        auto& v = shown();
        if (row >= 0 && row < (int) v.size() && hooks.play) hooks.play (0, v[(size_t) row]);
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        g.setColour (colours::dim);
        g.setFont (uiFont (12.0f));
        g.drawText (status, statusArea, juce::Justification::centredLeft, true);
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced (12);
        auto top = r.removeFromTop (30);
        mine.setBounds (top.removeFromLeft (130)); top.removeFromLeft (8);
        byUrl.setBounds (top.removeFromRight (130)); top.removeFromRight (8);
        go.setBounds (top.removeFromRight (80)); top.removeFromRight (6);
        country.setBounds (top.removeFromRight (160)); top.removeFromRight (6);
        search.setBounds (top);
        r.removeFromTop (6);
        statusArea = r.removeFromTop (22);
        r.removeFromTop (4);
        list.setBounds (r);
    }
private:
    AppContext& ctx;
    Hooks& hooks;
    SearchBox search;
    juce::ComboBox country;
    juce::TextButton go, mine, byUrl;
    juce::ListBox list { "radios", this };
    std::vector<radio::Station> favourites, results;
    bool showingFavourites = true;
    juce::String status;
    juce::Rectangle<int> statusArea;
};

RadioWindow::RadioWindow (AppContext& c, Hooks h)
    : juce::DocumentWindow (T ("TornaDJ · Radios por Internet"), colours::panel, juce::DocumentWindow::allButtons), hooks (std::move (h))
{
    setUsingNativeTitleBar (true);
    setContentOwned (new Content (c, hooks), true);
    setResizable (true, false);
    centreWithSize (getWidth(), getHeight()); setupToolWindow (*this);
}
} // namespace torna
