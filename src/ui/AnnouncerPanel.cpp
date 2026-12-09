// TornaDJ — micrófono del animador, jingles y saludos
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "AnnouncerPanel.h"
#include "engine/Platform.h"
#include "ai/AiTools.h"
#include "engine/Analyzer.h"
#include "engine/Components.h"
#include "engine/TagReader.h"
#include "library/Library.h"

namespace torna
{
AnnouncerPanel::AnnouncerPanel (AppContext& c) : ctx (c)
{
    auto* s = ctx.props.getUserSettings();
    auto& g = ctx.engine.global();
    mic.setTooltip (T ("Habla por el micrófono de la tarjeta: la música baja sola mientras hablas"));
    mic.onClick = [this]
    {
        if (mic.getToggleState() && enableMicInput && ! enableMicInput())
        {
            mic.setToggleState (false, juce::dontSendNotification);
            ctx.notify (T ("No se encontró una entrada de micrófono: elígela en Ajustes → Audio"));
        }
        ctx.engine.global().micOn.store (mic.getToggleState());
    };
    addAndMakeVisible (mic);
    auto setupSlider = [this] (juce::Slider& sl, double v, const juce::String& tip)
    {
        sl.setSliderStyle (juce::Slider::LinearHorizontal);
        sl.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        sl.setRange (0.0, 1.0, 0.0);
        sl.setValue (v, juce::dontSendNotification);
        sl.setTooltip (tip);
        setAccent (sl, colours::cue);
        addAndMakeVisible (sl);
    };
    setupSlider (micGain, s->getDoubleValue ("micGain", 0.33), T ("Volumen del micrófono"));
    setupSlider (duck, s->getDoubleValue ("duck", 0.7), T ("Cuánto baja la música cuando hablas o suena un jingle"));
    micGain.onValueChange = [this] { ctx.engine.global().micGain.store ((float) micGain.getValue() * 3.0f); ctx.props.getUserSettings()->setValue ("micGain", micGain.getValue()); };
    // el control va de «no baja» a −30 dB (casi en silencio); por defecto, −21 dB: la voz se entiende siempre
    duck.onValueChange = [this]
    {
        ctx.engine.global().duckLevel.store (duckGainFor (duck.getValue()));
        ctx.props.getUserSettings()->setValue ("duck", duck.getValue());
        duck.setTooltip (T ("Cuánto baja la música cuando hablas o suena un jingle o un saludo: ") + juce::String (-30.0 * duck.getValue(), 0) + " dB");
    };
    g.micGain.store ((float) micGain.getValue() * 3.0f);
    g.duckLevel.store (duckGainFor (duck.getValue()));
    duck.setTooltip (T ("Cuánto baja la música cuando hablas o suena un jingle o un saludo: ") + juce::String (-30.0 * duck.getValue(), 0) + " dB");

    list.setRowHeight (26);
    list.setColour (juce::ListBox::backgroundColourId, colours::well);
    addAndMakeVisible (list);
    add.setTooltip (T ("Añadir una cuña, jingle o locución (MP3, WAV…)"));
    add.onClick = [this]
    {
        chooser = std::make_unique<juce::FileChooser> (T ("Jingle o locución"), juce::File::getSpecialLocation (juce::File::userMusicDirectory), supportedWildcard());
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::canSelectMultipleItems,
            [this] (const juce::FileChooser& fc)
            {
                for (const auto& f : fc.getResults()) jingles.push_back ({ f.getFullPathName(), f.getFileNameWithoutExtension(), 0, 0 });
                save(); list.updateContent(); repaint();
            });
    };
    voice.setTooltip (T ("Crea un saludo hablado (cumpleaños, bienvenida…) y lo dice por encima de la música"));
    voice.onClick = [this] { greeting(); };
    studio.setTooltip (T ("Estudio de jingles: graba o escribe tu voz y ponle música de fondo"));
    studio.onClick = [this] { if (openStudio) openStudio(); };
    addAndMakeVisible (studio);
    stop.setTooltip (T ("Parar el jingle"));
    stop.onClick = [this] { ctx.engine.stopJingle(); };
    for (auto* b : { &add, &voice, &stop }) addAndMakeVisible (*b);
    load();
    startTimerHz (10);
}

AnnouncerPanel::~AnnouncerPanel() { ctx.engine.global().micOn.store (false); }

void AnnouncerPanel::load()
{
    const auto j = juce::JSON::parse (Library::dataDirectory().getChildFile ("jingles.json"));
    if (auto* a = j.getArray())
        for (auto& v : *a) jingles.push_back ({ v["p"].toString(), v["n"].toString(), (int) v["cada"], 0 });
}

