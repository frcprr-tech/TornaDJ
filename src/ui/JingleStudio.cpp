// TornaDJ — estudio de jingles: tu voz (grabada, escrita o de un archivo) sobre una música de fondo que baja
// sola mientras hablas, con efecto (radio, eco, estadio), entrada y salida suaves. Se guarda en tus jingles.
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "MainComponent.h"
#include "AnnouncerPanel.h"
#include "../engine/Analyzer.h"

namespace torna
{
namespace
{
constexpr double kSr = 44100.0;

/** Pasa un audio (de cualquier frecuencia) a estéreo a 44,1 kHz. */
juce::AudioBuffer<float> toStereo44 (const juce::AudioBuffer<float>& in, double sr)
{
    const double ratio = sr / kSr;
    const int n = (int) std::floor (in.getNumSamples() / ratio);
    juce::AudioBuffer<float> out (2, juce::jmax (1, n));
    for (int c = 0; c < 2; ++c)
    {
        const float* s = in.getReadPointer (juce::jmin (c, in.getNumChannels() - 1));
        float* d = out.getWritePointer (c);
        for (int i = 0; i < n; ++i)
        {
            const double p = i * ratio;
            const int i0 = (int) p;
            const float t = (float) (p - i0);
            d[i] = i0 + 1 < in.getNumSamples() ? s[i0] + (s[i0 + 1] - s[i0]) * t : s[juce::jmin (i0, in.getNumSamples() - 1)];
        }
    }
    return out;
}

/** Quita el silencio del principio y del final de la voz (−45 dB), dejando un respiro de 80 ms. */
void trimSilence (juce::AudioBuffer<float>& b)
{
    const int n = b.getNumSamples();
    const float thr = juce::Decibels::decibelsToGain (-45.0f) * juce::jmax (1.0e-4f, b.getMagnitude (0, n));
    int s0 = 0, s1 = n;
    auto loud = [&] (int i) { return std::abs (b.getSample (0, i)) > thr || std::abs (b.getSample (1, i)) > thr; };
    while (s0 < n && ! loud (s0)) ++s0;
    while (s1 > s0 && ! loud (s1 - 1)) --s1;
    const int pad = (int) (0.08 * kSr);
    s0 = juce::jmax (0, s0 - pad); s1 = juce::jmin (n, s1 + pad);
    if (s1 - s0 < (int) (0.2 * kSr)) return;
    juce::AudioBuffer<float> t (2, s1 - s0);
    for (int c = 0; c < 2; ++c) t.copyFrom (c, 0, b, c, s0, s1 - s0);
    b = std::move (t);
}

struct Settings
{
    int effect = 0;            // 0 ninguno · 1 radio · 2 eco · 3 estadio · 4 voz grave
    float bedDb = -6.0f;       // volumen de la música
    float duckDb = 14.0f;      // cuánto baja mientras hablas
    double intro = 2.0, outro = 3.0, bedStart = 0.0;
};

/** El jingle terminado: la voz con su efecto sobre la música, que baja sola mientras se habla. */
juce::AudioBuffer<float> mixJingle (juce::AudioBuffer<float> voice, const juce::AudioBuffer<float>* bed, const Settings& s)
{
    trimSilence (voice);
    // la voz con su efecto
    if (s.effect == 1)   // radio: solo 300-3400 Hz y un poco saturada
    {
        for (int c = 0; c < 2; ++c)
        {
            juce::IIRFilter hp, lp;
            hp.setCoefficients (juce::IIRCoefficients::makeHighPass (kSr, 320.0));
            lp.setCoefficients (juce::IIRCoefficients::makeLowPass (kSr, 3400.0));
            auto* d = voice.getWritePointer (c);
            hp.processSamples (d, voice.getNumSamples());
            lp.processSamples (d, voice.getNumSamples());
            for (int i = 0; i < voice.getNumSamples(); ++i) d[i] = std::tanh (d[i] * 2.2f) * 0.6f;
        }
    }
    else if (s.effect == 2 || s.effect == 3)
    {
        // eco (repeticiones a 280 ms) o estadio (reverberación grande): se deja sitio al final para que se apague
        const int tail = (int) ((s.effect == 2 ? 1.4 : 2.2) * kSr);
        juce::AudioBuffer<float> wet (2, voice.getNumSamples() + tail);
        wet.clear();
        for (int c = 0; c < 2; ++c) wet.copyFrom (c, 0, voice, c, 0, voice.getNumSamples());
        if (s.effect == 2)
        {
            const int dl = (int) (0.28 * kSr);
            for (int c = 0; c < 2; ++c)
            {
                auto* d = wet.getWritePointer (c);
                for (int i = dl; i < wet.getNumSamples(); ++i) d[i] += d[i - dl] * 0.38f;
            }
        }
        else
        {
            juce::Reverb rv;
            juce::Reverb::Parameters p;
            p.roomSize = 0.85f; p.damping = 0.35f; p.wetLevel = 0.32f; p.dryLevel = 0.85f; p.width = 1.0f;
            rv.setParameters (p);
            rv.setSampleRate (kSr);
            rv.processStereo (wet.getWritePointer (0), wet.getWritePointer (1), wet.getNumSamples());
        }
        voice = std::move (wet);
    }
    else if (s.effect == 4)
    {
        // voz más grave y «de locutor»: realce de graves suave y compresión
        for (int c = 0; c < 2; ++c)
        {
            juce::IIRFilter shelf;
            shelf.setCoefficients (juce::IIRCoefficients::makeLowShelf (kSr, 180.0, 0.8, juce::Decibels::decibelsToGain (5.0f)));
            auto* d = voice.getWritePointer (c);
            shelf.processSamples (d, voice.getNumSamples());
            for (int i = 0; i < voice.getNumSamples(); ++i) d[i] = std::tanh (d[i] * 1.6f) / 1.3f;
        }
    }
    // la voz siempre con el mismo volumen (pico a −2 dB)
    if (const float pk = voice.getMagnitude (0, voice.getNumSamples()); pk > 1.0e-4f) voice.applyGain (0.8f / pk);

    const int intro = bed != nullptr ? (int) (s.intro * kSr) : (int) (0.15 * kSr);
    const int outro = bed != nullptr ? (int) (s.outro * kSr) : (int) (0.25 * kSr);
    const int total = intro + voice.getNumSamples() + outro;
    juce::AudioBuffer<float> out (2, total);
    out.clear();
    if (bed != nullptr && bed->getNumSamples() > 0)
    {
        const float level = juce::Decibels::decibelsToGain (s.bedDb), ducked = juce::Decibels::decibelsToGain (s.bedDb - s.duckDb);
        const int fadeIn = (int) (0.4 * kSr), fadeOut = juce::jmin (outro, (int) (2.0 * kSr));
        const int v0 = intro, v1 = intro + voice.getNumSamples();
        const int ramp = (int) (0.35 * kSr);   // la música baja y sube en 0,35 s
        for (int i = 0; i < total; ++i)
        {
            float g = level;
            if (i > v0 - ramp && i < v1 + ramp)
            {
                const float in = juce::jlimit (0.0f, 1.0f, (float) (i - (v0 - ramp)) / ramp);
                const float outR = juce::jlimit (0.0f, 1.0f, (float) ((v1 + ramp) - i) / ramp);
                const float k = juce::jmin (in, outR);
                g = level + (ducked - level) * k;
            }
            if (i < fadeIn) g *= (float) i / fadeIn;
            if (i > total - fadeOut) g *= (float) (total - i) / fadeOut;
            const int src = i % bed->getNumSamples();   // si la música es más corta, se repite
            for (int c = 0; c < 2; ++c) out.addSample (c, i, bed->getSample (juce::jmin (c, bed->getNumChannels() - 1), src) * g);
        }
    }
    for (int c = 0; c < 2; ++c) out.addFrom (c, intro, voice, c, 0, voice.getNumSamples());
    // sin saturar: el resultado entero a −1 dB como mucho
    if (const float pk = out.getMagnitude (0, total); pk > 0.89f) out.applyGain (0.89f / pk);
    return out;
}

class JingleContent : public juce::Component, private juce::Timer
{
public:
    JingleContent (AppContext& c, std::function<void (const juce::File&)> playFn, std::function<void (const juce::File&, const juce::String&)> addFn)
        : ctx (c), play (std::move (playFn)), addJingle (std::move (addFn))
    {
        for (auto* b : { &srcMic, &srcText, &srcFile })
        {
            b->setRadioGroupId (8801);
            b->onClick = [this] { refreshSource(); };
            addAndMakeVisible (b);
        }
        srcMic.setButtonText (T ("Grabarla con el micrófono"));
        srcText.setButtonText (T ("Escribirla y que la lea una voz"));
        srcFile.setButtonText (T ("Usar un archivo de audio"));
        srcText.setToggleState (true, juce::dontSendNotification);

        recBtn.setButtonText (T ("● Grabar"));
        recBtn.onClick = [this] { recording ? stopRecording() : startRecording(); };
        text.setMultiLine (true);
        text.setReturnKeyStartsNewLine (true);
        text.setTextToShowWhenEmpty (T ("Por ejemplo: «¡Bienvenidos a la boda de Ana y Luis! Esta noche suena TornaDJ»"), colours::dim);
        speakBtn.setButtonText (T ("Crear la voz"));
        speakBtn.onClick = [this] { makeSpeech(); };
        fileBtn.setButtonText (T ("Elegir archivo…"));
        fileBtn.onClick = [this] { chooseVoiceFile(); };
        for (auto* comp : std::initializer_list<juce::Component*> { &recBtn, &text, &speakBtn, &fileBtn }) addChildComponent (comp);

        bedBtn.setButtonText (T ("Música de fondo: de mi biblioteca…"));
        bedBtn.onClick = [this] { juce::Component::SafePointer<JingleContent> safe (this); pickLibrarySong (ctx, bedBtn, [safe] (const juce::String& p) { if (safe != nullptr) safe->loadBed (juce::File (p)); }); };
        noBedBtn.setButtonText (T ("Sin música"));
        noBedBtn.onClick = [this] { bed.setSize (0, 0); bedName.clear(); repaint(); };
        addAndMakeVisible (bedBtn); addAndMakeVisible (noBedBtn);

        auto slider = [this] (juce::Slider& s, double lo, double hi, double v, double step, const juce::String& suffix)
        {
            s.setSliderStyle (juce::Slider::LinearHorizontal);
            s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 70, 22);
            s.setRange (lo, hi, step);
            s.setValue (v, juce::dontSendNotification);
            s.setTextValueSuffix (suffix);
            addAndMakeVisible (s);
        };
        slider (bedStart, 0.0, 600.0, 30.0, 1.0, " s");
        slider (bedLevel, -24.0, 0.0, -6.0, 0.5, " dB");
        slider (duck, 0.0, 30.0, 14.0, 0.5, " dB");
        slider (intro, 0.0, 8.0, 2.0, 0.5, " s");
        slider (outro, 0.0, 10.0, 3.0, 0.5, " s");
        effect.addItemList ({ T ("Sin efecto"), T ("Radio (como por teléfono)"), T ("Eco"), T ("Estadio (sala grande)"), T ("Voz de locutor (más grave)") }, 1);
        effect.setSelectedId (1, juce::dontSendNotification);
        addAndMakeVisible (effect);

