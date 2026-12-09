// TornaDJ — ecualizador del master: 10 bandas con números, curva dibujada y ajustes predefinidos.
// Cambia todo lo que sale por el master (parlantes, grabación y emisión); nunca los archivos.
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "MainComponent.h"
#include "../engine/ToneEq.h"

namespace torna
{
namespace
{
struct EqPreset { const char* name; const char* what; float db[10]; };
//                                                                                 31   63  125  250  500   1k   2k   4k   8k  16k
const EqPreset kEqPresets[] = {
    { "Plano (sin cambios)",               "Todo a 0: suena como sin ecualizador.",                    {  0,   0,   0,   0,   0,   0,   0,   0,   0,   0 } },
    { "Más graves (fiesta)",               "Más bombo y bajo, sin tocar las voces.",                   {  5,   4,   3,   1,   0,   0,   0,   0,   0,   0 } },
    { "Fiesta («sonrisa»)",                "Graves y agudos arriba, medios un poco abajo.",            {  4,   3,   1,   0,  -1,  -1,   0,   1,   3,   3 } },
    { "Voces claras (karaoke, animación)", "Se entienden mejor las voces y la letra.",                 {  0,   0,  -1,  -1,   0,   1,   3,   3,   1,   0 } },
    { "Brillante",                         "Más aire y detalle arriba.",                               {  0,   0,   0,   0,   0,   0,   1,   2,   3,   4 } },
    { "Cálido (cenas, música suave)",      "Agudos más suaves, no cansa en horas de música.",          {  1,   1,   1,   0,   0,   0,  -1,  -2,  -2,  -3 } },
    { "Parlantes pequeños",                "Quita los graves muy bajos que no pueden dar (y que los hacen distorsionar).", { -9, -5, 0, 1, 1, 0, 0, 1, 1, 0 } },
    { "Volumen bajo (de fondo)",           "A poco volumen el oído pierde graves y agudos: esto los devuelve.", { 4, 3, 2, 0, 0, 0, 0, 1, 2, 3 } },
    { "Salón con eco",                     "Menos retumbe en salones grandes de paredes duras.",       {  0,   0,  -2,  -3,  -1,   0,   1,   1,   0,  -1 } },
    { "Al aire libre",                     "Afuera el sonido se pierde: un poco más de graves y presencia.", { 3, 2, 1, 0, 0, 0, 1, 1, 1, 0 } },
};
constexpr int kNumEqPresets = (int) (sizeof (kEqPresets) / sizeof (kEqPresets[0]));

tone::Bands parseBands (const juce::String& s)
{
    tone::Bands b {};
    const auto t = juce::StringArray::fromTokens (s, ",", {});
    for (int i = 0; i < tone::kBands && i < t.size(); ++i) b[(size_t) i] = juce::jlimit (-12.0f, 12.0f, t[i].getFloatValue());
    return b;
}
juce::String bandsToString (const tone::Bands& b)
{
    juce::StringArray t;
    for (auto v : b) t.add (juce::String (v, 1));
    return t.joinIntoString (",");
}

class MasterEqContent : public juce::Component, private juce::Timer
{
public:
    explicit MasterEqContent (AppContext& c) : ctx (c)
    {
        auto* s = ctx.props.getUserSettings();
        bands = parseBands (s->getValue ("masterEq"));
        onBox.setButtonText (T ("Ecualizador encendido"));
        onBox.setToggleState (s->getBoolValue ("masterEqOn", false), juce::dontSendNotification);
        onBox.onClick = [this] { save(); repaint(); };
        addAndMakeVisible (onBox);

        presetBox.setTextWhenNothingSelected (T ("Personalizado"));
        presetBox.onChange = [this] { pickPreset (presetBox.getSelectedId()); };
        addAndMakeVisible (presetBox);
        fillPresets();

        flat.setButtonText (T ("Todo a 0"));
        flat.setTooltip (T ("Pone las 10 barras en 0 dB (sonido sin cambios)"));
        flat.onClick = [this] { bands.fill (0); syncSliders(); save(); };
        addAndMakeVisible (flat);
        saveBtn.setButtonText (T ("Guardar como ajuste mío…"));
        saveBtn.setTooltip (T ("Guarda estas 10 barras con un nombre; aparece en la lista de ajustes"));
        saveBtn.onClick = [this] { saveUserPreset(); };
        addAndMakeVisible (saveBtn);
        delBtn.setButtonText (T ("Borrar este ajuste mío"));
        delBtn.onClick = [this] { deleteUserPreset(); };
        addChildComponent (delBtn);

        for (int i = 0; i < tone::kBands; ++i)
        {
            auto* sl = sliders.add (new juce::Slider (juce::Slider::LinearVertical, juce::Slider::NoTextBox));
            sl->setRange (-12.0, 12.0, 0.5);
            sl->setDoubleClickReturnValue (true, 0.0);
            sl->setValue (bands[(size_t) i], juce::dontSendNotification);
            sl->setTooltip (T ("Banda de ") + tone::bandName (i) + T ("Hz. Arriba: más; abajo: menos. Doble clic: 0. También con las flechas del teclado."));
            sl->setColour (juce::Slider::thumbColourId, colours::loop);
            sl->setColour (juce::Slider::trackColourId, colours::loop.withAlpha (0.5f));
            sl->onValueChange = [this, i]
            {
                bands[(size_t) i] = (float) sliders[i]->getValue();
                if (! onBox.getToggleState()) onBox.setToggleState (true, juce::dontSendNotification);   // mover una barra lo enciende
                presetBox.setSelectedId (0, juce::dontSendNotification);
                delBtn.setVisible (false);
                save();
                repaint();
            };
            addAndMakeVisible (sl);
        }
        setSize (760, 520);
        startTimerHz (2);
    }

private:
    void timerCallback() override
    {
        // si se cambió desde fuera (perfil, otro equipo, Ajustes), se refleja aquí
        auto* s = ctx.props.getUserSettings();
        const auto b = parseBands (s->getValue ("masterEq"));
        const bool on = s->getBoolValue ("masterEqOn", false);
        bool changed = on != onBox.getToggleState();
        for (int i = 0; i < tone::kBands; ++i) changed = changed || std::abs (b[(size_t) i] - bands[(size_t) i]) > 0.01f;
        if (! changed || isMouseButtonDownAnywhere()) return;
        bands = b;
        onBox.setToggleState (on, juce::dontSendNotification);
        syncSliders();
        repaint();
    }
    static bool isMouseButtonDownAnywhere() { return juce::Desktop::getInstance().getMainMouseSource().isDragging(); }

