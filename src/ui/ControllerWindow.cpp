// TornaDJ — presets de controladoras
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ControllerWindow.h"
#include "midi/Hid.h"
#include "midi/MidiMapper.h"
#include "net/Http.h"

namespace torna
{
class ControllerWindow::Content : public juce::Component, public juce::ListBoxModel
{
public:
    Content (AppContext& c, std::function<void()>& ch) : ctx (c), changed (ch)
    {
        search.setTextToShowWhenEmpty (T ("Marca o modelo: DDJ-400, Inpulse, Mixtrack, FLX4…"), colours::dim);
        search.onEscapeKey = [this] { search.clearSearch(); };   // Esc o la ✕ vacían la búsqueda
        search.onTextChange = [this] { filter(); };
        addAndMakeVisible (search);
        online.setButtonText (T ("Ver el catálogo en línea (más de 200)"));
        online.onClick = [this] { loadOnline(); };
        addAndMakeVisible (online);
        apply.setButtonText (T ("Aplicar a mi controladora"));
        setAccent (apply, colours::loop);
        apply.onClick = [this] { applySelected(); };
        addAndMakeVisible (apply);
        exportBtn.setButtonText (T ("Exportar mi asignación…"));
        exportBtn.onClick = [this] { exportMine(); };
        importBtn.setButtonText (T ("Importar un archivo…"));
        importBtn.onClick = [this] { importFile(); };
        addAndMakeVisible (exportBtn); addAndMakeVisible (importBtn);
        list.setRowHeight (30);
        list.setColour (juce::ListBox::backgroundColourId, colours::well);
        addAndMakeVisible (list);
        all = presets::localPresets();
        // controladoras HID (las que no aparecen como MIDI)
        hidBox.setTextWhenNothingSelected (T ("Controladora HID (sin MIDI)…"));
        hidBox.onChange = [this] { connectHid(); };
        hidRefresh.setButtonText (T ("Buscar"));
        hidRefresh.onClick = [this] { fillHid(); };
        addAndMakeVisible (hidBox); addAndMakeVisible (hidRefresh);
        fillHid();
        // controladoras conectadas: se propone la que más se parece
        for (auto& d : juce::MidiInput::getAvailableDevices()) devices.add (d.name);
        filter();
        setSize (780, 620);
    }

    void fillHid()
    {
        hidDevices = HidBridge::list();
        hidBox.clear (juce::dontSendNotification);
        hidBox.addItem (T ("Ninguna"), 1);
        for (auto& d : hidDevices)
            hidBox.addItem ((HidBridge::isDjVendor (d.vendor) ? juce::String::fromUTF8 ("🎛 ") : juce::String()) + d.name + "  (" + d.path + ")", hidBox.getNumItems() + 1);
        if (ctx.hid != nullptr && ctx.hid->isOpen())
            for (size_t i = 0; i < hidDevices.size(); ++i) if (hidDevices[i].path == ctx.hid->currentPath()) hidBox.setSelectedId ((int) i + 2, juce::dontSendNotification);
        if (hidDevices.empty()) hidBox.setTextWhenNothingSelected (T ("No se encontró ninguna controladora HID"));
    }
    void connectHid()
    {
        if (ctx.hid == nullptr) return;
        const int i = hidBox.getSelectedId() - 2;
        auto* st = ctx.props.getUserSettings();
        if (i < 0) { ctx.hid->close(); st->setValue ("hidDevice", juce::String()); status = T ("Controladora HID desconectada."); repaint(); return; }
        juce::String err;
        if (! ctx.hid->open (hidDevices[(size_t) i].path, err)) { status = err; repaint(); return; }
        st->setValue ("hidDevice", hidDevices[(size_t) i].name);
        status = T ("Conectada: ") + hidDevices[(size_t) i].name + T (". Asígnala con «Aprender» en Ajustes → Controladora MIDI: pulsa «Aprender» en una acción y mueve el control (botón, fader o rueda).");
        repaint();
    }