        listenBtn.setButtonText (T ("▶ Escuchar"));
        listenBtn.onClick = [this] { listen(); };
        saveBtn.setButtonText (T ("Guardar en mis jingles…"));
        setAccent (saveBtn, colours::loop);
        saveBtn.onClick = [this] { save(); };
        addAndMakeVisible (listenBtn); addAndMakeVisible (saveBtn);
        refreshSource();
        setSize (760, 600);
        startTimerHz (20);
    }
    ~JingleContent() override { if (recording) ctx.engine.setInputTap (nullptr, 0, 1); }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        g.setFont (uiFont (13.0f, true));
        g.setColour (colours::loop);
        g.drawText (T ("1 · Tu voz"), 20, 12, 300, 20, juce::Justification::centredLeft);
        g.drawText (T ("2 · La música de fondo"), 20, 222, 400, 20, juce::Justification::centredLeft);
        g.drawText (T ("3 · Cómo suena"), 20, 340, 400, 20, juce::Justification::centredLeft);
        g.setFont (uiFont (12.5f));
        g.setColour (colours::text.withAlpha (0.85f));
        juce::String v = voice.getNumSamples() > 0 ? T ("Voz lista: ") + juce::String (voice.getNumSamples() / kSr, 1) + " s" : T ("Todavía no hay voz");
        if (recording) v = T ("Grabando… ") + juce::String (recorded.getNumSamples() / juce::jmax (1.0, recRate), 1) + T (" s  (habla cerca del micrófono)");
        g.drawText (v, 20, 190, getWidth() - 40, 20, juce::Justification::centredLeft, true);
        if (recording)
        {
            g.setColour (colours::well); g.fillRect (20, 210, getWidth() - 40, 6);
            g.setColour (level > 0.9f ? colours::rec : colours::loop);
            g.fillRect (20, 210, (int) ((getWidth() - 40) * juce::jlimit (0.0f, 1.0f, level)), 6);
        }
        g.drawText (bedName.isEmpty() ? T ("Sin música de fondo") : T ("Música: ") + bedName, 20, 278, getWidth() - 40, 20, juce::Justification::centredLeft, true);
        g.setColour (colours::dim);
        for (auto [lab, s] : { std::pair { T ("Empieza en"), &bedStart }, std::pair { T ("Volumen de la música"), &bedLevel },
                               std::pair { T ("Baja mientras hablas"), &duck }, std::pair { T ("Música antes de hablar"), &intro },
                               std::pair { T ("Música después"), &outro } })
            g.drawText (lab, 20, s->getY(), 180, s->getHeight(), juce::Justification::centredLeft);
        g.drawText (T ("Efecto de la voz"), 20, effect.getY(), 180, effect.getHeight(), juce::Justification::centredLeft);
        g.setColour (failed ? colours::cue : colours::dim);
        g.drawFittedText (status, 20, getHeight() - 78, getWidth() - 40, 30, juce::Justification::topLeft, 2, 1.0f);
    }

