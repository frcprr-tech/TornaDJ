// TornaDJ — control remoto, luces y sincronía
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "PartyWindows.h"
#include "party/QrCode.h"
#include "library/Library.h"

namespace torna
{
// ================================================================================================
class RemoteWindow::Content : public juce::Component, private juce::Timer
{
public:
    Content (AppContext& c, RemoteControl& r, RequestServer& s) : ctx (c), rc (r), srv (s)
    {
        power.setClickingTogglesState (false);
        setAccent (power, colours::loop);
        power.onClick = [this]
        {
            if (srv.isRunning()) srv.stop();
            else if (! srv.start (ctx.props.getUserSettings()->getIntValue ("reqPort", 8765)))
                ctx.notify (T ("No se pudo abrir el puerto ") + juce::String (ctx.props.getUserSettings()->getIntValue ("reqPort", 8765)));
            update();
        };
        newPin.setButtonText (T ("Cambiar el PIN"));
        newPin.onClick = [this] { rc.newPin(); ctx.props.getUserSettings()->setValue ("remotePin", rc.pin); update(); };
        addAndMakeVisible (power); addAndMakeVisible (newPin);
        setSize (640, 470);
        update();
        startTimer (1000);
    }
    void timerCallback() override { update(); }
    void update()
    {
        const bool on = srv.isRunning();
        power.setButtonText (on ? T ("■ Apagar") : T ("▶ Activar el control remoto"));
        power.setToggleState (on, juce::dontSendNotification);
        const auto url = on ? srv.url() + "dj" : juce::String();
        if (url != qrUrl) { qrUrl = url; qr = url.isNotEmpty() ? qr::toImage (qr::encode (url), 6) : juce::Image(); }
        repaint();
    }
    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        auto r = getLocalBounds().reduced (16);
        r.removeFromTop (44);
        auto left = r.removeFromLeft (250);
        if (qr.isValid()) g.drawImageWithin (qr, left.getX(), left.getY(), 240, 240, juce::RectanglePlacement::centred);
        else { g.setColour (colours::well); g.fillRoundedRectangle (left.withHeight (240).toFloat(), 8); }
        r.removeFromLeft (16);
        g.setColour (colours::dim); g.setFont (uiFont (13.0f));
        g.drawText (T ("PIN"), r.removeFromTop (20), juce::Justification::centredLeft);
        g.setColour (colours::text); g.setFont (uiFont (48.0f, true));
        g.drawText (rc.pin, r.removeFromTop (60), juce::Justification::centredLeft);
        g.setFont (uiFont (13.0f)); g.setColour (colours::dim);
        g.drawFittedText (T ("1. Conecta el celular a la misma wifi que este equipo.\n2. Escanea el código con la cámara (o abre ") + (qrUrl.isNotEmpty() ? qrUrl : T ("la dirección")) + T (")") + otherUrls() + T (".\n"
                             "3. Escribe el PIN.\n\nDesde el celular: pausa y sigue, siguiente canción, volumen, crossfader, micrófono, jingles, sonidos del sampler, automix, "
                             "grabar y subir o bajar la energía. Así puedes moverte por el salón.\n\nLos invitados que vean la página de peticiones NO pueden controlar nada sin el PIN."),
                          r.removeFromTop (230), juce::Justification::topLeft, 14);
        const int ago = (int) (juce::Time::getMillisecondCounter() / 1000) - rc.lastAccessSeconds.load();
        g.setColour (ago < 5 && rc.lastAccessSeconds.load() > 0 ? colours::loop : colours::dim);
        g.drawText (ago < 5 && rc.lastAccessSeconds.load() > 0 ? T ("● Celular conectado") : T ("Ningún celular conectado ahora"), r.removeFromTop (22), juce::Justification::centredLeft);
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced (16);
        auto top = r.removeFromTop (32);
        power.setBounds (top.removeFromLeft (250)); top.removeFromLeft (10);
        newPin.setBounds (top.removeFromLeft (160));
    }
private:
    juce::String otherUrls() const
    {
        auto a = RequestServer::localAddresses();
        if (qrUrl.isEmpty() || a.size() < 2) return {};
        juce::String s = T ("; si no abre, prueba ");
        for (int i = 1; i < juce::jmin (3, a.size()); ++i) s << (i > 1 ? T (" o ") : juce::String()) << "http://" << a[i] << ":" << srv.getPort() << "/dj";
        return s;
    }
    AppContext& ctx; RemoteControl& rc; RequestServer& srv;
    juce::TextButton power, newPin;
    juce::Image qr; juce::String qrUrl;
};

