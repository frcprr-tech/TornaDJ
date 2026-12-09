// TornaDJ — ventana de peticiones del público
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "RequestsWindow.h"
#include "party/QrCode.h"

namespace torna
{
class RequestsWindow::Content : public juce::Component, public juce::ListBoxModel, private juce::Timer
{
public:
    Content (AppContext& c, RequestServer& s, Hooks& h) : ctx (c), server (s), hooks (h)
    {
        power.setClickingTogglesState (false);
        setAccent (power, colours::loop);
        power.onClick = [this]
        {
            if (server.isRunning()) server.stop();
            else if (! server.start (ctx.props.getUserSettings()->getIntValue ("reqPort", 8765)))
                ctx.notify (T ("No se pudo abrir el puerto ") + juce::String (ctx.props.getUserSettings()->getIntValue ("reqPort", 8765)) + T (": ¿otro programa lo usa?"));
            if (hooks.onToggle) hooks.onToggle (server.isRunning());
            update();
        };
        onVideo.setButtonText (T ("Mostrar el código QR en la pantalla de vídeo"));
        onVideo.onClick = [this] { if (hooks.showOnVideo) hooks.showOnVideo (onVideo.getToggleState() && server.isRunning(), qrImage); };
        autoAccept.setButtonText (T ("Aceptar todas automáticamente (van al final de la cola)"));
        autoAccept.setToggleState (ctx.props.getUserSettings()->getBoolValue ("reqAuto", false), juce::dontSendNotification);
        autoAccept.onClick = [this] { ctx.props.getUserSettings()->setValue ("reqAuto", autoAccept.getToggleState()); };
        clear.setButtonText (T ("Limpiar rechazadas y sonadas"));
        clear.onClick = [this] { server.clearHandled(); };
        for (auto* b : { (juce::Component*) &power, (juce::Component*) &onVideo, (juce::Component*) &autoAccept, (juce::Component*) &clear }) addAndMakeVisible (b);
        list.setRowHeight (46);
        list.setColour (juce::ListBox::backgroundColourId, colours::well);
        addAndMakeVisible (list);
        setSize (760, 560);
        update();
        startTimer (700);
    }

    void update()
    {
        const bool on = server.isRunning();
        power.setButtonText (on ? T ("■ Apagar peticiones") : T ("▶ Activar peticiones"));
        power.setToggleState (on, juce::dontSendNotification);
        if (on)
        {
            const auto url = server.url();
            if (url != qrUrl) { qrUrl = url; qrImage = qr::toImage (qr::encode (url), 6); }
        }
        if (hooks.showOnVideo) hooks.showOnVideo (on && onVideo.getToggleState(), qrImage);
        repaint();
    }

    void timerCallback() override
    {
        const int ch = server.changes.load();
        if (ch == lastChanges) return;
        lastChanges = ch;
        items = server.requests();
        if (autoAccept.getToggleState())
            for (auto& r : items) if (r.status == 0) { server.setStatus (r.id, 1); if (hooks.accept) hooks.accept (r.path, false); r.status = 1; }
        std::stable_sort (items.begin(), items.end(), [] (auto& a, auto& b) { return (a.status == 0) != (b.status == 0) ? a.status == 0 : a.votes > b.votes; });
        list.updateContent();
        list.repaint();
        repaint();
    }