    void resized() override
    {
        int y = 38;
        for (auto* b : { &srcMic, &srcText, &srcFile }) { b->setBounds (20, y, 320, 24); y += 26; }
        recBtn.setBounds (360, 38, 140, 30);
        fileBtn.setBounds (360, 38, 180, 30);
        text.setBounds (360, 38, getWidth() - 380, 100);
        speakBtn.setBounds (360, 144, 140, 28);
        bedBtn.setBounds (20, 246, 300, 28);
        noBedBtn.setBounds (330, 246, 110, 28);
        y = 300;
        bedStart.setBounds (200, y, getWidth() - 220, 26);
        y = 366;
        for (auto* s : { &bedLevel, &duck, &intro, &outro }) { s->setBounds (200, y, getWidth() - 220, 26); y += 30; }
        effect.setBounds (200, y, 260, 26);
        listenBtn.setBounds (20, getHeight() - 42, 160, 32);
        saveBtn.setBounds (getWidth() - 240, getHeight() - 42, 220, 32);
    }

private:
    void refreshSource()
    {
        recBtn.setVisible (srcMic.getToggleState());
        text.setVisible (srcText.getToggleState()); speakBtn.setVisible (srcText.getToggleState());
        fileBtn.setVisible (srcFile.getToggleState());
        repaint();
    }