RemoteWindow::RemoteWindow (AppContext& c, RemoteControl& rc, RequestServer& s)
    : juce::DocumentWindow (T ("TornaDJ · Control remoto desde el celular"), colours::panel, juce::DocumentWindow::allButtons)
{
    setUsingNativeTitleBar (true); setContentOwned (new Content (c, rc, s), true); setResizable (true, false); centreWithSize (getWidth(), getHeight()); setupToolWindow (*this);
}

// ================================================================================================
std::vector<lights::Fixture> LightsWindow::loadFixtures()
{
    std::vector<lights::Fixture> v;
    const auto parsed = juce::JSON::parse (Library::dataDirectory().getChildFile ("luces.json"));   // vivo mientras se recorre
    if (auto* arr = parsed.getArray())
        for (auto& o : *arr) v.push_back ({ o["nombre"].toString(), juce::jlimit (1, 512, (int) o["dmx"]), (lights::Kind) juce::jlimit (0, (int) lights::Kind::Count - 1, (int) o["tipo"]) });
    if (v.empty()) v = { { T ("Izquierda"), 1, lights::Kind::RGB }, { T ("Derecha"), 4, lights::Kind::RGB } };
    return v;
}

void LightsWindow::saveFixtures (const std::vector<lights::Fixture>& v)
{
    juce::Array<juce::var> arr;
    for (auto& f : v) { auto* o = new juce::DynamicObject(); o->setProperty ("nombre", f.name); o->setProperty ("dmx", f.address); o->setProperty ("tipo", (int) f.kind); arr.add (juce::var (o)); }
    Library::dataDirectory().getChildFile ("luces.json").replaceWithText (juce::JSON::toString (juce::var (arr)));
}