    int getNumRows() override { return (int) items.size(); }
    void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected) override
    {
        if (row < 0 || row >= (int) items.size()) return;
        const auto& r = items[(size_t) row];
        g.fillAll (selected ? colours::panel2 : (row % 2 ? colours::well : colours::well.brighter (0.03f)));
        static const char* st[] = { "PENDIENTE", "ACEPTADA", "RECHAZADA", "SONÓ" };
        const juce::Colour sc[] = { colours::cue, colours::loop, colours::rec, colours::dim };
        g.setColour (sc[juce::jlimit (0, 3, r.status)]);
        g.fillRect (0, 0, 3, h);
        g.setFont (uiFont (10.5f, true));
        g.drawText (T (st[juce::jlimit (0, 3, r.status)]), 10, 0, 80, h, juce::Justification::centredLeft);
        g.setColour (colours::text);
        g.setFont (uiFont (13.5f, true));
        g.drawText (r.title, 92, 3, w - 340, h / 2, juce::Justification::bottomLeft, true);
        g.setColour (colours::dim);
        g.setFont (uiFont (11.5f));
        g.drawText (r.artist + (r.who.isNotEmpty() ? T ("  ·  pidió ") + r.who : juce::String()) + T ("  ·  ") + clockText (juce::Time (r.when)),
                    92, h / 2 + 1, w - 340, h / 2 - 3, juce::Justification::topLeft, true);
        g.setColour (colours::deckB);
        g.setFont (uiFont (14.0f, true));
        g.drawText (T ("♥ ") + juce::String (r.votes), w - 244, 0, 50, h, juce::Justification::centred);
        if (r.status == 0)
        {
            g.setColour (colours::loop); g.drawRoundedRectangle ((float) w - 186, 9.0f, 82.0f, (float) h - 18, 5.0f, 1.2f);
            g.drawText (T ("Aceptar"), w - 186, 0, 82, h, juce::Justification::centred);
            g.setColour (colours::rec); g.drawRoundedRectangle ((float) w - 96, 9.0f, 82.0f, (float) h - 18, 5.0f, 1.2f);
            g.drawText (T ("Rechazar"), w - 96, 0, 82, h, juce::Justification::centred);
        }
    }
    void listBoxItemClicked (int row, const juce::MouseEvent& e) override
    {
        if (row < 0 || row >= (int) items.size() || items[(size_t) row].status != 0) return;
        const int w = list.getVisibleRowWidth();
        auto& r = items[(size_t) row];
        if (e.x >= w - 186 && e.x < w - 104)
        {
            // clic en Aceptar: a la cola; con Mayús, que suene pronto
            server.setStatus (r.id, 1);
            if (hooks.accept) hooks.accept (r.path, e.mods.isShiftDown());
        }
        else if (e.x >= w - 96 && e.x < w - 14) server.setStatus (r.id, 2);
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        auto r = getLocalBounds().reduced (14);
        auto left = r.removeFromLeft (230);
        g.setColour (colours::text);
        g.setFont (uiFont (15.0f, true));
        g.drawText (T ("Peticiones desde el celular"), left.removeFromTop (22), juce::Justification::centredLeft);
        left.removeFromTop (44);
        if (server.isRunning() && qrImage.isValid())
        {
            g.drawImage (qrImage, left.removeFromTop (220).toFloat(), juce::RectanglePlacement::centred);
            g.setColour (colours::cue);
            g.setFont (uiFont (14.0f, true));
            juce::String shown = qrUrl;
            if (const auto a = RequestServer::localAddresses(); a.size() > 1) shown << T ("\no también http://") << a[1] << ":" << server.getPort() << "/";
            g.drawFittedText (shown, left.removeFromTop (40), juce::Justification::centred, 2);
            g.setColour (colours::dim);
            g.setFont (uiFont (11.5f));
            g.drawFittedText (T ("Los invitados escanean el código con la cámara del celular (deben estar en la misma red wifi), "
                                 "buscan en tu música y piden o votan canciones. No necesitan Internet ni instalar nada.\n\n"
                                 "Aceptar = al final de la cola del automix. Mayús + Aceptar = que suene pronto."),
                              left, juce::Justification::topLeft, 12);
        }
        else
        {
            g.setColour (colours::dim);
            g.setFont (uiFont (12.5f));
            g.drawFittedText (T ("Pulsa «Activar peticiones»: aparecerá un código QR para que los invitados pidan canciones desde su celular, "
                                 "conectados a la misma red wifi que este equipo."), left, juce::Justification::topLeft, 10);
        }
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced (14);
        auto left = r.removeFromLeft (230);
        left.removeFromTop (28);
        power.setBounds (left.removeFromTop (32));
        r.removeFromLeft (14);
        auto opts = r.removeFromTop (92);
        onVideo.setBounds (opts.removeFromTop (28));
        autoAccept.setBounds (opts.removeFromTop (28));
        clear.setBounds (opts.removeFromTop (30).withWidth (240));
        r.removeFromTop (6);
        list.setBounds (r);
    }
private:
    AppContext& ctx;
    RequestServer& server;
    Hooks& hooks;
    juce::TextButton power, clear;
    juce::ToggleButton onVideo, autoAccept;
    juce::ListBox list { "peticiones", this };
    std::vector<RequestServer::Request> items;
    int lastChanges = -1;
    juce::Image qrImage;
    juce::String qrUrl;
};

RequestsWindow::RequestsWindow (AppContext& c, RequestServer& s, Hooks h)
    : juce::DocumentWindow (T ("TornaDJ · Peticiones del público"), colours::panel, juce::DocumentWindow::allButtons), hooks (std::move (h))
{
    setUsingNativeTitleBar (true);
    setContentOwned (new Content (c, s, hooks), true);
    setResizable (true, false);
    centreWithSize (getWidth(), getHeight()); setupToolWindow (*this);
}
} // namespace torna
