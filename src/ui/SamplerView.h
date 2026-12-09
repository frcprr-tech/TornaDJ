#pragma once

#include "Ui.h"
#include "engine/SampleBank.h"

namespace torna
{
/** Sampler de 8 pads: clic para disparar, clic derecho para cargar un sonido propio. */
class SamplerView : public juce::Component
{
public:
    explicit SamplerView (AppContext& c) : ctx (c)
    {
        for (int i = 0; i < kNumSamplerSlots; ++i)
        {
            auto& b = pads[(size_t) i];
            b.setWantsKeyboardFocus (false);
            b.getProperties().set ("fontSize", 10.5f);
            b.getProperties().set ("bold", true);
            setAccent (b, juce::Colour (0xff8e6cf0));
            b.setTooltip (T ("Clic: disparar · clic derecho: cargar otro sonido"));
            b.onPress = [this, i] { ctx.engine.send (CmdType::SamplerTrigger, 0, i); };
            b.onSecondary = [this, i] { showMenu (i); };
            addAndMakeVisible (b);
        }
        volume.slider.bind (&ctx.engine.global().samplerVolume, 0.0, 1.0, 0.8);
        volume.slider.setTooltip ("Volumen del sampler");
        addAndMakeVisible (volume);
    }

    /** Carga los sonidos (propios guardados o los de fábrica). */
    void loadAll()
    {
        defaults = samples::makeDefaults (48000.0);
        for (int i = 0; i < kNumSamplerSlots; ++i)
        {
            SampleData::Ptr s = defaults[(size_t) i];
            const juce::File custom (ctx.props.getUserSettings()->getValue ("sample" + juce::String (i)));
            if (custom.existsAsFile())
            {
                juce::String err;
                if (auto c = samples::loadFromFile (custom, err)) s = c;
            }
            ctx.engine.loadSample (i, s);
        }
        refresh();
    }

    void refresh()
    {
        for (int i = 0; i < kNumSamplerSlots; ++i)
        {
            auto s = ctx.engine.getSample (i);
            const auto name = s != nullptr ? s->name : T ("—");
            if (pads[(size_t) i].getButtonText() != name) pads[(size_t) i].setButtonText (name);
            pads[(size_t) i].setToggleState (ctx.engine.samplerPlaying[(size_t) i].load(), juce::dontSendNotification);
        }
        volume.slider.refresh();
    }

    void paint (juce::Graphics& g) override
    {
        auto b = getLocalBounds().toFloat().reduced (0.5f);
        g.setColour (colours::panel);
        g.fillRoundedRectangle (b, 8.0f);
        g.setColour (colours::line);
        g.drawRoundedRectangle (b, 8.0f, 1.0f);
        g.setColour (colours::dim);
        g.setFont (uiFont (10.0f, true));
        g.drawText ("SAMPLER", getLocalBounds().reduced (10, 6).removeFromTop (14), juce::Justification::centredLeft);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (8);
        auto top = r.removeFromTop (16);
        volume.setBounds (top.removeFromRight (16).withSizeKeepingCentre (18, 18));
        r.removeFromTop (4);
        const int pw = (r.getWidth() - 3 * 4) / 4, ph = (r.getHeight() - 4) / 2;
        for (int i = 0; i < kNumSamplerSlots; ++i)
            pads[(size_t) i].setBounds (r.getX() + (i % 4) * (pw + 4), r.getY() + (i / 4) * (ph + 4), pw, ph);
    }

private:
    void showMenu (int i)
    {
        juce::PopupMenu m;
        m.addItem (T ("Cargar un sonido…"), [this, i]
        {
            chooser = std::make_unique<juce::FileChooser> (T ("Sonido para el pad ") + juce::String (i + 1),
                                                           juce::File::getSpecialLocation (juce::File::userMusicDirectory));
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this, i] (const juce::FileChooser& fc)
            {
                const auto f = fc.getResult();
                if (! f.existsAsFile()) return;
                juce::String err;
                if (auto s = samples::loadFromFile (f, err))
                {
                    ctx.engine.loadSample (i, s);
                    ctx.props.getUserSettings()->setValue ("sample" + juce::String (i), f.getFullPathName());
                    refresh();
                }
                else ctx.notify (T ("No se pudo cargar el sonido: ") + err);
            });
        });
        m.addItem (T ("Volver al sonido de fábrica"), [this, i]
        {
            ctx.engine.loadSample (i, defaults[(size_t) i]);
            ctx.props.getUserSettings()->removeValue ("sample" + juce::String (i));
            refresh();
        });
        m.addItem (T ("Detener"), [this, i] { ctx.engine.send (CmdType::SamplerStop, 0, i); });
        m.showMenuAsync (juce::PopupMenu::Options());
    }

    AppContext& ctx;
    std::array<PressButton, kNumSamplerSlots> pads;
    Knob volume { "", colours::text, false };
    std::vector<SampleData::Ptr> defaults;
    std::unique_ptr<juce::FileChooser> chooser;
};
} // namespace torna