    juce::var userPresets() const { auto v = juce::JSON::parse (ctx.props.getUserSettings()->getValue ("masterEqUser")); return v.isArray() ? v : juce::var (juce::Array<juce::var>()); }

    void fillPresets()
    {
        presetBox.clear (juce::dontSendNotification);
        for (int i = 0; i < kNumEqPresets; ++i) presetBox.addItem (T (kEqPresets[i].name), i + 1);
        const auto up = userPresets();
        if (up.size() > 0)
        {
            presetBox.addSeparator();
            presetBox.addSectionHeading (T ("Mis ajustes"));
            for (int i = 0; i < up.size(); ++i) presetBox.addItem (up[i]["nombre"].toString(), 1000 + i);
        }
        const auto cur = ctx.props.getUserSettings()->getIntValue ("masterEqPreset", 1);
        presetBox.setSelectedId (matches (cur) ? cur : 0, juce::dontSendNotification);
        delBtn.setVisible (presetBox.getSelectedId() >= 1000);
    }

    bool presetBands (int id, tone::Bands& out) const
    {
        if (id >= 1 && id <= kNumEqPresets) { for (int i = 0; i < tone::kBands; ++i) out[(size_t) i] = kEqPresets[id - 1].db[i]; return true; }
        const auto up = userPresets();
        if (id >= 1000 && id - 1000 < up.size()) { out = parseBands (up[id - 1000]["bandas"].toString()); return true; }
        return false;
    }
    bool matches (int id) const
    {
        tone::Bands b {};
        if (! presetBands (id, b)) return false;
        for (int i = 0; i < tone::kBands; ++i) if (std::abs (b[(size_t) i] - bands[(size_t) i]) > 0.01f) return false;
        return true;
    }

    void pickPreset (int id)
    {
        tone::Bands b {};
        if (! presetBands (id, b)) return;
        bands = b;
        onBox.setToggleState (true, juce::dontSendNotification);
        syncSliders();
        ctx.props.getUserSettings()->setValue ("masterEqPreset", id);
        delBtn.setVisible (id >= 1000);
        save();
        repaint();
    }

    void syncSliders()
    {
        for (int i = 0; i < tone::kBands; ++i) sliders[i]->setValue (bands[(size_t) i], juce::dontSendNotification);
    }

