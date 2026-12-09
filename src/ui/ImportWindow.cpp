// TornaDJ — importar bibliotecas de otros programas de DJ
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ImportWindow.h"
#include "library/Import.h"

namespace torna
{
class ImportWindow::Content : public juce::Component
{
public:
    Content (AppContext& c, std::function<void()>& d) : ctx (c), done (d)
    {
        const char* names[] = { "Rekordbox", "VirtualDJ", "Mixxx" };
        for (int i = 0; i < 3; ++i)
        {
            auto& b = src[(size_t) i];
            b.setButtonText (names[i]);
            b.setRadioGroupId (77);
            b.setClickingTogglesState (true);
            b.onClick = [this, i] { pick (i); };
            addAndMakeVisible (b);
        }
        path.setTextToShowWhenEmpty (T ("Archivo de la biblioteca"), colours::dim);
        addAndMakeVisible (path);
        browse.setButtonText (T ("Elegir…"));
        browse.onClick = [this] { choose(); };
        addAndMakeVisible (browse);
        const char* opt[] = { "BPM, rejilla y tonalidad (se respetan: el análisis no los cambia)", "Cue, hot cues y puntos de entrada y salida del automix",
                              "Estrellas y veces reproducida", "Listas (y cajas de Mixxx)", "Completar título, artista y álbum si faltan" };
        for (int i = 0; i < 5; ++i) { opts[(size_t) i].setButtonText (T (opt[i])); opts[(size_t) i].setToggleState (true, juce::dontSendNotification); addAndMakeVisible (opts[(size_t) i]); }
        run.setButtonText (T ("Importar"));
        setAccent (run, colours::loop);
        run.onClick = [this] { start(); };
        addAndMakeVisible (run);
        report.setMultiLine (true);
        report.setReadOnly (true);
        report.setColour (juce::TextEditor::backgroundColourId, colours::well);
        addAndMakeVisible (report);
        setSize (720, 560);
        int first = 2;   // Mixxx es el que más probablemente esté en Linux
        for (int i : { 2, 0, 1 }) if (importer::findDefault ((importer::Source) i).existsAsFile()) { first = i; break; }
        src[(size_t) first].setToggleState (true, juce::sendNotification);
        pick (first);
    }

    void pick (int i)
    {
        source = i;
        const auto f = importer::findDefault ((importer::Source) i);
        path.setText (f.getFullPathName(), juce::dontSendNotification);
        static const char* help[] = {
            "En Rekordbox: Archivo → Exportar colección en formato xml. Copia ese rekordbox.xml a este equipo (con tu música) y elígelo aquí.",
            "Copia la carpeta Documentos/VirtualDJ de Windows o Mac (database.xml y sus listas) a este equipo y elige el database.xml.",
            "TornaDJ busca solo la base de datos de Mixxx (~/.mixxx/mixxxdb.sqlite, también la de Flatpak). Puedes importarla con Mixxx abierto." };
        info = T (help[i]);
        if (f.existsAsFile()) info << T ("\nEncontrada: ") << f.getFullPathName();
        repaint();
    }

    void choose()
    {
        const char* pat[] = { "*.xml", "*.xml", "*.sqlite;*.db" };
        chooser = std::make_unique<juce::FileChooser> (T ("Elegir la biblioteca"), juce::File::getSpecialLocation (juce::File::userHomeDirectory), pat[source]);
        juce::Component::SafePointer<Content> safe (this);
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [safe] (const juce::FileChooser& fc)
        {
            if (safe != nullptr && fc.getResult().existsAsFile()) safe->path.setText (fc.getResult().getFullPathName());
        });
    }

