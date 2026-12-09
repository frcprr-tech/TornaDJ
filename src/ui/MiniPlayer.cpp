// TornaDJ — mini reproductor
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "MiniPlayer.h"
#include "BinaryData.h"

namespace torna
{
class MiniPlayer::Content : public juce::Component
{
public:
    Content (AppContext& c, Hooks& h, MiniPlayer& w) : ctx (c), hooks (h), win (w)
    {
        logo = juce::ImageCache::getFromMemory (BinaryData::icon256_png, BinaryData::icon256_pngSize);
        auto setup = [this] (juce::TextButton& b, const juce::String& text, const juce::String& tip, float size)
        {
            b.setButtonText (text);
            b.setTooltip (tip);
            b.getProperties().set ("fontSize", size);
            b.setWantsKeyboardFocus (false);
            addAndMakeVisible (b);
        };
        setup (prev, T ("⏮"), T ("Anterior (o al principio de la canción)"), 16.0f);
        setup (play, T ("▶"), T ("Reproducir / pausa"), 18.0f);
        setup (next, T ("⏭"), T ("Siguiente (con mezcla de DJ)"), 16.0f);
        setup (pin, T ("📌"), T ("Siempre encima de las demás ventanas"), 12.0f);
        setup (full, T ("⤢"), T ("Volver a TornaDJ completo"), 15.0f);
        setup (close, T ("✕"), T ("Cerrar el mini reproductor (la música sigue)"), 12.0f);
        setAccent (play, colours::loop);
        pin.setClickingTogglesState (true);
        pin.setToggleState (ctx.props.getUserSettings()->getBoolValue ("miniOnTop", true), juce::dontSendNotification);
        prev.onClick = [this] { if (hooks.previous) hooks.previous(); };
        play.onClick = [this] { if (hooks.playPause) hooks.playPause(); };
        next.onClick = [this] { if (hooks.next) hooks.next(); };
        full.onClick = [this] { if (hooks.restore) hooks.restore(); };
        close.onClick = [this] { win.setVisible (false); };
        pin.onClick = [this]
        {
            win.setAlwaysOnTop (pin.getToggleState());
            ctx.props.getUserSettings()->setValue ("miniOnTop", pin.getToggleState());
        };
        volume.setSliderStyle (juce::Slider::LinearHorizontal);
        volume.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        volume.setRange (0.0, 1.0, 0.0);
        volume.setValue (ctx.engine.global().master.load(), juce::dontSendNotification);
        volume.setTooltip (T ("Volumen general"));
        volume.onValueChange = [this] { ctx.engine.global().master.store ((float) volume.getValue()); };
        setAccent (volume, colours::deckA);
        addAndMakeVisible (volume);
    }