    void save()
    {
        auto* s = ctx.props.getUserSettings();
        s->setValue ("masterEq", bandsToString (bands));
        s->setValue ("masterEqOn", onBox.getToggleState());
        if (presetBox.getSelectedId() == 0) s->setValue ("masterEqPreset", 0);
        auto& g = ctx.engine.global();
        for (int i = 0; i < tone::kBands; ++i) g.masterEqDb[(size_t) i].store (bands[(size_t) i]);
        g.masterEqOn.store (onBox.getToggleState());
    }

    void saveUserPreset()
    {
        auto* w = new juce::AlertWindow (T ("Guardar el ecualizador"), T ("Ponle un nombre (por ejemplo «Salón Los Pinos» o «Mis parlantes»)."), juce::MessageBoxIconType::NoIcon);
        w->addTextEditor ("n", {}, T ("Nombre:"));
        w->addButton (T ("Guardar"), 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton (T ("Cancelar"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
        juce::Component::SafePointer<MasterEqContent> safe (this);
        w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w] (int r)
        {
            if (safe == nullptr || r != 1) return;
            const auto n = w->getTextEditorContents ("n").trim();
            if (n.isEmpty()) return;
            auto up = safe->userPresets();
            auto* arr = up.getArray();
            int at = -1;
            for (int i = 0; i < arr->size(); ++i) if ((*arr)[i]["nombre"].toString() == n) at = i;   // mismo nombre: se reemplaza
            auto* o = new juce::DynamicObject();
            o->setProperty ("nombre", n);
            o->setProperty ("bandas", bandsToString (safe->bands));
            if (at >= 0) arr->set (at, juce::var (o)); else { arr->add (juce::var (o)); at = arr->size() - 1; }
            auto* s = safe->ctx.props.getUserSettings();
            s->setValue ("masterEqUser", juce::JSON::toString (up, true));
            s->setValue ("masterEqPreset", 1000 + at);
            safe->fillPresets();
        }), true);
    }

    void deleteUserPreset()
    {
        const int id = presetBox.getSelectedId();
        if (id < 1000) return;
        auto up = userPresets();
        if (auto* arr = up.getArray(); id - 1000 < arr->size())
        {
            arr->remove (id - 1000);
            auto* s = ctx.props.getUserSettings();
            s->setValue ("masterEqUser", juce::JSON::toString (up, true));
            s->setValue ("masterEqPreset", 0);
            fillPresets();   // las barras se quedan como están
        }
    }

    juce::Rectangle<int> curveArea() const { return { 30, 128, getWidth() - 60, 90 }; }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        g.setColour (colours::text.withAlpha (0.8f));
        g.setFont (uiFont (13.0f));
        g.drawFittedText (T ("Cambia el sonido de todo lo que sale por el master (parlantes, grabación y emisión). Tus archivos no cambian. "
                             "Elige un ajuste de la lista o arrastra las barras: arriba más, abajo menos; doble clic = 0. "
                             "Al subir bandas, TornaDJ baja un poco el volumen general para que no sature."),
                          30, 62, getWidth() - 60, 56, juce::Justification::topLeft, 3, 1.0f);
        // la curva resultante
        const auto ca = curveArea();
        g.setColour (colours::line);
        g.drawRect (ca);
        const float midY = (float) ca.getCentreY();
        g.drawHorizontalLine ((int) midY, (float) ca.getX(), (float) ca.getRight());
        juce::Path p;
        for (int x = 0; x <= ca.getWidth(); x += 2)
        {
            const float hz = 20.0f * std::pow (1000.0f, (float) x / (float) ca.getWidth());   // 20 Hz … 20 kHz
            const float db = onBox.getToggleState() ? tone::responseDb (bands, hz) : 0.0f;
            const float y = midY - juce::jlimit (-12.0f, 12.0f, db) / 12.0f * (ca.getHeight() * 0.5f - 4.0f);
            if (x == 0) p.startNewSubPath ((float) ca.getX(), y); else p.lineTo ((float) (ca.getX() + x), y);
        }
        g.setColour (onBox.getToggleState() ? colours::loop : colours::dim);
        g.strokePath (p, juce::PathStrokeType (2.0f));
        g.setFont (uiFont (10.0f));
        g.setColour (colours::dim);
        g.drawText ("+12 dB", ca.getX() + 4, ca.getY() + 2, 60, 12, juce::Justification::centredLeft);
        g.drawText ("-12 dB", ca.getX() + 4, ca.getBottom() - 14, 60, 12, juce::Justification::centredLeft);
        if (! onBox.getToggleState())
        {
            g.setFont (uiFont (12.0f, true));
            g.drawText (T ("Apagado: suena sin ecualizar"), ca, juce::Justification::centred);
        }
        // números arriba y nombres abajo de cada barra
        for (int i = 0; i < sliders.size(); ++i)
        {
            const auto b = sliders[i]->getBounds();
            const float v = bands[(size_t) i];
            g.setFont (uiFont (12.0f, true));
            g.setColour (std::abs (v) < 0.05f ? colours::dim : colours::text);
            g.drawText ((v > 0 ? "+" : "") + juce::String (v, 1), b.getX() - 6, b.getY() - 20, b.getWidth() + 12, 18, juce::Justification::centred);
            g.setFont (uiFont (12.0f));
            g.setColour (colours::dim);
            g.drawText (tone::bandName (i), b.getX() - 6, b.getBottom() + 2, b.getWidth() + 12, 16, juce::Justification::centred);
        }
        g.setFont (uiFont (11.0f));
        g.setColour (colours::dim);
        const int zone = sliders.isEmpty() ? 0 : sliders[0]->getBottom() + 20;
        const int w = getWidth() - 60;
        g.drawText (T ("graves"), 30, zone, w / 3, 14, juce::Justification::centredLeft);
        g.drawText (T ("medios (voces)"), 30 + w / 3, zone, w / 3, 14, juce::Justification::centred);
        g.drawText (T ("agudos"), 30 + 2 * w / 3, zone, w / 3, 14, juce::Justification::centredRight);
        if (presetBox.getSelectedId() >= 1 && presetBox.getSelectedId() <= kNumEqPresets)
        {
            g.setColour (colours::text.withAlpha (0.75f));
            g.drawText (T (kEqPresets[presetBox.getSelectedId() - 1].what), 30, getHeight() - 30, getWidth() - 60, 18, juce::Justification::centredLeft);
        }
    }