    void filter()
    {
        shown.clear();
        const auto q = search.getText().toLowerCase().replaceCharacters ("-_", "  ");
        for (auto& a : all)
            if (q.isEmpty() || a.name.toLowerCase().replaceCharacters ("-_", "  ").contains (q)) shown.push_back (a);
        if (q.isEmpty() && ! devices.isEmpty())
            std::stable_sort (shown.begin(), shown.end(), [this] (auto& a, auto& b) { return best (a) > best (b); });
        list.updateContent(); list.repaint();
        if (all.empty()) status = T ("No hay presets en este equipo. Pulsa «Ver el catálogo en línea» (los de Mixxx, libres) o instala Mixxx (sudo dnf install mixxx).");
        else status = juce::String ((int) all.size()) + T (" presets. ") + (devices.isEmpty() ? T ("No hay controladoras conectadas ahora.")
                                                                                             : T ("Conectada: ") + devices.joinIntoString (", ") + T (" (las que más se parecen van primero)."));
        repaint();
    }
    int best (const presets::Available& a) const { int s = 0; for (auto& d : devices) s = juce::jmax (s, presets::matchScore (d, a.name)); return s; }

    void loadOnline()
    {
        status = T ("Descargando la lista de presets de Mixxx…"); repaint();
        juce::Component::SafePointer<Content> safe (this);
        launchBackground ([safe]
        {
            juce::String err;
            auto cat = presets::onlineCatalogue (err);
            juce::MessageManager::callAsync ([safe, cat, err]
            {
                if (safe == nullptr) return;
                if (cat.empty()) { safe->status = T ("No se pudo descargar el catálogo: ") + err; safe->repaint(); return; }
                for (auto& c : cat)
                    if (std::none_of (safe->all.begin(), safe->all.end(), [&] (auto& a) { return a.file.getFileName() == c.file.getFileName(); }))
                        safe->all.push_back (c);
                std::sort (safe->all.begin(), safe->all.end(), [] (auto& a, auto& b) { return a.name.compareIgnoreCase (b.name) < 0; });
                safe->filter();
            });
        }, 5);
    }

    void applySelected()
    {
        const int row = list.getSelectedRow();
        if (row < 0 || row >= (int) shown.size()) { ctx.notify (T ("Elige una controladora de la lista")); return; }
        const auto a = shown[(size_t) row];
        juce::Component::SafePointer<Content> safe (this);
        auto finish = [safe] (const juce::File& f)
        {
            if (safe == nullptr) return;
            if (! f.existsAsFile()) { safe->status = T ("No se pudo descargar el preset"); safe->repaint(); return; }
            safe->applyFile (f);
        };
        if (a.file.existsAsFile()) { finish (a.file); return; }
        status = T ("Descargando «") + a.name + T ("»…"); repaint();
        launchBackground ([a, finish]
        {
            net::download (a.url, a.file, 30);
            juce::MessageManager::callAsync ([finish, f = a.file] { finish (f); });
        }, 5);
    }

    void applyFile (const juce::File& f)
    {
        const auto text = f.loadFileAsString();
        const auto p = f.hasFileExtension ("json") ? presets::fromTornaJson (text) : presets::parseMixxx (text, f.getFileName());
        if (p.entries.empty()) { status = T ("Ese archivo no tiene controles que TornaDJ entienda."); repaint(); return; }
        const int n = ctx.midi.applyPreset (p, true);
        ctx.props.getUserSettings()->setValue ("midiMap", ctx.midi.toString());
        ctx.props.getUserSettings()->setValue ("midiPreset", p.name);
        int scripts = 0; for (auto& e : p.entries) scripts += e.fromScript ? 1 : 0;
        status = T ("«") + p.name + T ("» aplicado: ") + juce::String (n) + T (" controles asignados")
                 + (scripts > 0 ? T (" (") + juce::String (scripts) + T (" deducidos de su programa)") : juce::String())
                 + (p.skipped > 0 ? T (". ") + juce::String (p.skipped) + T (" controles de esa controladora no tienen equivalente en TornaDJ") : juce::String())
                 + T (". Revisa y completa en Ajustes → Controladora MIDI con «Aprender».");
        ctx.notify (T ("Controladora: «") + p.name + T ("» aplicada (") + juce::String (n) + T (" controles)"));
        if (changed) changed();
        repaint();
    }