    void refresh()
    {
        const int d = hooks.audibleDeck ? hooks.audibleDeck() : -1;
        const bool playing = d >= 0;
        const auto pt = playing ? T ("⏸") : T ("▶");
        if (play.getButtonText() != pt) play.setButtonText (pt);
        int show = d >= 0 ? d : (ctx.engine.global().crossfader.load() < 0.5f ? 0 : 1);
        auto t = ctx.engine.getTrack (show);
        title = t != nullptr ? t->title : T ("Nada sonando");
        artist = t != nullptr ? t->artist : (hooks.status ? hooks.status() : juce::String());
        if (t != nullptr)
        {
            auto& st = ctx.engine.state (show);
            pos = st.position.load(); len = st.duration.load();
        }
        else { pos = 0; len = 0; }
        deck = show;
        if (! volume.isMouseButtonDown()) volume.setValue (ctx.engine.global().master.load(), juce::dontSendNotification);
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        auto b = getLocalBounds().toFloat();
        g.setColour (colours::bg);
        g.fillRoundedRectangle (b, 10.0f);
        g.setColour (colours::forDeck (deck).withAlpha (0.8f));
        g.drawRoundedRectangle (b.reduced (0.5f), 10.0f, 1.2f);
        g.drawImageWithin (logo, 10, 10, 44, 44, juce::RectanglePlacement::centred);
        g.setColour (colours::text);
        g.setFont (uiFont (14.0f, true));
        g.drawText (title, textArea.withHeight (20), juce::Justification::centredLeft, true);
        g.setColour (colours::dim);
        g.setFont (uiFont (12.0f));
        g.drawText (artist, textArea.withTrimmedTop (20).withHeight (18), juce::Justification::centredLeft, true);
        // barra de progreso (clic para saltar)
        g.setColour (colours::well);
        g.fillRoundedRectangle (bar.toFloat(), 3.0f);
        if (len > 0)
        {
            g.setColour (colours::forDeck (deck));
            g.fillRoundedRectangle (bar.toFloat().withWidth ((float) (bar.getWidth() * juce::jlimit (0.0, 1.0, pos / len))), 3.0f);
        }
        g.setColour (colours::dim);
        g.setFont (uiFont (10.5f));
        g.drawText (formatTime (pos, false) + " / " + formatTime (len, false), timeArea, juce::Justification::centredRight);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (10);
        r.removeFromLeft (52);
        auto right = r.removeFromRight (100);
        auto top = right.removeFromTop (22);
        close.setBounds (top.removeFromRight (30)); top.removeFromRight (3);
        full.setBounds (top.removeFromRight (30)); top.removeFromRight (3);
        pin.setBounds (top.removeFromRight (30));
        right.removeFromTop (6);
        volume.setBounds (right.removeFromTop (22));
        auto ctl = r.removeFromRight (132);
        const int bw = 40;
        prev.setBounds (ctl.removeFromLeft (bw).withSizeKeepingCentre (bw, 34)); ctl.removeFromLeft (6);
        play.setBounds (ctl.removeFromLeft (bw).withSizeKeepingCentre (bw, 38)); ctl.removeFromLeft (6);
        next.setBounds (ctl.removeFromLeft (bw).withSizeKeepingCentre (bw, 34));
        r.removeFromRight (8);
        textArea = r.removeFromTop (38);
        r.removeFromTop (2);
        timeArea = r.removeFromBottom (14);
        bar = r.withSizeKeepingCentre (r.getWidth(), 6);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (bar.expanded (0, 6).contains (e.getPosition()) && len > 0)
        {
            const double t = len * juce::jlimit (0.0, 1.0, (e.x - bar.getX()) / (double) bar.getWidth());
            ctx.engine.send (CmdType::Seek, deck, t);
            return;
        }
        dragger.startDraggingComponent (&win, e.getEventRelativeTo (&win));
    }
    void mouseDrag (const juce::MouseEvent& e) override { dragger.dragComponent (&win, e.getEventRelativeTo (&win), nullptr); }
    void mouseUp (const juce::MouseEvent&) override
    {
        ctx.props.getUserSettings()->setValue ("miniPos", juce::String (win.getScreenPosition().x) + "," + juce::String (win.getScreenPosition().y));
    }
    void mouseDoubleClick (const juce::MouseEvent&) override { if (hooks.restore) hooks.restore(); }

private:
    AppContext& ctx;
    Hooks& hooks;
    MiniPlayer& win;
    juce::Image logo;
    juce::TextButton prev, play, next, pin, full, close;
    juce::Slider volume;
    juce::ComponentDragger dragger;
    juce::Rectangle<int> textArea, bar, timeArea;
    juce::String title, artist;
    double pos = 0, len = 0;
    int deck = 0;
};

MiniPlayer::MiniPlayer (AppContext& c, Hooks h)
    : juce::DocumentWindow (T ("TornaDJ · mini reproductor"), colours::bg, 0), ctx (c), hooks (std::move (h))
{
    getProperties().set ("tornaFree", true);   // ventana independiente: sigue visible con TornaDJ minimizado
    setUsingNativeTitleBar (false);
    setTitleBarHeight (0);
    setDropShadowEnabled (true);
    setIcon (juce::ImageCache::getFromMemory (BinaryData::icon256_png, BinaryData::icon256_pngSize));
    content = new Content (ctx, hooks, *this);
    setContentOwned (content, false);
    setSize (560, 74);
    setAlwaysOnTop (ctx.props.getUserSettings()->getBoolValue ("miniOnTop", true));
    startTimerHz (8);
}

MiniPlayer::~MiniPlayer()
{
    stopTimer();
    clearContentComponent();
}

void MiniPlayer::showNear()
{
    const auto sp = juce::StringArray::fromTokens (ctx.props.getUserSettings()->getValue ("miniPos"), ",", "");
    const juce::Point<int> saved (sp[0].getIntValue(), sp[1].getIntValue());
    const auto* disp = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
    const auto area = disp != nullptr ? disp->userArea : juce::Rectangle<int> (0, 0, 1280, 720);
    auto p = saved;
    if (! area.expanded (-40).contains (saved) && ! saved.isOrigin()) p = {};
    if (p.isOrigin()) p = { area.getRight() - getWidth() - 24, area.getBottom() - getHeight() - 24 };
    setTopLeftPosition (p);
    setVisible (true);
    toFront (false);
}

void MiniPlayer::timerCallback()
{
    if (isVisible() && content != nullptr) content->refresh();
}
} // namespace torna