    void resized() override
    {
        auto top = juce::Rectangle<int> (30, 18, getWidth() - 60, 30);
        onBox.setBounds (top.removeFromLeft (200));
        top.removeFromLeft (8);
        presetBox.setBounds (top.removeFromLeft (juce::jmin (300, top.getWidth() - 110)));
        top.removeFromLeft (8);
        flat.setBounds (top.removeFromLeft (100));
        const auto ca = curveArea();
        const int sTop = ca.getBottom() + 34, sBottom = getHeight() - 110;
        const int colW = (getWidth() - 60) / tone::kBands;
        for (int i = 0; i < sliders.size(); ++i)
            sliders[i]->setBounds (30 + i * colW + colW / 2 - 16, sTop, 32, juce::jmax (60, sBottom - sTop));
        saveBtn.setBounds (30, getHeight() - 66, 220, 30);
        delBtn.setBounds (260, getHeight() - 66, 200, 30);
    }

    AppContext& ctx;
    tone::Bands bands {};
    juce::ToggleButton onBox;
    juce::ComboBox presetBox;
    juce::TextButton flat, saveBtn, delBtn;
    juce::OwnedArray<juce::Slider> sliders;
};

class MasterEqWindow : public juce::DocumentWindow
{
public:
    MasterEqWindow (AppContext& c, std::function<void()> onClose)
        : juce::DocumentWindow (T ("Ecualizador del master (10 bandas)"), colours::panel, juce::DocumentWindow::allButtons), closed (std::move (onClose))
    {
        setUsingNativeTitleBar (false);
        setContentOwned (new MasterEqContent (c), true);
        setResizable (true, false);
        setResizeLimits (620, 460, 2000, 1400);
        setupToolWindow (*this);
    }
    void closeButtonPressed() override { if (closed) juce::MessageManager::callAsync (closed); }
    std::function<void()> closed;
};
} // namespace

void loadMasterEq (AppContext& ctx)
{
    auto* s = ctx.props.getUserSettings();
    const auto b = parseBands (s->getValue ("masterEq"));
    auto& g = ctx.engine.global();
    for (int i = 0; i < tone::kBands; ++i) g.masterEqDb[(size_t) i].store (b[(size_t) i]);
    g.masterEqOn.store (s->getBoolValue ("masterEqOn", false));
}

void MainComponent::showMasterEq()
{
    if (masterEqWindow != nullptr) { masterEqWindow->setVisible (true); masterEqWindow->toFront (true); return; }
    juce::Component::SafePointer<MainComponent> safe (this);
    masterEqWindow = std::make_unique<MasterEqWindow> (ctx, [safe] { if (safe != nullptr) safe->masterEqWindow.reset(); });
    masterEqWindow->centreAroundComponent (this, masterEqWindow->getWidth(), masterEqWindow->getHeight());
    masterEqWindow->setVisible (true);
}
} // namespace torna
