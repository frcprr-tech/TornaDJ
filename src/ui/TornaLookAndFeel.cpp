#include "TornaLookAndFeel.h"

namespace torna
{
juce::String formatTime (double s, bool tenths)
{
    if (! std::isfinite (s) || s < 0) s = 0;
    const int m = (int) (s / 60.0);
    const double sec = s - m * 60.0;
    if (tenths) return juce::String (m) + ":" + (sec < 10 ? "0" : "") + juce::String (sec, 1);
    return juce::String (m) + ":" + juce::String ((int) sec).paddedLeft ('0', 2);
}

TornaLookAndFeel::TornaLookAndFeel()
    : juce::LookAndFeel_V4 (juce::LookAndFeel_V4::ColourScheme {
          colours::bg, colours::panel, colours::panel2, colours::line, colours::text,
          colours::panel2, colours::text, colours::deckA, colours::text })
{
    refreshColours();
}

void TornaLookAndFeel::refreshColours()
{
    using namespace juce;
    setColourScheme (LookAndFeel_V4::ColourScheme { colours::bg, colours::panel, colours::panel2, colours::line, colours::text,
                                                     colours::panel2, colours::text, colours::deckA, colours::text });
    setColour (ResizableWindow::backgroundColourId, colours::bg);
    setColour (TextButton::buttonColourId, colours::panel2);
    setColour (TextButton::buttonOnColourId, colours::deckA);
    setColour (TextButton::textColourOffId, colours::text);
    setColour (TextButton::textColourOnId, Colours::white);
    setColour (ComboBox::backgroundColourId, colours::panel2);
    setColour (ComboBox::outlineColourId, colours::line);
    setColour (ComboBox::textColourId, colours::text);
    setColour (ComboBox::arrowColourId, colours::dim);
    setColour (PopupMenu::backgroundColourId, colours::panel2);
    setColour (PopupMenu::highlightedBackgroundColourId, colours::deckA.withAlpha (0.5f));
    setColour (PopupMenu::textColourId, colours::text);
    setColour (TextEditor::backgroundColourId, colours::well);
    setColour (TextEditor::outlineColourId, colours::line);
    setColour (TextEditor::focusedOutlineColourId, colours::deckA);
    setColour (TextEditor::textColourId, colours::text);
    setColour (TextEditor::highlightColourId, colours::deckA.withAlpha (0.4f));
    setColour (CaretComponent::caretColourId, colours::text);
    setColour (ListBox::backgroundColourId, colours::panel);
    setColour (ListBox::outlineColourId, Colours::transparentBlack);
    setColour (TableHeaderComponent::textColourId, colours::dim);
    setColour (TreeView::backgroundColourId, colours::panel);
    setColour (TreeView::selectedItemBackgroundColourId, colours::panel2);
    setColour (ScrollBar::thumbColourId, colours::line);
    setColour (Label::textColourId, colours::text);
    setColour (ToggleButton::textColourId, colours::text);
    setColour (ToggleButton::tickColourId, colours::deckA);
    setColour (TabbedButtonBar::tabTextColourId, colours::dim);
    setColour (TabbedButtonBar::frontTextColourId, colours::text);
    setColour (TabbedComponent::backgroundColourId, colours::panel);
    setColour (TabbedComponent::outlineColourId, colours::line);
    setColour (TooltipWindow::backgroundColourId, colours::panel2);
    setColour (TooltipWindow::textColourId, colours::text);
    setColour (TooltipWindow::outlineColourId, colours::line);
    setColour (AlertWindow::backgroundColourId, colours::panel);
    setColour (AlertWindow::textColourId, colours::text);
    setColour (DocumentWindow::textColourId, colours::text);
}

void TornaLookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos,
                                         float a0, float a1, juce::Slider& s)
{
    using namespace juce;
    const auto accent = getAccent (s, colours::text);
    const bool bipolar = (bool) s.getProperties()["bipolar"];
    auto r = Rectangle<float> ((float) x, (float) y, (float) w, (float) h).reduced (2.0f);
    const float radius = jmin (r.getWidth(), r.getHeight()) * 0.5f;
    const auto c = r.getCentre();
    const float ang = a0 + pos * (a1 - a0);

    // pista
    Path track;
    track.addCentredArc (c.x, c.y, radius - 2, radius - 2, 0, a0, a1, true);
    g.setColour (colours::well);
    g.strokePath (track, PathStrokeType (3.0f, PathStrokeType::curved, PathStrokeType::rounded));
    // valor
    const float from = bipolar ? (a0 + a1) * 0.5f : a0;
    if (std::abs (ang - from) > 0.01f)
    {
        Path val;
        val.addCentredArc (c.x, c.y, radius - 2, radius - 2, 0, jmin (from, ang), jmax (from, ang), true);
        g.setColour (accent);
        g.strokePath (val, PathStrokeType (3.0f, PathStrokeType::curved, PathStrokeType::rounded));
    }
    // cuerpo
    const float body = radius * 0.72f;
    g.setGradientFill (ColourGradient (Colour (0xff3a3e46), c.x, c.y - body, Colour (0xff23262b), c.x, c.y + body, false));
    g.fillEllipse (c.x - body, c.y - body, body * 2, body * 2);
    g.setColour (Colour (0xff0b0c0e));
    g.drawEllipse (c.x - body, c.y - body, body * 2, body * 2, 1.2f);
    // indicador
    Path ptr;
    ptr.addRoundedRectangle (-1.2f, -body + 2.0f, 2.4f, body * 0.55f, 1.2f);
    g.setColour (Colours::white.withAlpha (s.isEnabled() ? 0.92f : 0.4f));
    g.fillPath (ptr, AffineTransform::rotation (ang).translated (c.x, c.y));
}