class LightsWindow::Content : public juce::Component, public juce::ListBoxModel, private juce::Timer
{
public:
    Content (AppContext& c, lights::Sender& s) : ctx (c), snd (s)
    {
        auto* p = ctx.props.getUserSettings();
        fixtures = loadFixtures();
        snd.setFixtures (fixtures);
        output.addItemList ({ T ("Art-Net (red: nodos DMX, WLED, QLC+)"), T ("sACN / E1.31 (red: WLED, consolas)"), T ("Interfaz USB Enttec DMX Pro") }, 1);
        output.setSelectedItemIndex (p->getIntValue ("lightsOut", 0), juce::dontSendNotification);
        output.onChange = [this] { ctx.props.getUserSettings()->setValue ("lightsOut", output.getSelectedItemIndex()); updateHint(); };
        target.setText (p->getValue ("lightsTarget"), false);
        target.onTextChange = [this] { ctx.props.getUserSettings()->setValue ("lightsTarget", target.getText().trim()); };
        universe.setText (p->getValue ("lightsUniverse", "0"), false);
        universe.setInputRestrictions (5, "0123456789");
        universe.onTextChange = [this] { ctx.props.getUserSettings()->setValue ("lightsUniverse", universe.getText()); };
        for (int i = 0; i < (int) lights::Mode::Count; ++i) mode.addItem (lights::modeName ((lights::Mode) i), i + 1);
        mode.setSelectedItemIndex (p->getIntValue ("lightsMode", 0), juce::dontSendNotification);
        mode.onChange = [this] { snd.designer().mode = (lights::Mode) mode.getSelectedItemIndex(); ctx.props.getUserSettings()->setValue ("lightsMode", mode.getSelectedItemIndex()); };
        snd.designer().mode = (lights::Mode) mode.getSelectedItemIndex();
        master.setSliderStyle (juce::Slider::LinearHorizontal); master.setRange (0, 1, 0.01); master.setValue (p->getDoubleValue ("lightsMaster", 1.0), juce::dontSendNotification);
        master.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        master.onValueChange = [this] { snd.designer().master = (float) master.getValue(); ctx.props.getUserSettings()->setValue ("lightsMaster", master.getValue()); };
        snd.designer().master = (float) master.getValue();
        strobe.setButtonText (T ("Destellos blancos al entrar el coro / drop"));
        strobe.setToggleState (p->getBoolValue ("lightsStrobe", true), juce::dontSendNotification);
        strobe.onClick = [this] { snd.designer().strobeOnDrop = strobe.getToggleState(); ctx.props.getUserSettings()->setValue ("lightsStrobe", strobe.getToggleState()); };
        snd.designer().strobeOnDrop = strobe.getToggleState();
        power.setClickingTogglesState (false); setAccent (power, colours::loop);
        power.onClick = [this]
        {
            if (snd.isRunning()) { snd.stop(); update(); return; }
            juce::String err;
            if (! snd.start ((lights::Output) output.getSelectedItemIndex(), target.getText(), universe.getText().getIntValue(), err)) ctx.notify (T ("Luces: ") + err);
            update();
        };
        add.setButtonText (T ("+ Aparato")); add.onClick = [this] { addFixture(); };
        remove.setButtonText (T ("Quitar")); remove.onClick = [this] { const int r = list.getSelectedRow(); if (r >= 0 && r < (int) fixtures.size()) { fixtures.erase (fixtures.begin() + r); changed(); } };
        list.setRowHeight (28); list.setColour (juce::ListBox::backgroundColourId, colours::well);
        for (auto* x : std::initializer_list<juce::Component*> { &output, &target, &universe, &mode, &master, &strobe, &power, &add, &remove, &list }) addAndMakeVisible (x);
        setSize (820, 600);
        updateHint(); update();
        startTimerHz (25);
    }
    void updateHint()
    {
        const int o = output.getSelectedItemIndex();
        target.setTextToShowWhenEmpty (o == 2 ? T ("/dev/ttyUSB0") : (o == 0 ? T ("vacío = a toda la red (255.255.255.255) o la IP del nodo") : T ("vacío = multidifusión, o la IP del aparato")), colours::dim);
    }
    void changed() { saveFixtures (fixtures); snd.setFixtures (fixtures); list.updateContent(); list.repaint(); }
    void addFixture()
    {
        auto* w = new juce::AlertWindow (T ("Nuevo aparato de luz"), T ("Mira en el manual del foco su modo de canales y pon su dirección DMX."), juce::MessageBoxIconType::NoIcon, this);
        w->addTextEditor ("nombre", T ("Foco ") + juce::String ((int) fixtures.size() + 1), T ("Nombre"));
        int next = 1; for (auto& f : fixtures) next = juce::jmax (next, f.address + lights::channelsOf (f.kind));
        w->addTextEditor ("dmx", juce::String (next), T ("Dirección DMX (1-512)"));
        juce::StringArray kinds; for (int i = 0; i < (int) lights::Kind::Count; ++i) kinds.add (lights::kindName ((lights::Kind) i));
        w->addComboBox ("tipo", kinds, T ("Canales"));
        w->addButton (T ("Añadir"), 1, juce::KeyPress (juce::KeyPress::returnKey)); w->addButton (T ("Cancelar"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
        juce::Component::SafePointer<Content> safe (this);
        w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w] (int r)
        {
            if (safe == nullptr || r != 1) return;
            safe->fixtures.push_back ({ w->getTextEditorContents ("nombre"), juce::jlimit (1, 512, w->getTextEditorContents ("dmx").getIntValue()),
                                        (lights::Kind) w->getComboBoxComponent ("tipo")->getSelectedItemIndex() });
            safe->changed();
        }), true);
    }
    void timerCallback() override { update(); }
    void update()
    {
        power.setButtonText (snd.isRunning() ? T ("■ Apagar las luces") : T ("▶ Encender las luces"));
        power.setToggleState (snd.isRunning(), juce::dontSendNotification);
        repaint (previewArea);
    }
    int getNumRows() override { return (int) fixtures.size(); }
    void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool sel) override
    {
        if (row < 0 || row >= (int) fixtures.size()) return;
        const auto& f = fixtures[(size_t) row];
        g.fillAll (sel ? colours::panel2 : colours::well);
        g.setColour (colours::text); g.setFont (uiFont (13.0f, true));
        g.drawText (f.name, 10, 0, 180, h, juce::Justification::centredLeft, true);
        g.setColour (colours::dim); g.setFont (uiFont (12.0f));
        g.drawText (T ("DMX ") + juce::String (f.address) + "-" + juce::String (f.address + lights::channelsOf (f.kind) - 1), 200, 0, 110, h, juce::Justification::centredLeft);
        g.drawText (lights::kindName (f.kind), 320, 0, w - 330, h, juce::Justification::centredLeft, true);
    }
    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        g.setColour (colours::dim); g.setFont (uiFont (12.0f));
        for (auto& [r, t] : labels) g.drawText (t, r, juce::Justification::centredLeft);
        // vista previa: un círculo por aparato con el color que tiene ahora
        const auto cols = snd.isRunning() ? snd.preview() : std::vector<lights::Rgb>();
        g.setColour (colours::well); g.fillRoundedRectangle (previewArea.toFloat(), 8.0f);
        const int n = (int) fixtures.size();
        for (int i = 0; i < n; ++i)
        {
            const float d = juce::jmin (60.0f, (float) previewArea.getWidth() / juce::jmax (1, n) - 10.0f);
            const float x = previewArea.getX() + (previewArea.getWidth() - n * (d + 10.0f)) * 0.5f + i * (d + 10.0f) + 5.0f;
            const auto c = i < (int) cols.size() ? juce::Colour (cols[(size_t) i].argb()) : juce::Colours::black;
            g.setColour (c); g.fillEllipse (x, previewArea.getCentreY() - d * 0.5f, d, d);
            g.setColour (colours::line); g.drawEllipse (x, previewArea.getCentreY() - d * 0.5f, d, d, 1.0f);
        }
        g.setColour (colours::dim); g.setFont (uiFont (11.5f));
        g.drawFittedText (T ("Barato y fácil: tiras LED con WLED (wifi) aceptan Art-Net y sACN; también nodos Art-Net, la interfaz USB Enttec DMX Pro y programas como QLC+. "
                             "En modo automático las luces siguen el golpe, la energía de la canción (cálidas y suaves en lo tranquilo, saturadas y alternadas cuando sube) y sus partes."),
                          helpArea, juce::Justification::topLeft, 3);
    }
    void resized() override
    {
        labels.clear();
        auto r = getLocalBounds().reduced (14);
        auto row = [&] (const juce::String& label, juce::Component& c, int h = 28) { auto a = r.removeFromTop (h); labels.push_back ({ a.removeFromLeft (150), label }); c.setBounds (a); r.removeFromTop (6); };
        auto top = r.removeFromTop (32); power.setBounds (top.removeFromLeft (240)); r.removeFromTop (10);
        row (T ("Salida"), output);
        { auto a = r.removeFromTop (28); labels.push_back ({ a.removeFromLeft (150), T ("Destino / universo") }); universe.setBounds (a.removeFromRight (80)); a.removeFromRight (8); target.setBounds (a); r.removeFromTop (6); }
        row (T ("Efecto"), mode);
        row (T ("Intensidad general"), master);
        strobe.setBounds (r.removeFromTop (26).withTrimmedLeft (150)); r.removeFromTop (8);
        previewArea = r.removeFromTop (80);
        r.removeFromTop (8);
        helpArea = r.removeFromBottom (48); r.removeFromBottom (8);
        auto b = r.removeFromBottom (30); add.setBounds (b.removeFromLeft (120)); b.removeFromLeft (8); remove.setBounds (b.removeFromLeft (100));
        r.removeFromBottom (6);
        list.setBounds (r);
    }