    void exportMine()
    {
        chooser = std::make_unique<juce::FileChooser> (T ("Guardar mi asignación"), juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("mi-controladora.tornadj.json"), "*.json");
        juce::Component::SafePointer<Content> safe (this);
        chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting, [safe] (const juce::FileChooser& fc)
        {
            if (safe == nullptr || fc.getResult() == juce::File()) return;
            const auto name = safe->devices.isEmpty() ? T ("Mi controladora") : safe->devices[0];
            fc.getResult().replaceWithText (presets::toTornaJson (safe->ctx.midi.currentAsPreset (name)));
            safe->ctx.notify (T ("Asignación guardada: ") + fc.getResult().getFileName());
        });
    }
    void importFile()
    {
        chooser = std::make_unique<juce::FileChooser> (T ("Importar un preset (TornaDJ .json o Mixxx .midi.xml)"), juce::File::getSpecialLocation (juce::File::userHomeDirectory), "*.json;*.xml");
        juce::Component::SafePointer<Content> safe (this);
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [safe] (const juce::FileChooser& fc)
        {
            if (safe != nullptr && fc.getResult().existsAsFile()) safe->applyFile (fc.getResult());
        });
    }

    int getNumRows() override { return (int) shown.size(); }
    void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected) override
    {
        if (row < 0 || row >= (int) shown.size()) return;
        const auto& a = shown[(size_t) row];
        g.fillAll (selected ? colours::panel2 : (row % 2 ? colours::well : colours::well.brighter (0.03f)));
        const int sc = best (a);
        g.setColour (sc >= 5 ? colours::loop : colours::text);
        g.setFont (uiFont (13.5f, sc >= 5));
        g.drawText (a.name + (sc >= 5 ? T ("   ← la tuya") : juce::String()), 10, 0, w - 140, h, juce::Justification::centredLeft, true);
        g.setColour (colours::dim);
        g.setFont (uiFont (11.0f));
        g.drawText (a.file.existsAsFile() ? T ("en este equipo") : T ("en línea"), w - 120, 0, 110, h, juce::Justification::centredRight);
    }
    void listBoxItemDoubleClicked (int, const juce::MouseEvent&) override { applySelected(); }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        g.setColour (colours::dim);
        g.setFont (uiFont (12.0f));
        g.drawFittedText (T ("TornaDJ usa las asignaciones libres de Mixxx: botones, faders, perillas y ruedas de cientos de controladoras. "
                             "Las luces se encienden con los mismos números. Lo que dependa de funciones especiales de la controladora (pads en modos, efectos avanzados) "
                             "puedes completarlo con «Aprender»."), getLocalBounds().reduced (14).removeFromTop (48), juce::Justification::topLeft, 3);
        g.setColour (colours::text);
        g.drawFittedText (status, statusArea, juce::Justification::topLeft, 3);
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced (14);
        r.removeFromTop (54);
        auto top = r.removeFromTop (30);
        online.setBounds (top.removeFromRight (270)); top.removeFromRight (8);
        search.setBounds (top);
        r.removeFromTop (8);
        auto hidRow = r.removeFromBottom (30);
        hidRefresh.setBounds (hidRow.removeFromRight (90)); hidRow.removeFromRight (8);
        hidBox.setBounds (hidRow);
        r.removeFromBottom (8);
        auto bottom = r.removeFromBottom (32);
        apply.setBounds (bottom.removeFromRight (220));
        exportBtn.setBounds (bottom.removeFromLeft (200)); bottom.removeFromLeft (8);
        importBtn.setBounds (bottom.removeFromLeft (180));
        r.removeFromBottom (6);
        statusArea = r.removeFromBottom (52);
        r.removeFromBottom (6);
        list.setBounds (r);
    }
private:
    AppContext& ctx;
    std::function<void()>& changed;
    SearchBox search;
    juce::TextButton online, apply, exportBtn, importBtn, hidRefresh;
    juce::ComboBox hidBox;
    std::vector<HidBridge::Device> hidDevices;
    juce::ListBox list { "presets", this };
    std::vector<presets::Available> all, shown;
    juce::StringArray devices;
    juce::String status;
    juce::Rectangle<int> statusArea;
    std::unique_ptr<juce::FileChooser> chooser;
};

ControllerWindow::ControllerWindow (AppContext& c, std::function<void()> onChanged)
    : juce::DocumentWindow (T ("TornaDJ · Controladoras: presets"), colours::panel, juce::DocumentWindow::allButtons), changed (std::move (onChanged))
{
    setUsingNativeTitleBar (true);
    setContentOwned (new Content (c, changed), true);
    setResizable (true, false);
    centreWithSize (getWidth(), getHeight()); setupToolWindow (*this);
}
} // namespace torna