void TornaLookAndFeel::drawLinearSlider (juce::Graphics& g, int x, int y, int w, int h, float sliderPos,
                                         float, float, juce::Slider::SliderStyle style, juce::Slider& s)
{
    using namespace juce;
    const auto accent = getAccent (s, colours::text);
    auto r = Rectangle<float> ((float) x, (float) y, (float) w, (float) h);
    if (style == Slider::LinearVertical)
    {
        const float cx = r.getCentreX();
        g.setColour (colours::well);
        g.fillRoundedRectangle (cx - 2.5f, r.getY(), 5.0f, r.getHeight(), 2.5f);
        // marcas
        g.setColour (colours::line);
        for (int i = 0; i <= 10; ++i)
        {
            const float yy = r.getY() + r.getHeight() * i / 10.0f;
            g.fillRect (cx - 12.0f, yy, 5.0f, 1.0f);
            g.fillRect (cx + 7.0f, yy, 5.0f, 1.0f);
        }
        if ((bool) s.getProperties()["bipolar"])
        {
            g.setColour (colours::dim);
            g.fillRect (cx - 13.0f, r.getCentreY() - 0.5f, 26.0f, 1.5f);
        }
        const float capH = 26.0f, capW = jmin (r.getWidth() - 2.0f, 34.0f);
        Rectangle<float> cap (cx - capW / 2, sliderPos - capH / 2, capW, capH);
        g.setGradientFill (ColourGradient (Colour (0xff4a4f58), cap.getX(), cap.getY(), Colour (0xff272a30), cap.getX(), cap.getBottom(), false));
        g.fillRoundedRectangle (cap, 3.0f);
        g.setColour (accent);
        g.fillRect (cap.getX() + 3, cap.getCentreY() - 1.0f, cap.getWidth() - 6, 2.0f);
        g.setColour (Colours::black.withAlpha (0.6f));
        g.drawRoundedRectangle (cap, 3.0f, 1.0f);
    }
    else
    {
        const float cy = r.getCentreY();
        g.setColour (colours::well);
        g.fillRoundedRectangle (r.getX(), cy - 2.5f, r.getWidth(), 5.0f, 2.5f);
        g.setColour (colours::dim);
        g.fillRect (r.getCentreX() - 0.5f, cy - 10.0f, 1.5f, 20.0f);
        const float capW = 20.0f, capH = jmin (r.getHeight() - 2.0f, 30.0f);
        Rectangle<float> cap (sliderPos - capW / 2, cy - capH / 2, capW, capH);
        g.setGradientFill (ColourGradient (Colour (0xff4a4f58), cap.getX(), cap.getY(), Colour (0xff272a30), cap.getX(), cap.getBottom(), false));
        g.fillRoundedRectangle (cap, 3.0f);
        g.setColour (Colours::white.withAlpha (0.85f));
        g.fillRect (cap.getCentreX() - 1.0f, cap.getY() + 3, 2.0f, cap.getHeight() - 6);
    }
}

void TornaLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&, bool over, bool down)
{
    using namespace juce;
    auto r = b.getLocalBounds().toFloat().reduced (0.5f);
    const auto accent = getAccent (b, colours::deckA);
    const bool on = b.getToggleState();
    Colour fill = on ? accent : colours::panel2;
    if (down) fill = fill.brighter (0.15f);
    if (! b.isEnabled()) fill = fill.withAlpha (0.5f);
    g.setColour (fill);
    g.fillRoundedRectangle (r, 4.0f);
    g.setColour (on ? accent.brighter (0.3f) : (over ? (colours::light ? colours::dim : Colour (0xff59616d)) : colours::line));
    g.drawRoundedRectangle (r, 4.0f, 1.0f);
}

juce::Font TornaLookAndFeel::getTextButtonFont (juce::TextButton& b, int h)
{
    const auto v = b.getProperties()["fontSize"];
    return uiFont (v.isVoid() ? juce::jmin (13.0f, h * 0.5f) : (float) v, (bool) b.getProperties()["bold"]);
}

void TornaLookAndFeel::drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool)
{
    g.setFont (getTextButtonFont (b, b.getHeight()));
    g.setColour (b.getToggleState() ? juce::Colours::white : (b.isEnabled() ? colours::text : colours::dim));
    g.drawFittedText (b.getButtonText(), b.getLocalBounds().reduced (3, 1), juce::Justification::centred, 1, 0.8f);
}

void TornaLookAndFeel::drawComboBox (juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox& box)
{
    auto r = juce::Rectangle<float> (0, 0, (float) w, (float) h).reduced (0.5f);
    g.setColour (colours::panel2);
    g.fillRoundedRectangle (r, 4.0f);
    g.setColour (box.hasKeyboardFocus (false) ? colours::deckA : colours::line);
    g.drawRoundedRectangle (r, 4.0f, 1.0f);
    juce::Path arrow;
    const float ax = (float) w - 14.0f, ay = h * 0.5f;
    arrow.addTriangle (ax - 4, ay - 2, ax + 4, ay - 2, ax, ay + 3);
    g.setColour (colours::dim);
    g.fillPath (arrow);
}

juce::Font TornaLookAndFeel::getComboBoxFont (juce::ComboBox&) { return uiFont (13.0f); }

void TornaLookAndFeel::drawTableHeaderBackground (juce::Graphics& g, juce::TableHeaderComponent& h)
{
    g.fillAll (colours::light ? colours::panel2 : juce::Colour (0xff202227));
    g.setColour (colours::line);
    g.fillRect (0, h.getHeight() - 1, h.getWidth(), 1);
}

void TornaLookAndFeel::drawTableHeaderColumn (juce::Graphics& g, juce::TableHeaderComponent&, const juce::String& name, int,
                                              int w, int h, bool over, bool, int flags)
{
    if (over) g.fillAll (colours::panel2);
    g.setColour (colours::dim);
    g.setFont (uiFont (12.0f, true));
    auto r = juce::Rectangle<int> (0, 0, w, h).reduced (6, 0);
    if ((flags & (juce::TableHeaderComponent::sortedForwards | juce::TableHeaderComponent::sortedBackwards)) != 0)
    {
        juce::Path p;
        const float x = (float) r.getRight() - 6.0f, y = h * 0.5f;
        if (flags & juce::TableHeaderComponent::sortedForwards) p.addTriangle (x - 4, y + 2, x + 4, y + 2, x, y - 3);
        else p.addTriangle (x - 4, y - 2, x + 4, y - 2, x, y + 3);
        g.fillPath (p);
        r.removeFromRight (14);
    }
    g.drawText (name, r, juce::Justification::centredLeft, true);
}