void AnnouncerPanel::save() const
{
    juce::Array<juce::var> arr;
    for (auto& jn : jingles)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("p", jn.path); o->setProperty ("n", jn.name); o->setProperty ("cada", jn.everyMinutes);
        arr.add (juce::var (o));
    }
    Library::dataDirectory().getChildFile ("jingles.json").replaceWithText (juce::JSON::toString (arr));
}

float AnnouncerPanel::duckGainFor (double v) { return v <= 0.001 ? 1.0f : (float) std::pow (10.0, -30.0 * v / 20.0); }

void AnnouncerPanel::playFile (const juce::File& f, bool isVoice)
{
    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    SampleData::Ptr s = new SampleData();
    juce::String err;
    if (! analyzer::decodeFile (fm, f, s->audio, s->sampleRate, err)) { ctx.notify (T ("No se pudo abrir el jingle: ") + err); return; }
    if (s->audio.getNumSamples() > s->sampleRate * 180) s->audio.setSize (2, (int) (s->sampleRate * 180), true);
    s->name = f.getFileNameWithoutExtension();
    if (isVoice)
    {
        // las voces sintéticas salen bajitas: se llevan a un pico de −1 dB para que se oigan sobre la música
        const float pk = s->audio.getMagnitude (0, s->audio.getNumSamples());
        if (pk > 1.0e-4f) s->audio.applyGain (0.89f / pk);
    }
    ctx.engine.playJingle (s);
}

void AnnouncerPanel::addJingle (const juce::File& f, const juce::String& name)
{
    for (auto& j : jingles) if (j.path == f.getFullPathName()) { j.name = name; save(); list.updateContent(); repaint(); return; }
    jingles.push_back ({ f.getFullPathName(), name, 0, 0 });
    save(); list.updateContent(); repaint();
}

void AnnouncerPanel::play (int row)
{
    if (row < 0 || row >= (int) jingles.size()) return;
    jingles[(size_t) row].lastPlayed = juce::Time::currentTimeMillis();
    playFile (juce::File (jingles[(size_t) row].path));
}

void AnnouncerPanel::timerCallback()
{
    // medidor del micrófono
    const float p = ctx.engine.micPeak.exchange (0.0f);
    shownPeak = std::max (p, shownPeak * 0.85f);
    repaint (meterArea);
    // jingles programados «cada N minutos»: suenan solos, la música baja mientras tanto
    static int tick = 0;
    if (++tick % 50 != 0 || ctx.engine.jinglePlaying.load()) return;
    const auto now = juce::Time::currentTimeMillis();
    for (int i = 0; i < (int) jingles.size(); ++i)
    {
        auto& jn = jingles[(size_t) i];
        if (jn.everyMinutes <= 0) continue;
        if (jn.lastPlayed == 0) { jn.lastPlayed = now; continue; }   // empieza a contar al abrir
        if (now - jn.lastPlayed >= (juce::int64) jn.everyMinutes * 60000 && (ctx.engine.state (0).playing.load() || ctx.engine.state (1).playing.load()))
        {
            play (i);
            ctx.notify (T ("Jingle programado: ") + jn.name);
            break;
        }
    }
}

void AnnouncerPanel::paint (juce::Graphics& g)
{
    g.setColour (colours::dim);
    g.setFont (uiFont (11.0f, true));
    g.drawText (T ("ANIMADOR"), labelArea, juce::Justification::centredLeft);
    g.setFont (uiFont (10.5f));
    g.drawText (T ("volumen"), micGain.getBounds().translated (0, -12).withHeight (12), juce::Justification::centredLeft);
    g.drawText (T ("bajar la música al hablar"), duck.getBounds().translated (0, -12).withHeight (12), juce::Justification::centredLeft);
    g.setColour (colours::well);
    g.fillRoundedRectangle (meterArea.toFloat(), 2.0f);
    const float db = juce::Decibels::gainToDecibels (shownPeak, -60.0f);
    g.setColour (shownPeak > 0.9f ? colours::rec : colours::loop);
    g.fillRoundedRectangle (meterArea.toFloat().withWidth (meterArea.getWidth() * juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f)), 2.0f);
}

void AnnouncerPanel::paintOverChildren (juce::Graphics& g)
{
    if (jingles.empty())
    {
        g.setColour (colours::dim);
        g.setFont (uiFont (11.5f));
        g.drawFittedText (T ("«+ Jingle» añade cuñas y locuciones. Doble clic: suena encima de la música. Clic derecho: programarlo cada N minutos."),
                          list.getBounds().reduced (8), juce::Justification::centred, 4);
    }
}