private:
    AppContext& ctx; lights::Sender& snd;
    std::vector<lights::Fixture> fixtures;
    juce::ComboBox output, mode;
    juce::TextEditor target, universe;
    juce::Slider master;
    juce::ToggleButton strobe;
    juce::TextButton power, add, remove;
    juce::ListBox list { "aparatos", this };
    juce::Rectangle<int> previewArea, helpArea;
    std::vector<std::pair<juce::Rectangle<int>, juce::String>> labels;
};

LightsWindow::LightsWindow (AppContext& c, lights::Sender& s)
    : juce::DocumentWindow (T ("TornaDJ · Luces al ritmo"), colours::panel, juce::DocumentWindow::allButtons)
{
    setUsingNativeTitleBar (true); setContentOwned (new Content (c, s), true); setResizable (true, false); centreWithSize (getWidth(), getHeight()); setupToolWindow (*this);
}

// ================================================================================================
class SyncWindow::Content : public juce::Component, private juce::Timer
{
public:
    Content (AppContext& c, sync::Sender& s) : ctx (c), snd (s)
    {
        auto* p = ctx.props.getUserSettings();
        devices = juce::MidiOutput::getAvailableDevices();
        for (auto& d : devices) midiOut.addItem (d.name, midiOut.getNumItems() + 1);
        if (devices.isEmpty()) midiOut.addItem (T ("(no hay salidas MIDI)"), 1);
        midiOut.setSelectedItemIndex (0, juce::dontSendNotification);
        for (int i = 0; i < devices.size(); ++i) if (devices[i].identifier == p->getValue ("clockDevice")) midiOut.setSelectedItemIndex (i, juce::dontSendNotification);
        midiBtn.setClickingTogglesState (false); setAccent (midiBtn, colours::loop);
        midiBtn.onClick = [this]
        {
            if (snd.midiOn()) { snd.stopMidi(); update(); return; }
            const int i = midiOut.getSelectedItemIndex();
            if (i < 0 || i >= devices.size()) { ctx.notify (T ("Conecta una salida MIDI (USB o virtual)")); return; }
            juce::String err;
            if (! snd.startMidi (devices[i].identifier, err)) ctx.notify (T ("Reloj MIDI: ") + err);
            else ctx.props.getUserSettings()->setValue ("clockDevice", devices[i].identifier);
            update();
        };
        host.setText (p->getValue ("oscHost", "127.0.0.1"), false);
        host.onTextChange = [this] { ctx.props.getUserSettings()->setValue ("oscHost", host.getText().trim()); };
        port.setText (p->getValue ("oscPort", "7000"), false); port.setInputRestrictions (5, "0123456789");
        port.onTextChange = [this] { ctx.props.getUserSettings()->setValue ("oscPort", port.getText()); };
        oscBtn.setClickingTogglesState (false); setAccent (oscBtn, colours::loop);
        oscBtn.onClick = [this]
        {
            if (snd.oscOn()) { snd.stopOsc(); update(); return; }
            juce::String err;
            if (! snd.startOsc (host.getText(), port.getText().getIntValue(), err)) ctx.notify (T ("OSC: ") + err);
            update();
        };
        for (auto* x : std::initializer_list<juce::Component*> { &midiOut, &midiBtn, &host, &port, &oscBtn }) addAndMakeVisible (x);
        setSize (700, 430);
        update(); startTimer (500);
    }
    void timerCallback() override { update(); }
    void update()
    {
        midiBtn.setButtonText (snd.midiOn() ? T ("■ Parar el reloj") : T ("▶ Enviar reloj MIDI"));
        midiBtn.setToggleState (snd.midiOn(), juce::dontSendNotification);
        oscBtn.setButtonText (snd.oscOn() ? T ("■ Parar OSC") : T ("▶ Enviar OSC"));
        oscBtn.setToggleState (snd.oscOn(), juce::dontSendNotification);
        repaint();
    }
    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        g.setColour (colours::text); g.setFont (uiFont (14.0f, true));
        g.drawText (T ("Reloj MIDI"), 14, 10, 300, 20, juce::Justification::centredLeft);
        g.drawText (T ("OSC (vídeo y luces: Resolume, QLC+, TouchDesigner…)"), 14, 170, 600, 20, juce::Justification::centredLeft);
        g.setColour (colours::dim); g.setFont (uiFont (12.0f));
        g.drawFittedText (T ("Cajas de ritmos, sintetizadores, otro programa o una consola de luces siguen el tempo de lo que suena (24 pulsos por tiempo, con «start» y «stop»). ")
                          + T ("Pulsos enviados: ") + juce::String (snd.ticksSent.load()), juce::Rectangle<int> (14, 112, getWidth() - 28, 40), juce::Justification::topLeft, 3);
        g.drawFittedText (T ("Mensajes: /tornadj/beat (tiempo 1-4, BPM) · /tornadj/bpm · /tornadj/play · /tornadj/cancion (título, artista) · /tornadj/energia · /tornadj/seccion. ")
                          + T ("Enviados: ") + juce::String (snd.oscSent.load()), juce::Rectangle<int> (14, 272, getWidth() - 28, 40), juce::Justification::topLeft, 3);
        g.drawFittedText (T ("Ableton Link no está incluido todavía: necesita la biblioteca oficial de Ableton, que no se pudo descargar al preparar esta versión."),
                          juce::Rectangle<int> (14, 340, getWidth() - 28, 40), juce::Justification::topLeft, 2);
    }
    void resized() override
    {
        midiOut.setBounds (14, 40, getWidth() - 270, 28); midiBtn.setBounds (getWidth() - 244, 40, 230, 28);
        host.setBounds (14, 200, getWidth() - 370, 28); port.setBounds (getWidth() - 344, 200, 90, 28); oscBtn.setBounds (getWidth() - 244, 200, 230, 28);
    }
private:
    AppContext& ctx; sync::Sender& snd;
    juce::Array<juce::MidiDeviceInfo> devices;
    juce::ComboBox midiOut;
    juce::TextEditor host, port;
    juce::TextButton midiBtn, oscBtn;
};

SyncWindow::SyncWindow (AppContext& c, sync::Sender& s)
    : juce::DocumentWindow (T ("TornaDJ · Sincronía con otros equipos"), colours::panel, juce::DocumentWindow::allButtons)
{
    setUsingNativeTitleBar (true); setContentOwned (new Content (c, s), true); setResizable (true, false); centreWithSize (getWidth(), getHeight()); setupToolWindow (*this);
}
} // namespace torna