    // ---- la voz
    void startRecording()
    {
        if (ctx.enableInputs && ! ctx.enableInputs (2)) { setStatus (T ("No hay entrada de micrófono: revisa Ajustes › Sonido"), true); return; }
        auto* dev = ctx.devices.getCurrentAudioDevice();
        if (dev == nullptr || dev->getActiveInputChannels().countNumberOfSetBits() == 0) { setStatus (T ("La tarjeta no tiene el micrófono activado (Ajustes › Sonido)"), true); return; }
        recRate = dev->getCurrentSampleRate();
        recorded.setSize (2, 0);
        ctx.engine.setInputTap (&tap, 0, dev->getActiveInputChannels().countNumberOfSetBits() > 1 ? 1 : 0);
        recording = true;
        recBtn.setButtonText (T ("■ Parar"));
        setStatus (T ("Grabando: di tu texto y pulsa «Parar». El silencio del principio y del final se quita solo."), false);
    }
    void stopRecording()
    {
        pullTap();
        ctx.engine.setInputTap (nullptr, 0, 1);
        recording = false;
        recBtn.setButtonText (T ("● Grabar otra vez"));
        if (recorded.getNumSamples() < (int) (0.3 * recRate)) { setStatus (T ("No se grabó nada: revisa que el micrófono esté conectado"), true); return; }
        voice = toStereo44 (recorded, recRate);
        setStatus (T ("Voz grabada. Ahora elige la música (paso 2) y pulsa «Escuchar»."), false);
    }
    void pullTap()
    {
        float buf[4096];
        int got;
        while ((got = tap.pull (buf, 2048)) > 0)
        {
            const int at = recorded.getNumSamples();
            recorded.setSize (2, at + got, true, false, true);
            float pk = 0;
            for (int i = 0; i < got; ++i)
            {
                recorded.setSample (0, at + i, buf[i * 2]); recorded.setSample (1, at + i, buf[i * 2 + 1]);
                pk = juce::jmax (pk, std::abs (buf[i * 2]));
            }
            level = juce::jmax (pk, level * 0.8f);
        }
    }
    void timerCallback() override
    {
        if (! recording) return;
        pullTap();
        if (recorded.getNumSamples() > recRate * 60) stopRecording();   // como mucho 1 minuto
        repaint();
    }