void AnnouncerPanel::resized()
{
    auto r = getLocalBounds();
    labelArea = r.removeFromTop (18);
    auto row = r.removeFromTop (26);
    mic.setBounds (row.removeFromLeft (100));
    meterArea = row.reduced (4, 9);
    r.removeFromTop (14);
    row = r.removeFromTop (20);
    micGain.setBounds (row.removeFromLeft (row.getWidth() / 2 - 4));
    row.removeFromLeft (8);
    duck.setBounds (row);
    r.removeFromTop (6);
    row = r.removeFromTop (26);
    stop.setBounds (row.removeFromRight (32));
    row.removeFromRight (4);
    studio.setBounds (row.removeFromRight (70));
    row.removeFromRight (4);
    add.setBounds (row.removeFromLeft (row.getWidth() / 2 - 2));
    row.removeFromLeft (4);
    voice.setBounds (row);
    r.removeFromTop (4);
    list.setBounds (r);
}

void AnnouncerPanel::paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected)
{
    if (row < 0 || row >= (int) jingles.size()) return;
    const auto& jn = jingles[(size_t) row];
    g.fillAll (selected ? colours::panel2 : colours::well);
    g.setColour (colours::text);
    g.setFont (uiFont (12.5f));
    g.drawText (T ("♪ ") + jn.name, 6, 0, w - 110, h, juce::Justification::centredLeft, true);
    if (jn.everyMinutes > 0)
    {
        g.setColour (colours::cue);
        g.setFont (uiFont (11.0f));
        g.drawText (T ("cada ") + juce::String (jn.everyMinutes) + " min", w - 104, 0, 98, h, juce::Justification::centredRight);
    }
}

void AnnouncerPanel::listBoxItemClicked (int row, const juce::MouseEvent& e)
{
    if (! e.mods.isPopupMenu() || row < 0 || row >= (int) jingles.size()) return;
    juce::PopupMenu m, every;
    m.addItem (T ("Que suene ahora"), [this, row] { play (row); });
    for (int mins : { 0, 10, 15, 20, 30, 45, 60 })
        every.addItem (mins == 0 ? T ("Solo cuando yo lo pulse") : T ("Cada ") + juce::String (mins) + T (" minutos"), true,
                       jingles[(size_t) row].everyMinutes == mins, [this, row, mins] { jingles[(size_t) row].everyMinutes = mins; jingles[(size_t) row].lastPlayed = juce::Time::currentTimeMillis(); save(); list.repaint(); });
    m.addSubMenu (T ("Programar"), every);
    m.addItem (T ("Quitar de la lista"), [this, row] { deleteKeyPressed (row); });
    m.showMenuAsync ({});
}

void AnnouncerPanel::deleteKeyPressed (int row)
{
    if (row < 0 || row >= (int) jingles.size()) return;
    jingles.erase (jingles.begin() + row);
    save(); list.updateContent(); repaint();
}

bool AnnouncerPanel::playJingleNamed (const juce::String& query)
{
    if (jingles.empty()) return false;
    auto norm = [] (juce::String s) { return s.toLowerCase().replaceCharacters (juce::String::fromUTF8 ("áéíóúñü"), "aeiounu"); };
    const auto q = norm (query).trim();
    int best = q.isEmpty() ? 0 : -1;
    for (int i = 0; i < (int) jingles.size() && best < 0; ++i)
        if (norm (jingles[(size_t) i].name).contains (q)) best = i;
    if (best < 0)
        for (int i = 0; i < (int) jingles.size() && best < 0; ++i)
            for (auto& w : juce::StringArray::fromTokens (q, " ", ""))
                if (w.length() > 3 && norm (jingles[(size_t) i].name).contains (w)) { best = i; break; }
    if (best < 0) return false;
    play (best);
    return true;
}

juce::File AnnouncerPanel::speak (const juce::String& text, juce::String& error)
{
    // voz natural (Piper) si está elegida e instalada
    if (const auto id = naturalVoice() ? naturalVoice()() : juce::String(); id.isNotEmpty() && aitools::piperInstalled() && aitools::voiceInstalled (id))
    {
        const auto out = Library::dataDirectory().getChildFile ("saludos").getNonexistentChildFile ("saludo", ".wav");
        out.getParentDirectory().createDirectory();
        juce::String err;
        if (aitools::speak (id, text, out, err)) return out;
        error = err;   // si falla, se intenta con la robótica
    }
    juce::File exe;
    for (auto* n : { "espeak-ng", "espeak" })
        if (exe = platform::findProgram (n, { "eSpeak NG" }); exe.existsAsFile()) break;   // Windows: el instalador de eSpeak NG
    if (! exe.existsAsFile()) { error = "falta-voz"; return {}; }
    const auto out = Library::dataDirectory().getChildFile ("saludos").getNonexistentChildFile ("saludo", ".wav");
    out.getParentDirectory().createDirectory();
    juce::ChildProcess p;
    // voz en español latinoamericano, un poco más lenta y grave para que suene a locutor
    if (! p.start (juce::StringArray { exe.getFullPathName(), "-v", "es-419", "-s", "150", "-p", "40", "-w", out.getFullPathName(), text }))
    { error = "No se pudo ejecutar espeak-ng"; return {}; }
    p.waitForProcessToFinish (20000);
    if (! out.existsAsFile() || out.getSize() < 1000)
    {
        // versiones antiguas no tienen «es-419»: voz de España
        juce::ChildProcess q;
        q.start (juce::StringArray { exe.getFullPathName(), "-v", "es", "-s", "150", "-w", out.getFullPathName(), text });
        q.waitForProcessToFinish (20000);
    }
    if (! out.existsAsFile() || out.getSize() < 1000) { error = juce::String::fromUTF8 ("La voz no generó audio"); return {}; }
    return out;
}

