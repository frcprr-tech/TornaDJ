// TornaDJ — efectos externos (LV2, VST3, LADSPA)
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "PluginHost.h"
#include "library/Library.h"

namespace torna
{
struct PluginHost::Slot : public ExternalFx
{
    std::unique_ptr<juce::AudioPluginInstance> inst;
    juce::PluginDescription desc;
    juce::AudioBuffer<float> buf;
    juce::MidiBuffer midi;
    int channels = 2;
    std::atomic<bool> bypass { false };

    void process (float* L, float* R, int n) noexcept override
    {
        if (bypass.load (std::memory_order_relaxed) || inst == nullptr || n > buf.getNumSamples()) return;
        for (int c = 0; c < channels; ++c) buf.clear (c, 0, n);
        if (channels == 1)
        {
            float* m = buf.getWritePointer (0);
            for (int i = 0; i < n; ++i) m[i] = 0.5f * (L[i] + R[i]);
        }
        else
        {
            std::copy (L, L + n, buf.getWritePointer (0));
            std::copy (R, R + n, buf.getWritePointer (1));
        }
        juce::AudioBuffer<float> view (buf.getArrayOfWritePointers(), channels, n);
        inst->processBlock (view, midi);
        midi.clear();
        if (channels == 1) { std::copy (view.getReadPointer (0), view.getReadPointer (0) + n, L); std::copy (view.getReadPointer (0), view.getReadPointer (0) + n, R); }
        else { std::copy (view.getReadPointer (0), view.getReadPointer (0) + n, L); std::copy (view.getReadPointer (1), view.getReadPointer (1) + n, R); }
    }
};

PluginHost::PluginHost (AudioEngine& e, juce::ApplicationProperties& p) : engine (e), props (p)
{
    juce::addDefaultFormatsToManager (formats);
    if (auto xml = juce::XmlDocument::parse (listFile())) known.recreateFromXml (*xml);
}

PluginHost::~PluginHost()
{
    stopTimer();
    for (int s = 0; s < kSlots; ++s) { editors[(size_t) s].reset(); engine.setExternalFx (s, nullptr); }
    for (auto& s : slots) if (s != nullptr && s->inst != nullptr) s->inst->releaseResources();
}

juce::File PluginHost::listFile() const { return Library::dataDirectory().getChildFile ("plugins.xml"); }

juce::String PluginHost::searchPaths() const
{
    juce::StringArray out;
    for (auto* f : formats.getFormats())
        out.add (f->getName() + ": " + f->getDefaultLocationsToSearch().toString().replace (";", ", "));
    return out.joinIntoString ("\n");
}

void PluginHost::scan (std::function<void (const juce::String&, float)> onProgress, std::function<void (int)> onDone)
{
    if (isTimerRunning()) return;
    progressFn = std::move (onProgress); doneFn = std::move (onDone);
    scanners.clear();
    scanIndex = 0; scannedFiles = 0;
    const auto pedal = Library::dataDirectory().getChildFile ("plugins-fallidos.txt");   // los que colgaron el programa no se vuelven a probar
    for (auto* f : formats.getFormats())
        scanners.push_back (std::make_unique<juce::PluginDirectoryScanner> (known, *f, f->getDefaultLocationsToSearch(), true, pedal, false));
    startTimer (15);
}

void PluginHost::timerCallback()
{
    if (scanIndex >= scanners.size())
    {
        stopTimer();
        if (auto xml = known.createXml()) xml->writeTo (listFile());
        scanners.clear();
        if (doneFn) doneFn (known.getNumTypes());
        return;
    }
    auto& sc = *scanners[scanIndex];
    juce::String name;
    const bool more = sc.scanNextFile (true, name);
    ++scannedFiles;
    if (progressFn) progressFn (name, ((float) scanIndex + sc.getProgress()) / (float) juce::jmax<size_t> (1, scanners.size()));
    if (! more) ++scanIndex;
}

bool PluginHost::insert (int slot, const juce::PluginDescription& d, juce::String& error, const juce::MemoryBlock* state)
{
    if (slot < 0 || slot >= kSlots) return false;
    const double sr = juce::jmax (8000.0, engine.getSampleRate());
    auto inst = formats.createPluginInstance (d, sr, kMaxBlock, error);
    if (inst == nullptr) { if (error.isEmpty()) error = juce::String::fromUTF8 ("no se pudo abrir el plugin"); return false; }
    inst->enableAllBuses();
    juce::AudioProcessor::BusesLayout stereo;
    stereo.inputBuses.add (juce::AudioChannelSet::stereo());
    stereo.outputBuses.add (juce::AudioChannelSet::stereo());
    if (inst->getBusCount (true) >= 1 && inst->checkBusesLayoutSupported (stereo)) inst->setBusesLayout (stereo);
    if (inst->getTotalNumInputChannels() == 0) { error = juce::String::fromUTF8 ("es un instrumento, no un efecto (no tiene entrada de audio)"); return false; }
    if (state != nullptr && state->getSize() > 0) inst->setStateInformation (state->getData(), (int) state->getSize());
    inst->prepareToPlay (sr, kMaxBlock);
    auto s = std::make_unique<Slot>();
    s->channels = juce::jlimit (1, 32, juce::jmax (inst->getTotalNumInputChannels(), inst->getTotalNumOutputChannels()));
    s->buf.setSize (juce::jmax (2, s->channels), kMaxBlock);
    s->midi.ensureSize (256);
    s->desc = d;
    s->inst = std::move (inst);
    if (s->channels > 2) s->channels = juce::jmax (2, s->channels);
    editors[(size_t) slot].reset();
    engine.setExternalFx (slot, s.get());          // espera a que el audio suelte el anterior
    if (slots[(size_t) slot] != nullptr && slots[(size_t) slot]->inst != nullptr) slots[(size_t) slot]->inst->releaseResources();
    slots[(size_t) slot] = std::move (s);
    preparedRate = sr;
    persist();
    return true;
}

void PluginHost::remove (int slot)
{
    if (slot < 0 || slot >= kSlots) return;
    editors[(size_t) slot].reset();
    engine.setExternalFx (slot, nullptr);
    if (slots[(size_t) slot] != nullptr && slots[(size_t) slot]->inst != nullptr) slots[(size_t) slot]->inst->releaseResources();
    slots[(size_t) slot].reset();
    persist();
}

juce::AudioPluginInstance* PluginHost::instance (int slot) const { return slots[(size_t) slot] != nullptr ? slots[(size_t) slot]->inst.get() : nullptr; }
juce::String PluginHost::pluginName (int slot) const { return slots[(size_t) slot] != nullptr ? slots[(size_t) slot]->desc.name : juce::String(); }
void PluginHost::setBypass (int slot, bool b) { if (slots[(size_t) slot] != nullptr) { slots[(size_t) slot]->bypass.store (b); persist(); } }
bool PluginHost::isBypassed (int slot) const { return slots[(size_t) slot] != nullptr && slots[(size_t) slot]->bypass.load(); }

void PluginHost::openEditor (int slot)
{
    auto* inst = instance (slot);
    if (inst == nullptr) return;
    if (editors[(size_t) slot] == nullptr)
    {
        struct W : juce::DocumentWindow
        {
            W (const juce::String& n) : juce::DocumentWindow (n, colours::panel, juce::DocumentWindow::allButtons) {}
            void closeButtonPressed() override { setVisible (false); }
        };
        // el editor del plugin va dentro de un marco: si el plugin no cambia de tamaño, al maximizar queda centrado
        struct Holder : juce::Component
        {
            explicit Holder (juce::AudioProcessorEditor* e) : ed (e) { addAndMakeVisible (*ed); setSize (ed->getWidth(), ed->getHeight()); }
            void paint (juce::Graphics& g) override { g.fillAll (colours::bg); }
            void resized() override
            {
                if (ed->isResizable()) ed->setBounds (getLocalBounds());
                else ed->setTopLeftPosition ((getWidth() - ed->getWidth()) / 2, (getHeight() - ed->getHeight()) / 2);
            }
            void childBoundsChanged (juce::Component* c) override
            {
                // el plugin cambió su tamaño él solo: la ventana lo sigue (si no está maximizada)
                if (c == ed.get() && ! ed->isResizable() && (getWidth() < ed->getWidth() || getHeight() < ed->getHeight()))
                    setSize (juce::jmax (getWidth(), ed->getWidth()), juce::jmax (getHeight(), ed->getHeight()));
            }
            std::unique_ptr<juce::AudioProcessorEditor> ed;
        };
        auto w = std::make_unique<W> (slotName (slot) + T (" · ") + pluginName (slot));
        w->setUsingNativeTitleBar (true);
        juce::AudioProcessorEditor* ed = inst->hasEditor() ? inst->createEditorIfNeeded() : nullptr;
        if (ed == nullptr) ed = new juce::GenericAudioProcessorEditor (*inst);
        auto* holder = new Holder (ed);
        w->setContentOwned (holder, true);
        w->setResizable (true, false);
        w->setResizeLimits (ed->isResizable() ? 200 : ed->getWidth(), ed->isResizable() ? 150 : ed->getHeight(), 10000, 10000);
        w->centreWithSize (w->getWidth(), w->getHeight());
        editors[(size_t) slot] = std::move (w);
    }
    editors[(size_t) slot]->setVisible (true);
    editors[(size_t) slot]->toFront (true);
}

void PluginHost::persist()
{
    auto* s = props.getUserSettings();
    for (int i = 0; i < kSlots; ++i)
    {
        auto& sl = slots[(size_t) i];
        if (sl == nullptr) { s->removeValue ("plugin" + juce::String (i)); continue; }
        juce::MemoryBlock st;
        sl->inst->getStateInformation (st);
        auto* o = new juce::DynamicObject();
        o->setProperty ("id", sl->desc.createIdentifierString());
        o->setProperty ("state", st.toBase64Encoding());
        o->setProperty ("bypass", sl->bypass.load());
        s->setValue ("plugin" + juce::String (i), juce::JSON::toString (juce::var (o), true));
    }
}

void PluginHost::restore()
{
    auto* s = props.getUserSettings();
    for (int i = 0; i < kSlots; ++i)
    {
        const auto v = juce::JSON::parse (s->getValue ("plugin" + juce::String (i)));
        if (! v.isObject()) continue;
        auto d = known.getTypeForIdentifierString (v["id"].toString());
        if (d == nullptr) continue;
        juce::MemoryBlock st; st.fromBase64Encoding (v["state"].toString());
        juce::String err;
        if (insert (i, *d, err, &st)) setBypass (i, (bool) v["bypass"]);
    }
}

void PluginHost::checkSampleRate()
{
    const double sr = engine.getSampleRate();
    if (preparedRate <= 0 || std::abs (sr - preparedRate) < 1.0) return;
    for (int i = 0; i < kSlots; ++i)
        if (auto& sl = slots[(size_t) i]; sl != nullptr)
        {
            juce::MemoryBlock st; sl->inst->getStateInformation (st);
            const auto d = sl->desc; const bool by = sl->bypass.load();
            juce::String err;
            if (insert (i, d, err, &st)) setBypass (i, by);
        }
    preparedRate = sr;
}

// ------------------------------------------------------------------------------------------------
class PluginWindow::Content : public juce::Component, private juce::Timer
{
public:
    Content (AppContext& c, PluginHost& h) : ctx (c), host (h)
    {
        for (int s = 0; s < PluginHost::kSlots; ++s)
        {
            auto& r = rows[(size_t) s];
            r.choose.onClick = [this, s] { choose (s); };
            r.edit.setButtonText (T ("Ajustar…"));
            r.edit.onClick = [this, s] { host.openEditor (s); };
            r.on.setButtonText ("ON");
            r.on.setClickingTogglesState (true);
            setAccent (r.on, colours::loop);
            r.on.onClick = [this, s] { host.setBypass (s, ! rows[(size_t) s].on.getToggleState()); };
            r.remove.setButtonText (T ("Quitar"));
            r.remove.onClick = [this, s] { host.remove (s); update(); };
            for (auto* b : { &r.choose, &r.edit, &r.on, &r.remove }) addAndMakeVisible (b);
        }
        scanBtn.setButtonText (T ("Buscar plugins instalados"));
        scanBtn.onClick = [this] { scan(); };
        addAndMakeVisible (scanBtn);
        setSize (760, 470);
        update();
        startTimer (500);
    }
    void timerCallback() override { update(); }