    void makeSpeech()
    {
        const auto t = text.getText().trim();
        if (t.isEmpty()) { setStatus (T ("Escribe primero lo que debe decir la voz"), true); return; }
        setStatus (T ("Creando la voz…"), false);
        juce::Component::SafePointer<JingleContent> safe (this);
        launchBackground ([safe, t]
        {
            juce::String err;
            const auto f = AnnouncerPanel::speak (t, err);
            juce::MessageManager::callAsync ([safe, f, err]
            {
                if (safe == nullptr) return;
                if (! f.existsAsFile())
                {
                    safe->setStatus (err == "falta-voz" ? T ("Falta una voz: instálala en AJUSTES ▾ › Componentes y actualizaciones (Voces naturales o espeak-ng)")
                                                        : T ("No se pudo crear la voz: ") + err, true);
                    return;
                }
                safe->loadVoice (f);
            });
        }, 5);
    }
    void chooseVoiceFile()
    {
        chooser = std::make_unique<juce::FileChooser> (T ("La voz del jingle"), juce::File::getSpecialLocation (juce::File::userMusicDirectory), "*.wav;*.mp3;*.flac;*.ogg;*.m4a;*.aiff");
        juce::Component::SafePointer<JingleContent> safe (this);
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [safe] (const juce::FileChooser& fc) { if (safe != nullptr && fc.getResult().existsAsFile()) safe->loadVoice (fc.getResult()); });
    }
    void loadVoice (const juce::File& f)
    {
        juce::AudioFormatManager fm; fm.registerBasicFormats();
        juce::AudioBuffer<float> b; double sr = 0; juce::String err;
        if (! analyzer::decodeFile (fm, f, b, sr, err)) { setStatus (T ("No se pudo abrir: ") + err, true); return; }
        if (b.getNumSamples() > sr * 120) { setStatus (T ("La voz es muy larga (más de 2 minutos)"), true); return; }
        voice = toStereo44 (b, sr);
        setStatus (T ("Voz lista. Elige la música (paso 2) y pulsa «Escuchar»."), false);
    }

    // ---- la música
    void loadBed (const juce::File& f)
    {
        setStatus (T ("Abriendo la música…"), false);
        juce::Component::SafePointer<JingleContent> safe (this);
        launchBackground ([safe, f]
        {
            juce::AudioFormatManager fm; fm.registerBasicFormats();
            juce::AudioBuffer<float> b; double sr = 0; juce::String err;
            const bool ok = analyzer::decodeFile (fm, f, b, sr, err);
            auto s44 = ok ? toStereo44 (b, sr) : juce::AudioBuffer<float>();
            juce::MessageManager::callAsync ([safe, f, ok, err, s44]
            {
                if (safe == nullptr) return;
                if (! ok) { safe->setStatus (T ("No se pudo abrir la música: ") + err, true); return; }
                safe->bed = s44;
                safe->bedName = f.getFileNameWithoutExtension();
                safe->bedStart.setRange (0.0, juce::jmax (1.0, s44.getNumSamples() / kSr - 5.0), 1.0);
                safe->setStatus (T ("Música lista. Elige desde qué segundo empieza (el estribillo suele ir bien) y pulsa «Escuchar»."), false);
            });
        }, 5);
    }

    // ---- el resultado
    bool render (juce::AudioBuffer<float>& out)
    {
        if (voice.getNumSamples() == 0) { setStatus (T ("Primero la voz (paso 1)"), true); return false; }
        Settings s;
        s.effect = effect.getSelectedId() - 1;
        s.bedDb = (float) bedLevel.getValue(); s.duckDb = (float) duck.getValue();
        s.intro = intro.getValue(); s.outro = outro.getValue();
        std::unique_ptr<juce::AudioBuffer<float>> bedPart;
        if (bed.getNumSamples() > 0)
        {
            const int from = juce::jlimit (0, bed.getNumSamples() - 1, (int) (bedStart.getValue() * kSr));
            const int len = bed.getNumSamples() - from;
            bedPart = std::make_unique<juce::AudioBuffer<float>> (2, len);
            for (int c = 0; c < 2; ++c) bedPart->copyFrom (c, 0, bed, c, from, len);
        }
        out = mixJingle (voice, bedPart.get(), s);
        return true;
    }
    juce::File writeWav (const juce::AudioBuffer<float>& b, const juce::File& f)
    {
        f.deleteFile();
        f.getParentDirectory().createDirectory();
        std::unique_ptr<juce::OutputStream> os (f.createOutputStream());
        juce::WavAudioFormat wav;
        if (auto w = std::unique_ptr<juce::AudioFormatWriter> (wav.createWriterFor (os.get(), kSr, 2, 16, {}, 0)))
        {
            os.release();
            w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
            return f;
        }
        return {};
    }
    void listen()
    {
        juce::AudioBuffer<float> out;
        if (! render (out)) return;
        const auto f = writeWav (out, juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tornadj-jingle-prueba.wav"));
        if (f.existsAsFile() && play) play (f);
        setStatus (T ("Sonando por la salida principal (") + juce::String (out.getNumSamples() / kSr, 1) + T (" s). Si te gusta, «Guardar en mis jingles…»."), false);
    }
    void save()
    {
        juce::AudioBuffer<float> out;
        if (! render (out)) return;
        auto* w = new juce::AlertWindow (T ("Guardar el jingle"), T ("Ponle un nombre (por ejemplo «Bienvenida boda» o «Hora del brindis»)."), juce::MessageBoxIconType::NoIcon);
        w->addTextEditor ("n", {}, T ("Nombre:"));
        w->addButton (T ("Guardar"), 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton (T ("Cancelar"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
        juce::Component::SafePointer<JingleContent> safe (this);
        w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w, out] (int r)
        {
            if (safe == nullptr || r != 1) return;
            const auto n = w->getTextEditorContents ("n").trim();
            if (n.isEmpty()) return;
            const auto dir = Library::dataDirectory().getChildFile ("jingles");
            const auto f = safe->writeWav (out, dir.getNonexistentChildFile (juce::File::createLegalFileName (n), ".wav"));
            if (! f.existsAsFile()) { safe->setStatus (T ("No se pudo guardar el jingle"), true); return; }
            if (safe->addJingle) safe->addJingle (f, n);
            safe->setStatus (T ("Guardado en tus jingles (pestaña SAMPLER › ANIMADOR) como «") + n + T ("». Archivo: ") + f.getFullPathName(), false);
        }), true);
    }
    void setStatus (const juce::String& s, bool bad) { status = s; failed = bad; repaint(); }

    AppContext& ctx;
    std::function<void (const juce::File&)> play;
    std::function<void (const juce::File&, const juce::String&)> addJingle;
    juce::ToggleButton srcMic, srcText, srcFile;
    juce::TextButton recBtn, speakBtn, fileBtn, bedBtn, noBedBtn, listenBtn, saveBtn;
    juce::TextEditor text;
    juce::Slider bedStart, bedLevel, duck, intro, outro;
    juce::ComboBox effect;
    juce::AudioBuffer<float> voice, bed, recorded;
    juce::String bedName, status;
    bool failed = false, recording = false;
    double recRate = 48000.0;
    float level = 0;
    AudioEngine::MasterTap tap { 48000 * 4 };
    std::unique_ptr<juce::FileChooser> chooser;
};