void TornaLookAndFeel::drawToggleButton (juce::Graphics& g, juce::ToggleButton& b, bool over, bool)
{
    auto r = b.getLocalBounds();
    auto box = r.removeFromLeft (r.getHeight()).toFloat().reduced (5.0f);
    g.setColour (b.getToggleState() ? colours::deckA : colours::well);
    g.fillRoundedRectangle (box, 3.0f);
    g.setColour (over ? colours::text : colours::line);
    g.drawRoundedRectangle (box, 3.0f, 1.0f);
    if (b.getToggleState())
    {
        juce::Path tick;
        tick.startNewSubPath (box.getX() + box.getWidth() * 0.22f, box.getCentreY());
        tick.lineTo (box.getX() + box.getWidth() * 0.43f, box.getBottom() - box.getHeight() * 0.25f);
        tick.lineTo (box.getRight() - box.getWidth() * 0.2f, box.getY() + box.getHeight() * 0.25f);
        g.setColour (juce::Colours::white);
        g.strokePath (tick, juce::PathStrokeType (2.0f));
    }
    g.setColour (colours::text);
    g.setFont (uiFont (14.0f));
    g.drawFittedText (b.getButtonText(), r.withTrimmedLeft (4), juce::Justification::centredLeft, 2);
}
} // namespace torna

namespace torna
{
void TornaLookAndFeel::drawDocumentWindowTitleBar (juce::DocumentWindow& win, juce::Graphics& g, int w, int h, int titleSpaceX, int titleSpaceW,
                                                   const juce::Image*, bool)
{
    g.setColour (colours::panel);
    g.fillRect (0, 0, w, h);
    g.setColour (colours::line);
    g.fillRect (0, h - 1, w, 1);
    g.setColour (win.isActiveWindow() ? colours::text : colours::dim);
    g.setFont (uiFont ((float) h * 0.5f, true));
    g.drawText (win.getName(), titleSpaceX + 8, 0, juce::jmax (0, titleSpaceW - 16), h, juce::Justification::centredLeft, true);
}

namespace
{
struct TitleButton : juce::Button
{
    TitleButton (const juce::String& n, int t) : juce::Button (n), type (t) {}
    int type;
    void paintButton (juce::Graphics& g, bool over, bool down) override
    {
        auto r = getLocalBounds().toFloat().reduced (2.0f, 3.0f);
        const auto hot = type == juce::DocumentWindow::closeButton ? colours::rec : colours::deckA;
        g.setColour (down ? hot.withAlpha (0.55f) : over ? hot.withAlpha (0.35f) : colours::panel2);
        g.fillRoundedRectangle (r, 4.0f);
        g.setColour (colours::line);
        g.drawRoundedRectangle (r, 4.0f, 1.0f);
        g.setColour (colours::text);
        const auto c = r.getCentre();
        const float s = juce::jmin (r.getWidth(), r.getHeight()) * 0.22f;
        if (type == juce::DocumentWindow::minimiseButton)
            g.fillRect (juce::Rectangle<float> (c.x - s, c.y + s * 0.6f, 2.0f * s, 1.6f));
        else if (type == juce::DocumentWindow::maximiseButton)
            g.drawRect (juce::Rectangle<float> (c.x - s, c.y - s, 2.0f * s, 2.0f * s), 1.5f);
        else
        {
            juce::Path x;
            x.addLineSegment ({ c.x - s, c.y - s, c.x + s, c.y + s }, 1.7f);
            x.addLineSegment ({ c.x - s, c.y + s, c.x + s, c.y - s }, 1.7f);
            g.fillPath (x);
        }
    }
};
}

juce::Button* TornaLookAndFeel::createDocumentWindowButton (int buttonType)
{
    auto* b = new TitleButton (buttonType == juce::DocumentWindow::closeButton ? "close"
                               : buttonType == juce::DocumentWindow::maximiseButton ? "maximise" : "minimise", buttonType);
    b->setTooltip (buttonType == juce::DocumentWindow::closeButton ? T ("Cerrar")
                   : buttonType == juce::DocumentWindow::maximiseButton ? T ("Pantalla completa o tamaño normal (también con doble clic en el título)") : T ("Minimizar"));
    return b;
}

void TornaLookAndFeel::positionDocumentWindowButtons (juce::DocumentWindow&, int titleBarX, int titleBarY, int titleBarW, int titleBarH,
                                                      juce::Button* minimise, juce::Button* maximise, juce::Button* close, bool)
{
    const int bw = juce::jmin (44, titleBarH * 2), gap = 4;
    int x = titleBarX + titleBarW - bw - gap;
    for (auto* b : { close, maximise, minimise })
        if (b != nullptr) { b->setBounds (x, titleBarY, bw, titleBarH); x -= bw + gap; }
}
} // namespace torna