void AnnouncerPanel::greeting()
{
    auto* w = new juce::AlertWindow (T ("Saludo por voz"), T ("TornaDJ lo dice por encima de la música (que baja sola mientras tanto)."),
                                     juce::MessageBoxIconType::NoIcon, this);
    w->addComboBox ("tipo", { T ("Cumpleaños"), T ("Bienvenida"), T ("Aniversario"), T ("Felicitaciones"), T ("Texto libre") }, T ("Tipo:"));
    w->addTextEditor ("nombre", {}, T ("Nombre:"));
    w->addTextEditor ("libre", {}, T ("Texto libre (opcional):"));
    w->addComboBox ("guardar", { T ("Solo decirlo ahora"), T ("Decirlo y guardarlo en la lista de jingles") }, T ("Guardar:"));
    w->addButton (T ("Decirlo ya"), 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Cancelar", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    juce::Component::SafePointer<AnnouncerPanel> safe (this);
    w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w] (int r)
    {
        if (r != 1 || safe == nullptr) return;
        const auto name = w->getTextEditorContents ("nombre").trim();
        juce::String text;
        switch (w->getComboBoxComponent ("tipo")->getSelectedItemIndex())
        {
            case 0: text = T ("¡Atención todos! Hoy celebramos el cumpleaños de ") + name + T (". ¡Feliz cumpleaños! Un aplauso."); break;
            case 1: text = T ("¡Bienvenidos! Gracias por acompañarnos") + (name.isNotEmpty() ? T (" en esta noche especial de ") + name : juce::String()) + T (". ¡Que empiece la fiesta!"); break;
            case 2: text = T ("¡Felicitaciones a ") + name + T (" en su aniversario! Que vengan muchos años más."); break;
            case 3: text = T ("¡Muchas felicidades a ") + name + T ("! Un fuerte aplauso."); break;
            default: text = w->getTextEditorContents ("libre"); break;
        }
        if (w->getTextEditorContents ("libre").trim().isNotEmpty() && w->getComboBoxComponent ("tipo")->getSelectedItemIndex() != 4)
            text << " " << w->getTextEditorContents ("libre").trim();
        const bool keep = w->getComboBoxComponent ("guardar")->getSelectedItemIndex() == 1;
        // la voz se crea en segundo plano: con la voz natural tarda varios segundos (en Windows congelaba
        // la ventana hasta 14 s mientras la música seguía sonando)
        safe->ctx.notify (T ("Preparando el saludo…"));
        launchBackground ([safe, text, keep]
        {
            juce::String err;
            const auto f = speak (text, err);
            juce::MessageManager::callAsync ([safe, text, keep, f, err]
            {
                if (safe == nullptr) return;
                if (! f.existsAsFile())
                {
                    if (err == "falta-voz")
                        juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, T ("Falta la voz"),
                           #if JUCE_WINDOWS
                            T ("No hay ninguna voz instalada. Instala las voces naturales en la ventana de IA (o eSpeak NG para Windows) y vuelve a intentarlo. ¿Abrir la ventana de IA?"), T ("Abrir"), "Cancelar", safe.getComponent(),
                           #else
                            T ("Los saludos usan la voz libre espeak-ng. ¿Instalarla ahora? (pedirá tu contraseña)"), T ("Instalar"), "Cancelar", safe.getComponent(),
                           #endif
                            juce::ModalCallbackFunction::create ([safe] (int rr)
                            {
                                if (rr != 1 || safe == nullptr) return;
                               #if JUCE_WINDOWS
                                if (safe->ctx.openAi) safe->ctx.openAi();
                               #else
                                components::sharedInstaller().start (components::Installer::Task::InstallSpeech, {},
                                    [safe] (bool, const juce::String& s) { if (safe != nullptr) safe->ctx.notify (s); });
                               #endif
                            }));
                    else safe->ctx.notify (T ("No se pudo crear el saludo: ") + err);
                    return;
                }
                safe->playFile (f, true);
                if (keep)
                {
                    safe->jingles.push_back ({ f.getFullPathName(), text.substring (0, 40), 0, 0 });
                    safe->save(); safe->list.updateContent(); safe->repaint();
                }
            });
        }, 5);
    }), true);
}
} // namespace torna