class JingleWindow : public juce::DocumentWindow
{
public:
    JingleWindow (AppContext& c, std::function<void (const juce::File&)> playFn, std::function<void (const juce::File&, const juce::String&)> addFn,
                  std::function<void()> onClose)
        : juce::DocumentWindow (T ("Estudio de jingles"), colours::panel, juce::DocumentWindow::allButtons), closed (std::move (onClose))
    {
        setUsingNativeTitleBar (false);
        setContentOwned (new JingleContent (c, std::move (playFn), std::move (addFn)), true);
        setResizable (true, false);
        setResizeLimits (700, 640, 1600, 1100);   // más pequeña no cabe: aparece la barra de desplazamiento
        setupToolWindow (*this);
    }
    void closeButtonPressed() override { if (closed) juce::MessageManager::callAsync (closed); }
    std::function<void()> closed;
};
} // namespace

/** Prueba automática (TORNADJ_TEST_JINGLE=voz.wav|musica.wav|salida.wav|efecto): mezcla sin ventana y escribe el resultado. */
static void jingleSelfTest (const juce::String& spec)
{
    const auto parts = juce::StringArray::fromTokens (spec, "|", {});
    if (parts.size() < 3) return;
    juce::AudioFormatManager fm; fm.registerBasicFormats();
    juce::AudioBuffer<float> v, b; double sv = 0, sb = 0; juce::String err;
    juce::String report;
    if (! analyzer::decodeFile (fm, juce::File (parts[0]), v, sv, err)) report << "voz: " << err << "\n";
    const bool haveBed = parts[1].isNotEmpty() && analyzer::decodeFile (fm, juce::File (parts[1]), b, sb, err);
    Settings s; s.effect = parts.size() > 3 ? parts[3].getIntValue() : 0;
    auto voice = toStereo44 (v, sv);
    auto bed = haveBed ? toStereo44 (b, sb) : juce::AudioBuffer<float>();
    const auto out = mixJingle (voice, haveBed ? &bed : nullptr, s);
    juce::File f (parts[2]); f.deleteFile();
    std::unique_ptr<juce::OutputStream> os (f.createOutputStream());
    juce::WavAudioFormat wav;
    if (auto w = std::unique_ptr<juce::AudioFormatWriter> (wav.createWriterFor (os.get(), kSr, 2, 16, {}, 0))) { os.release(); w->writeFromAudioSampleBuffer (out, 0, out.getNumSamples()); }
    // nivel de la música antes de la voz, durante y después (para comprobar que baja y sube)
    auto rms = [&] (double t0, double t1) { const int a = juce::jlimit (0, out.getNumSamples() - 1, (int) (t0 * kSr)), n = juce::jlimit (1, out.getNumSamples() - a, (int) ((t1 - t0) * kSr)); return juce::Decibels::gainToDecibels (out.getRMSLevel (0, a, n)); };
    report << "duracion " << out.getNumSamples() / kSr << " s · pico " << juce::Decibels::gainToDecibels (out.getMagnitude (0, out.getNumSamples())) << " dB\n";
    report << "musica sola (0.6-1.6 s) " << rms (0.6, 1.6) << " dB · final (ultimos 2.5-1.5 s) " << rms (out.getNumSamples() / kSr - 2.5, out.getNumSamples() / kSr - 1.5) << " dB\n";
    juce::File (parts[2] + ".txt").replaceWithText (report);
}

void MainComponent::showJingleStudio()
{
    if (const auto t = juce::SystemStats::getEnvironmentVariable ("TORNADJ_TEST_JINGLE", {}); t.isNotEmpty()) jingleSelfTest (t);
    if (jingleWindow != nullptr) { jingleWindow->setVisible (true); jingleWindow->toFront (true); return; }
    juce::Component::SafePointer<MainComponent> safe (this);
    jingleWindow = std::make_unique<JingleWindow> (ctx,
        [safe] (const juce::File& f) { if (safe != nullptr && safe->announcer != nullptr) safe->announcer->playFile (f); },
        [safe] (const juce::File& f, const juce::String& n) { if (safe != nullptr && safe->announcer != nullptr) safe->announcer->addJingle (f, n); },
        [safe] { if (safe != nullptr) safe->jingleWindow.reset(); });
    jingleWindow->centreAroundComponent (this, jingleWindow->getWidth(), jingleWindow->getHeight());
    jingleWindow->setVisible (true);
}
} // namespace torna