    void update()
    {
        for (int s = 0; s < PluginHost::kSlots; ++s)
        {
            auto& r = rows[(size_t) s];
            const bool has = host.instance (s) != nullptr;
            const bool visibleSlot = s == PluginHost::kSlots - 1 || s < 2 || ctx.fourDecks;
            if (r.choose.isVisible() != visibleSlot) relayout = true;
            for (auto* b : { &r.choose, &r.edit, &r.on, &r.remove }) b->setVisible (visibleSlot);
            r.choose.setButtonText (has ? host.pluginName (s) + T ("  ▾") : T ("(ninguno)  ▾"));
            r.edit.setEnabled (has); r.on.setEnabled (has); r.remove.setEnabled (has);
            r.on.setToggleState (has && ! host.isBypassed (s), juce::dontSendNotification);
        }
        if (relayout) { relayout = false; resized(); }
        scanBtn.setEnabled (! host.isScanning());
        if (! host.isScanning())
            status = juce::String (host.known.getNumTypes()) + T (" plugins conocidos. Instala más con tu gestor de paquetes (por ejemplo lsp-plugins, x42-plugins, calf o dragonfly-reverb) y pulsa «Buscar».");
        repaint();
    }

    void choose (int slot)
    {
        juce::PopupMenu m;
        auto types = host.known.getTypes();
        std::sort (types.begin(), types.end(), [] (const auto& a, const auto& b) { return a.name.compareIgnoreCase (b.name) < 0; });
        std::map<juce::String, juce::PopupMenu> byFormat;
        for (auto& t : types)
        {
            if (t.isInstrument) continue;
            byFormat[t.pluginFormatName].addItem (t.name + (t.manufacturerName.isNotEmpty() ? T ("  (") + t.manufacturerName + ")" : juce::String()), [this, slot, t]
            {
                juce::String err;
                if (! host.insert (slot, t, err)) ctx.notify (T ("No se pudo cargar «") + t.name + T ("»: ") + err);
                else host.openEditor (slot);
                update();
            });
        }
        if (byFormat.empty()) m.addItem (T ("No hay plugins: pulsa «Buscar plugins instalados»"), false, false, [] {});
        for (auto& [f, sub] : byFormat) m.addSubMenu (f, sub);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&rows[(size_t) slot].choose));
    }

    void scan()
    {
        juce::Component::SafePointer<Content> safe (this);
        host.scan ([safe] (const juce::String& now, float p)
        {
            if (safe == nullptr) return;
            safe->status = T ("Buscando… ") + juce::String ((int) (p * 100)) + T (" %  ") + juce::File::createFileWithoutCheckingPath (now).getFileName();
            safe->repaint();
        },
        [safe] (int found)
        {
            if (safe == nullptr) return;
            safe->ctx.notify (juce::String (found) + T (" plugins encontrados"));
            safe->update();
        });
        update();
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        g.setFont (uiFont (12.0f));
        g.setColour (colours::dim);
        g.drawFittedText (T ("Cada plato (y el master) puede llevar un efecto externo además de los dos efectos propios. "
                             "El efecto del plato va antes del fader; el del master, antes del limitador."),
                          getLocalBounds().reduced (14).removeFromTop (34), juce::Justification::topLeft, 2);
        for (int s = 0; s < PluginHost::kSlots; ++s)
        {
            if (! rows[(size_t) s].choose.isVisible()) continue;
            g.setColour (s < kNumDecks ? colours::forDeck (s) : colours::text);
            g.setFont (uiFont (13.0f, true));
            g.drawText (PluginHost::slotName (s), rows[(size_t) s].label, juce::Justification::centredLeft);
        }
        g.setColour (colours::dim);
        g.setFont (uiFont (11.5f));
        g.drawFittedText (status, statusArea, juce::Justification::topLeft, 3);
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced (14);
        r.removeFromTop (44);
        for (auto& row : rows)
        {
            if (! row.choose.isVisible()) continue;
            auto l = r.removeFromTop (34);
            r.removeFromTop (6);
            row.label = l.removeFromLeft (90);
            row.remove.setBounds (l.removeFromRight (80)); l.removeFromRight (6);
            row.edit.setBounds (l.removeFromRight (90)); l.removeFromRight (6);
            row.on.setBounds (l.removeFromRight (50)); l.removeFromRight (6);
            row.choose.setBounds (l);
        }
        r.removeFromTop (8);
        scanBtn.setBounds (r.removeFromTop (32).withWidth (240));
        r.removeFromTop (8);
        statusArea = r;
    }
private:
    struct Row { juce::TextButton choose, edit, on, remove; juce::Rectangle<int> label; };
    AppContext& ctx;
    PluginHost& host;
    std::array<Row, PluginHost::kSlots> rows;
    juce::TextButton scanBtn;
    juce::String status;
    juce::Rectangle<int> statusArea;
    bool relayout = true;
};

PluginWindow::PluginWindow (AppContext& c, PluginHost& h)
    : juce::DocumentWindow (T ("TornaDJ · Efectos externos (LV2, VST3, LADSPA)"), colours::panel, juce::DocumentWindow::allButtons)
{
    setUsingNativeTitleBar (true);
    setContentOwned (new Content (c, h), true);
    setResizable (true, false);
    centreWithSize (getWidth(), getHeight()); setupToolWindow (*this);
}
} // namespace torna