    void start()
    {
        const juce::File f (path.getText().trim());
        if (! f.existsAsFile()) { report.setText (T ("No se encuentra el archivo. Pulsa «Elegir…».")); return; }
        if (busy) return;
        busy = true;
        run.setEnabled (false);
        importer::Options o;
        o.grids = opts[0].getToggleState(); o.cues = opts[1].getToggleState(); o.ratings = opts[2].getToggleState();
        o.lists = opts[3].getToggleState(); o.tagsIfEmpty = opts[4].getToggleState();
        report.setText (T ("Leyendo la biblioteca…"));
        ctx.library.makeBackup (T ("antes de importar"));
        juce::Component::SafePointer<Content> safe (this);
        auto& lib = ctx.library;
        const int s = source;
        launchBackground ([safe, f, o, s, &lib]
        {
            const auto res = importer::read ((importer::Source) s, f);
            importer::Report rep;
            if (res.error.isEmpty())
                rep = importer::apply (lib, res, o, [safe] (float p)
                {
                    juce::MessageManager::callAsync ([safe, p] { if (safe != nullptr) safe->report.setText (T ("Importando… ") + juce::String ((int) (p * 100)) + " %"); });
                });
            juce::MessageManager::callAsync ([safe, res, rep]
            {
                if (safe == nullptr) return;
                safe->busy = false;
                safe->run.setEnabled (true);
                if (res.error.isNotEmpty()) { safe->report.setText (T ("No se pudo leer: ") + res.error); return; }
                juce::String t;
                t << res.sourceName << T (": ") << (int) res.tracks.size() << T (" canciones y ") << (int) res.lists.size() << T (" listas leídas.\n\n")
                  << T ("✔ ") << rep.imported << T (" canciones importadas a tu biblioteca") << "\n"
                  << T ("✔ ") << rep.lists << T (" listas creadas (empiezan por «") << res.sourceName << T (": »)") << "\n";
                if (rep.relinked > 0) t << T ("✔ ") << rep.relinked << T (" estaban en otra ruta (Windows u otro disco) y se encontraron por su nombre") << "\n";
                if (! rep.missing.isEmpty())
                {
                    t << T ("\n⚠ ") << rep.missing.size() << T (" no están en este equipo. Añade la carpeta donde estén con «Añadir carpeta…» y vuelve a importar:\n");
                    for (int i = 0; i < juce::jmin (40, rep.missing.size()); ++i) t << "   " << rep.missing[i] << "\n";
                    if (rep.missing.size() > 40) t << T ("   …\n");
                }
                t << T ("\nSe hizo una copia de seguridad antes de importar (Biblioteca → Copias de seguridad).");
                safe->report.setText (t);
                if (safe->done) safe->done();
            });
        }, 10);
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        g.setColour (colours::text);
        g.setFont (uiFont (13.0f, true));
        g.drawText (T ("¿De qué programa vienes?"), getLocalBounds().reduced (14).removeFromTop (20), juce::Justification::centredLeft);
        g.setColour (colours::dim);
        g.setFont (uiFont (12.0f));
        g.drawFittedText (info, infoArea, juce::Justification::topLeft, 4);
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced (14);
        r.removeFromTop (24);
        auto row = r.removeFromTop (32);
        for (auto& b : src) { b.setBounds (row.removeFromLeft (140)); row.removeFromLeft (8); }
        r.removeFromTop (8);
        infoArea = r.removeFromTop (48);
        auto pr = r.removeFromTop (28);
        browse.setBounds (pr.removeFromRight (100)); pr.removeFromRight (8);
        path.setBounds (pr);
        r.removeFromTop (8);
        for (auto& o : opts) o.setBounds (r.removeFromTop (26));
        r.removeFromTop (8);
        run.setBounds (r.removeFromTop (34).withWidth (160));
        r.removeFromTop (10);
        report.setBounds (r);
    }
private:
    AppContext& ctx;
    std::function<void()>& done;
    std::array<juce::TextButton, 3> src;
    juce::TextEditor path, report;
    juce::TextButton browse, run;
    std::array<juce::ToggleButton, 5> opts;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::String info;
    juce::Rectangle<int> infoArea;
    int source = 2;
    bool busy = false;
};

ImportWindow::ImportWindow (AppContext& c, std::function<void()> onImported)
    : juce::DocumentWindow (T ("TornaDJ · Importar biblioteca de otro programa"), colours::panel, juce::DocumentWindow::allButtons), done (std::move (onImported))
{
    setUsingNativeTitleBar (true);
    setContentOwned (new Content (c, done), true);
    setResizable (true, false);
    centreWithSize (getWidth(), getHeight()); setupToolWindow (*this);
}
} // namespace torna
