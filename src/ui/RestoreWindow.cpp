// TornaDJ — taller de restauración (ver RestoreWindow.h y engine/Restore.h)
//   Flujo: grabar o abrir una cara → elegir el soporte → ajustar escuchando un trozo (A original, B restaurado,
//   C lo que se quitó, con el volumen igualado) → partir en canciones → identificarlas → guardar en la biblioteca.
//   Para que una cara de 25 minutos no llene la memoria, se escucha un trozo (la selección o 30 s) y al guardar
//   cada canción se restaura por separado.
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "RestoreWindow.h"
#include "ABPlayer.h"
#include "engine/Restore.h"
#include "engine/Analyzer.h"
#include "engine/FFmpeg.h"
#include "library/Processed.h"
#include "library/EqCurves.h"
#include "net/Identify.h"

namespace torna
{
/** Título limpio a partir de un nombre de archivo: sin el número de pista delante («01 - », «01 - 01 - »…) ni
    «(reparada)»/«(restaurada)» al final. Antes, cada vez que se restauraba una canción ya restaurada, el nombre
    crecía: «01 - 01 - 01 - No me quieras tanto». */
static juce::String cleanTitle (juce::String t)
{
    t = t.trim();
    for (;;)
    {
        int k = 0;
        while (k < t.length() && k < 3 && juce::CharacterFunctions::isDigit (t[k])) ++k;
        if (k > 0 && t.substring (k).startsWith (" - ")) { t = t.substring (k + 3).trim(); continue; }
        if (k > 0 && t.substring (k).startsWith (". ")) { t = t.substring (k + 2).trim(); continue; }
        break;
    }
    for (const char* suf : { " (reparada)", " (restaurada)" })
        if (t.endsWithIgnoreCase (juce::String::fromUTF8 (suf))) t = t.dropLastCharacters ((int) juce::String::fromUTF8 (suf).length()).trim();
    return t.isEmpty() ? juce::String ("Pista") : t;
}

namespace
{
using Buffer = juce::AudioBuffer<float>;
using BufferPtr = std::shared_ptr<const Buffer>;

juce::File restoreFolder() { return juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile (juce::String::fromUTF8 ("TornaDJ Restauración")); }
juce::File presetFolder() { return Library::dataDirectory().getChildFile ("restauracion"); }
juce::String timeText (double s) { const int t = (int) std::max (0.0, s); return juce::String (t / 60) + ":" + juce::String (t % 60).paddedLeft ('0', 2); }

// ================================================================================== vista de la grabación
class RecordingView : public juce::Component, private juce::Timer
{
public:
    std::function<void()> onSelection;
    std::function<void (double)> onSeek;
    BufferPtr audio;
    double sr = 44100;
    bool spectral = false;
    double t0 = 0, t1 = 1;            // tramo visible (s)
    double sel0 = -1, sel1 = -1;      // selección (s)
    float f0 = 0, f1 = 0;             // selección de frecuencias (espectrograma)
    double playhead = -1;
    bool shiftExtend = false;
    /** Selecciona un tramo (en segundos); sin argumentos, toda la grabación. */
    void select (double a, double b)
    {
        const double d = duration();
        sel0 = juce::jlimit (0.0, d, juce::jmin (a, b)); sel1 = juce::jlimit (0.0, d, juce::jmax (a, b));
        if (sel1 - sel0 < 0.01) sel0 = sel1 = -1;
        f0 = f1 = 0;
        if (onSelection) onSelection();
        repaint();
    }
    void selectAll() { if (audio != nullptr) select (0.0, duration()); }
    void clearSelection() { sel0 = sel1 = -1; f0 = f1 = 0; if (onSelection) onSelection(); repaint(); }
    std::vector<std::pair<double, double>> tracks;
    std::vector<restore::SpectralRegion> regions;

    void setAudio (BufferPtr a, double rate)
    {
        audio = std::move (a); sr = rate;
        t0 = 0; t1 = duration();
        sel0 = sel1 = -1; f0 = f1 = 0;
        buildPeaks();
        specImage = {}; specDirty = true;
        repaint();
    }
    double duration() const { return audio != nullptr ? audio->getNumSamples() / sr : 1.0; }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::well);
        if (audio == nullptr)
        {
            g.setColour (colours::dim); g.setFont (uiFont (15.0f));
            g.drawFittedText (T ("Abre una grabación o graba un disco o un casete desde la entrada de tu tarjeta de sonido.\n\nArrastra sobre la imagen para elegir un trozo (para escucharlo, aprender el ruido o, en el espectrograma, marcar un ruido para borrarlo)."),
                              getLocalBounds().reduced (30), juce::Justification::centred, 6);
            return;
        }
        const int w = getWidth(), h = getHeight() - 16;
        if (spectral)
        {
            if (specImage.isValid()) g.drawImage (specImage, 0, 0, w, h, 0, 0, specImage.getWidth(), specImage.getHeight());
            else { g.setColour (colours::dim); g.drawText (T ("Calculando el espectrograma…"), getLocalBounds(), juce::Justification::centred); }
            g.setFont (uiFont (10.0f)); g.setColour (colours::text.withAlpha (0.6f));
            for (float f : { 50.f, 100.f, 200.f, 500.f, 1000.f, 2000.f, 5000.f, 10000.f })
                if (f < maxHz()) { const int y = (int) yOfHz (f); g.drawHorizontalLine (y, 0, 6); g.drawText (f >= 1000 ? juce::String ((int) (f / 1000)) + "k" : juce::String ((int) f), 8, y - 6, 40, 12, juce::Justification::centredLeft); }
            for (const auto& r : regions)
            {
                g.setColour (colours::cue);
                g.drawRect (juce::Rectangle<float> ((float) xOf (r.t0), yOfHz (r.f1), (float) (xOf (r.t1) - xOf (r.t0)), yOfHz (r.f0) - yOfHz (r.f1)), 1.5f);
            }
        }
        else
        {
            const int mid = h / 2;
            g.setColour (colours::deckA.withAlpha (0.85f));
            const double spp = (t1 - t0) * sr / w;
            for (int x = 0; x < w; ++x)
            {
                const int s0 = (int) ((t0 * sr) + x * spp), s1 = (int) ((t0 * sr) + (x + 1) * spp);
                float mn = 0, mx = 0;
                peakRange (s0, juce::jmax (s0 + 1, s1), mn, mx);
                g.drawVerticalLine (x, (float) (mid - mx * mid), (float) (mid - mn * mid + 1));
            }
            g.setColour (colours::line); g.drawHorizontalLine (mid, 0, (float) w);
        }
        for (size_t i = 0; i < tracks.size(); ++i)
        {
            const float x0 = (float) xOf (tracks[i].first), x1 = (float) xOf (tracks[i].second);
            g.setColour (colours::loop.withAlpha (0.10f));
            g.fillRect (x0, 0.0f, x1 - x0, (float) h);
            g.setColour (colours::loop);
            g.drawVerticalLine ((int) x0, 0, (float) h);
            g.setFont (uiFont (12.0f, true));
            g.drawText (juce::String ((int) i + 1), (int) x0 + 3, 2, 30, 14, juce::Justification::centredLeft);
        }
        if (sel1 > sel0)
        {
            const float x0 = (float) xOf (sel0), x1 = (float) xOf (sel1);
            g.setColour (colours::hot.withAlpha (0.18f));
            if (spectral && f1 > f0) g.fillRect (juce::Rectangle<float> (x0, yOfHz (f1), x1 - x0, yOfHz (f0) - yOfHz (f1)));
            else g.fillRect (x0, 0.0f, x1 - x0, (float) h);
            g.setColour (colours::hot);
            g.drawVerticalLine ((int) x0, 0, (float) h); g.drawVerticalLine ((int) x1, 0, (float) h);
        }
        if (playhead >= 0) { g.setColour (colours::text); g.drawVerticalLine ((int) xOf (playhead), 0, (float) h); }
        // regla de tiempo
        g.setColour (colours::panel2); g.fillRect (0, h, w, 16);
        g.setColour (colours::dim); g.setFont (uiFont (10.0f));
        const double span = t1 - t0;
        const double step = span > 1200 ? 120 : span > 300 ? 30 : span > 60 ? 10 : span > 15 ? 2 : 0.5;
        for (double t = std::ceil (t0 / step) * step; t < t1; t += step)
            g.drawText (timeText (t), (int) xOf (t) - 20, h + 2, 40, 12, juce::Justification::centred);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (audio == nullptr) return;
        if (e.mods.isShiftDown() && sel1 > sel0)
        {
            // Mayúsculas + clic: alarga o acorta la selección por el borde más cercano
            const double t = tOf (e.x);
            downT = std::abs (t - sel0) < std::abs (t - sel1) ? sel1 : sel0;
            sel0 = juce::jmin (downT, t); sel1 = juce::jmax (downT, t);
            shiftExtend = true;
            repaint();
            return;
        }
        downT = tOf (e.x); downHz = hzOf ((float) e.y);
        sel0 = sel1 = -1; f0 = f1 = 0;
        repaint();
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (audio == nullptr) return;
        const double t = tOf (e.x);
        sel0 = juce::jmin (t, downT); sel1 = juce::jmax (t, downT);
        if (spectral) { const float hz = hzOf ((float) e.y); f0 = juce::jmin (hz, downHz); f1 = juce::jmax (hz, downHz); }
        repaint();
    }
    void mouseUp (const juce::MouseEvent& e) override
    {
        if (audio == nullptr) return;
        if (shiftExtend) { shiftExtend = false; if (onSelection) onSelection(); repaint(); return; }
        if (e.getDistanceFromDragStart() < 4) { sel0 = sel1 = -1; playhead = downT; if (onSeek) onSeek (downT); }
        if (onSelection) onSelection();
        repaint();
    }
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        if (audio == nullptr) return;
        const double d = duration();
        if (e.mods.isShiftDown() || std::abs (w.deltaX) > std::abs (w.deltaY))
        {
            const double shift = (t1 - t0) * 0.15 * (w.deltaX != 0 ? -w.deltaX : -w.deltaY) * 4;
            const double len = t1 - t0;
            t0 = juce::jlimit (0.0, juce::jmax (0.0, d - len), t0 + shift); t1 = t0 + len;
        }
        else
        {
            const double at = tOf (e.x);
            const double f = w.deltaY > 0 ? 0.8 : 1.25;
            double len = juce::jlimit (0.05, d, (t1 - t0) * f);
            t0 = juce::jlimit (0.0, juce::jmax (0.0, d - len), at - (at - t0) * len / (t1 - t0)); t1 = t0 + len;
        }
        specDirty = true;
        repaint();
    }
    void zoomAll() { t0 = 0; t1 = duration(); specDirty = true; repaint(); }
    void resized() override { specDirty = true; }

private:
    double xOf (double t) const { return (t - t0) / juce::jmax (1e-6, t1 - t0) * getWidth(); }
    double tOf (int x) const { return juce::jlimit (0.0, duration(), t0 + (double) x / juce::jmax (1, getWidth()) * (t1 - t0)); }
    float maxHz() const { return (float) juce::jmin (20000.0, sr / 2); }
    float yOfHz (float hz) const { const float h = (float) (getHeight() - 16); return h * (1.0f - std::log (juce::jmax (30.0f, hz) / 30.0f) / std::log (maxHz() / 30.0f)); }
    float hzOf (float y) const { const float h = (float) (getHeight() - 16); return 30.0f * std::pow (maxHz() / 30.0f, 1.0f - juce::jlimit (0.0f, 1.0f, y / h)); }

    void buildPeaks()
    {
        peaks.clear();
        if (audio == nullptr) return;
        const int n = audio->getNumSamples();
        for (int s = 0; s < n; s += kBlock)
        {
            float mn = 0, mx = 0;
            for (int c = 0; c < audio->getNumChannels(); ++c)
            {
                const auto r = juce::FloatVectorOperations::findMinAndMax (audio->getReadPointer (c) + s, juce::jmin (kBlock, n - s));
                mn = std::min (mn, r.getStart()); mx = std::max (mx, r.getEnd());
            }
            peaks.push_back ({ mn, mx });
        }
    }
    void peakRange (int s0, int s1, float& mn, float& mx) const
    {
        mn = mx = 0;
        if (audio == nullptr) return;
        const int n = audio->getNumSamples();
        s0 = juce::jlimit (0, n, s0); s1 = juce::jlimit (0, n, s1);
        if (s1 - s0 >= kBlock * 2)
        {
            for (int b = s0 / kBlock; b <= (s1 - 1) / kBlock && b < (int) peaks.size(); ++b) { mn = std::min (mn, peaks[(size_t) b].first); mx = std::max (mx, peaks[(size_t) b].second); }
            return;
        }
        for (int c = 0; c < audio->getNumChannels(); ++c)
            for (int i = s0; i < s1; ++i) { const float v = audio->getSample (c, i); mn = std::min (mn, v); mx = std::max (mx, v); }
    }
    void timerCallback() override {}
public:
    /** El espectrograma se calcula en segundo plano cuando cambia lo que se ve. */
    void refreshSpectrogram()
    {
        if (! spectral || ! specDirty || audio == nullptr || busy) return;
        specDirty = false; busy = true;
        const int w = juce::jmax (64, getWidth()), h = juce::jmax (64, getHeight() - 16);
        juce::Component::SafePointer<RecordingView> safe (this);
        auto a = audio; const double rate = sr, a0 = t0, a1 = t1; const float mh = maxHz();
        launchBackground ([safe, a, rate, a0, a1, w, h, mh]
        {
            auto img = restore::spectrogram (*a, rate, w, h, a0, a1, mh);
            juce::MessageManager::callAsync ([safe, img] { if (safe != nullptr) { safe->specImage = img; safe->busy = false; safe->repaint(); } });
        }, 6);
    }
private:
    static constexpr int kBlock = 512;
    std::vector<std::pair<float, float>> peaks;
    juce::Image specImage;
    bool specDirty = true, busy = false;
    double downT = 0; float downHz = 0;
};

// ================================================================================== grabar desde la entrada
class RecordPanel : public juce::Component, private juce::Timer, private juce::Thread
{
public:
    std::function<void (const juce::File&)> onRecorded;

    explicit RecordPanel (AppContext& c) : juce::Thread ("TornaDJ grabar entrada"), ctx (c), tap (1 << 18)
    {
        input.onChange = [this] { attach(); };
        addAndMakeVisible (input);
        enable.setButtonText (T ("Activar las entradas de la tarjeta"));
        enable.onClick = [this] { if (ctx.enableInputs) ctx.enableInputs (2); fillInputs(); };
        addAndMakeVisible (enable);
        rec.setButtonText (T ("● Grabar"));
        setAccent (rec, colours::rec);
        rec.onClick = [this] { if (isThreadRunning()) stopRec(); else startRec(); };
        addAndMakeVisible (rec);
        fillInputs();
        setSize (620, 330);
        startTimerHz (30);
    }
    ~RecordPanel() override { stopRec(); ctx.engine.setInputTap (nullptr, 0, 1); }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        g.setColour (colours::text); g.setFont (uiFont (13.5f));
        g.drawFittedText (T ("Conecta la tornamesa (con su preamplificador de fono, o directo si luego eliges la curva RIAA en el taller) o el casete a la entrada de línea de tu tarjeta. Pon el disco y ajusta el volumen de la entrada para que los picos más fuertes lleguen a la zona amarilla, nunca a la roja: lo que se satura al grabar ya no tiene arreglo."),
                          16, 54, getWidth() - 32, 66, juce::Justification::topLeft, 5);
        const auto m = meterArea();
        for (int ch = 0; ch < 2; ++ch)
        {
            auto r = m.withHeight (16).translated (0, ch * 22);
            g.setColour (colours::well); g.fillRoundedRectangle (r.toFloat(), 3.0f);
            const float db = 20.0f * std::log10 (level[ch] + 1e-6f), u = juce::jlimit (0.0f, 1.0f, (db + 48.0f) / 48.0f);
            g.setColour (db > -1.0f ? colours::rec : db > -9.0f ? colours::hot : colours::loop);
            g.fillRoundedRectangle (r.withWidth ((int) (r.getWidth() * u)).toFloat(), 3.0f);
            const float hu = juce::jlimit (0.0f, 1.0f, (20.0f * std::log10 (hold[ch] + 1e-6f) + 48.0f) / 48.0f);
            g.setColour (colours::text); g.fillRect (r.getX() + (int) (r.getWidth() * hu) - 1, r.getY(), 2, r.getHeight());
        }
        g.setFont (uiFont (13.0f, true));
        g.setColour (clipped ? colours::rec : colours::dim);
        g.drawText (clipped ? T ("¡Saturó! Baja el volumen de la entrada y vuelve a grabar esa parte") : T ("−48 dB … 0 dB  (amarillo: bien · rojo: saturado)"), m.getX(), m.getY() + 46, m.getWidth(), 18, juce::Justification::centredLeft);
        g.setColour (colours::text);
        g.drawText (isThreadRunning() ? T ("Grabando: ") + timeText (written / juce::jmax (1.0, rate)) + T ("  ·  ") + file.getFileName() : status,
                    16, getHeight() - 70, getWidth() - 32, 20, juce::Justification::centredLeft);
    }

    void resized() override
    {
        input.setBounds (16, 14, 360, 28);
        enable.setBounds (386, 14, getWidth() - 402, 28);
        rec.setBounds (getWidth() - 166, getHeight() - 46, 150, 34);
    }

private:
    juce::Rectangle<int> meterArea() const { return { 16, 130, getWidth() - 32, 40 }; }

    void fillInputs()
    {
        input.clear (juce::dontSendNotification);
        pairs.clear();
        if (auto* dev = ctx.devices.getCurrentAudioDevice())
        {
            const auto names = dev->getInputChannelNames();
            const auto active = dev->getActiveInputChannels();
            juce::Array<int> idx;
            for (int i = 0; i < names.size(); ++i) if (active[i]) idx.add (i);
            int pos = 0;
            for (int i = 0; i + 1 < idx.size(); i += 2) { pairs.push_back ({ pos, pos + 1 }); input.addItem (names[idx[i]] + " + " + names[idx[i + 1]], (int) pairs.size()); pos += 2; }
            if (idx.size() % 2 == 1) { pairs.push_back ({ pos, pos }); input.addItem (names[idx[idx.size() - 1]] + T (" (mono)"), (int) pairs.size()); }
            rate = dev->getCurrentSampleRate();
        }
        enable.setVisible (pairs.empty());
        status = pairs.empty() ? T ("La tarjeta no tiene entradas activas: pulsa «Activar las entradas».")
                               : T ("Listo para grabar a ") + juce::String (rate / 1000.0, 1) + T (" kHz, 24 bits. Se guarda en ") + restoreFolder().getChildFile ("Grabaciones").getFullPathName();
        if (! pairs.empty()) input.setSelectedId (1, juce::sendNotificationSync);
        repaint();
    }

    void attach()
    {
        const int i = input.getSelectedId() - 1;
        if (i < 0 || i >= (int) pairs.size()) return;
        ctx.engine.setInputTap (&tap, pairs[(size_t) i].first, pairs[(size_t) i].second);
    }

    void startRec()
    {
        if (pairs.empty()) return;
        attach();
        const auto dir = restoreFolder().getChildFile ("Grabaciones");
        dir.createDirectory();
        file = dir.getChildFile (juce::Time::getCurrentTime().formatted (T ("Grabación %Y-%m-%d %H-%M-%S")) + ".wav");
        std::unique_ptr<juce::FileOutputStream> os (file.createOutputStream());
        juce::WavAudioFormat wav;
        if (os != nullptr) writer.reset (wav.createWriterFor (os.get(), rate, 2, 24, {}, 0));
        if (writer == nullptr) { status = T ("No se pudo crear el archivo de la grabación"); repaint(); return; }
        os.release();
        written = 0; clipped = false;
        startThread (juce::Thread::Priority::high);
        rec.setButtonText (T ("■ Parar"));
    }

    void stopRec()
    {
        if (! isThreadRunning()) return;
        stopThread (3000);
        writer.reset();
        rec.setButtonText (T ("● Grabar"));
        status = T ("Guardada: ") + file.getFileName() + " (" + timeText (written / juce::jmax (1.0, rate)) + ")";
        repaint();
        if (onRecorded && written > rate) onRecorded (file);
    }

    void run() override
    {
        std::vector<float> inter (8192 * 2);
        juce::AudioBuffer<float> b (2, 8192);
        while (! threadShouldExit())
        {
            const int got = tap.pull (inter.data(), 8192);
            if (got <= 0) { wait (15); continue; }
            float pk[2] { 0, 0 };
            for (int i = 0; i < got; ++i)
            {
                const float l = inter[(size_t) i * 2], r = inter[(size_t) i * 2 + 1];
                b.setSample (0, i, l); b.setSample (1, i, r);
                pk[0] = std::max (pk[0], std::abs (l)); pk[1] = std::max (pk[1], std::abs (r));
            }
            for (int ch = 0; ch < 2; ++ch) { float o = lastPeak[ch].load(); while (pk[ch] > o && ! lastPeak[ch].compare_exchange_weak (o, pk[ch])) {} }
            if (writer != nullptr) writer->writeFromAudioSampleBuffer (b, 0, got);
            written += got;
        }
    }

    void timerCallback() override
    {
        // medidor (lee la toma sin consumirla cuando no se graba)
        if (! isThreadRunning())
        {
            std::vector<float> inter (8192 * 2);
            const int got = tap.pull (inter.data(), 8192);
            meter (inter.data(), got);
        }
        else
            for (int ch = 0; ch < 2; ++ch)
            {
                const float v = lastPeak[ch].exchange (0);
                level[ch] = std::max (level[ch], v);
                if (v >= 0.999f) clipped = true;
            }
        for (int ch = 0; ch < 2; ++ch) { level[ch] *= 0.85f; hold[ch] = std::max (hold[ch] * 0.995f, level[ch]); }
        repaint();
    }
    void meter (const float* inter, int got)
    {
        for (int i = 0; i < got; ++i)
            for (int ch = 0; ch < 2; ++ch)
            {
                const float v = std::abs (inter[(size_t) i * 2 + (size_t) ch]);
                level[ch] = std::max (level[ch], v);
                if (v >= 0.999f) clipped = true;
            }
    }

    AppContext& ctx;
    AudioEngine::MasterTap tap;
    juce::ComboBox input;
    juce::TextButton enable, rec;
    std::vector<std::pair<int, int>> pairs;
    std::unique_ptr<juce::AudioFormatWriter> writer;
    juce::File file;
    double rate = 48000;
    std::atomic<juce::int64> written { 0 };
    std::atomic<float> lastPeak[2] {};
    float level[2] { 0, 0 }, hold[2] { 0, 0 };
    bool clipped = false;
    juce::String status;
};

// ================================================================================== panel de ajustes
class SettingsPanel : public juce::Component
{
public:
    std::function<void()> onChange;
    std::function<void()> onLearnNoise, onForgetNoise, onMarkRegion, onClearRegions, onAutoTune;

    SettingsPanel()
    {
        // ---- entrada
        header ("Entrada", "Cómo llegó el sonido a la computadora");
        combo (phonoMode, "Curva del disco", "Si conectaste la tornamesa directo (sin preamplificador de fono) el sonido es chillón y sin graves: elige «Grabado sin preamplificador». Para discos antiguos (78 RPM, LP de antes de 1955) grabados con un preamplificador normal, elige la tercera.",
               { "Ninguna (pasó por un preamplificador normal)", "Grabado sin preamplificador de fono (plano)", "Grabado con preamplificador RIAA, pero el disco es antiguo" }, false);
        {
            juce::StringArray cs; for (auto& c : restore::phonoCurves()) cs.add (juce::String::fromUTF8 (c.name));
            combo (phonoCurve, "Curva", "La curva con que se grabó el disco. Desde 1955 casi todos son RIAA; los de 78 RPM usaban otras según el sello.", cs, false);
        }
        combo (dolby, "Dolby del casete", "Si el casete se grabó con Dolby y se reprodujo sin él, suena chillón y con soplido. Esta decodificación es una aproximación (no es la de Dolby): pruébala escuchando.",
               { "Sin Dolby", "Dolby B (aproximado)", "Dolby C (aproximado)" }, false);
        slider (dolbyLevel, "Nivel Dolby de la grabación", "Si hay tono de calibración, su nivel en dBFS. Si no lo sabes, deja −15", -30, -3, 1, -15, " dBFS", true);
        toggle (azimuth, "Alinear los canales (cabezal torcido)", "Un cabezal mal alineado retrasa un canal: se pierden agudos y en mono suena hueco. TornaDJ lo mide y lo corrige.", false);
        combo (mono, "Estéreo o mono", "Los discos de antes de 1958 y muchos 78 son mono: usar un solo canal (el más limpio) o sumar los dos quita mucho ruido.",
               { "Estéreo (como está)", "Mono: sumar los dos canales", "Mono: el canal más limpio", "Mono automático (si los canales son iguales)" }, false);
        toggle (balance, "Igualar el volumen de los dos canales", "Para cápsulas o cabezales desparejos", true);
        toggle (dc, "Quitar el desvío de continua y los infrasonidos", "Recomendado siempre: no se oye y quita margen", true);
        // ---- reparación
        header ("Reparación", "Cada cosa con su control de cuánto quitar");
        toggle (declip, "Reconstruir picos saturados", "Si se saturó al grabar o en el disco: reconstruye la forma de los picos recortados. En recortes fuertes mejora poco.", false);
        slider (clipLevel, "Nivel del recorte", "0 = automático (el valor máximo de la grabación)", 0, 1, 0.01, 0, "", true);
        toggle (declick, "Quitar clics (rayones)", "Detecta cada clic y rellena ese trozo con lo que suena antes y después. Los golpes de batería no se tocan.", false);
        slider (clickSens, "Sensibilidad a los clics", "Más alto encuentra clics más pequeños. TornaDJ mide en cada grabación dónde empiezan los golpes de la propia música (púas, platillos) y nunca baja de ahí: la música no se toca.", 0, 100, 1, 50, " %", false);
        slider (clickMax, "Clic más largo", "Lo más largo se deja (podría ser música)", 0.5, 10, 0.5, 3, " ms", true);
        toggle (decrackle, "Quitar la fritura", "El crujido continuo de un vinilo gastado: miles de chasquidos diminutos", false);
        slider (crackle, "Cuánta fritura quitar", "Algunos prefieren dejar un poco: «así suena el vinilo»", 0, 100, 1, 40, " %", false);
        toggle (hum, "Quitar el zumbido eléctrico", "El «mmm» de 60 Hz (o 50 Hz) de una tierra mal puesta. Se resta solo el zumbido, siguiendo su frecuencia exacta.", false);
        combo (humBase, "Frecuencia de la red", "En Colombia y casi toda América es 60 Hz; en Europa, 50 Hz", { "Automática", "50 Hz", "60 Hz" }, true);
        slider (humHarmonics, "Armónicos", "Un zumbido con «zzz» tiene muchos armónicos", 1, 30, 1, 12, "", true);
        slider (humAmount, "Cuánto restar", "", 0, 100, 1, 100, " %", true);
        toggle (rumble, "Quitar el retumbe (motor, disco alabeado)", "Ruido grave por debajo de la música", false);
        slider (rumbleHz, "Por debajo de", "", 10, 60, 1, 22, " Hz", true);
        toggle (denoise, "Quitar el soplido y el ruido de fondo", "El «shhh» del casete o el ruido del vinilo. Mejor si le enseñas el ruido: elige un trozo sin música (el surco del principio, una pausa) y pulsa «Aprender el ruido».", false);
        slider (reduction, "Cuánto bajar el ruido", "Más de 15 dB puede dejar la música apagada o «bajo el agua»", 0, 30, 1, 12, " dB", false);
        slider (smoothing, "Suavidad", "Más suave = menos «pajaritos» metálicos, algo menos de reducción", 0, 100, 1, 60, " %", true);
        slider (sensitivity, "Sensibilidad al ruido", "+ trata más cosas como ruido; − respeta más la música", -10, 10, 0.5, 0, " dB", true);
        button (learn, "Aprender el ruido de la selección", "Elige arriba un trozo sin música y pulsa aquí", [this] { if (onLearnNoise) onLearnNoise(); }, false);
        button (forget, "Olvidar el ruido aprendido", "", [this] { if (onForgetNoise) onForgetNoise(); }, true);
        button (mark, "Borrar el ruido marcado (espectrograma)", "En el espectrograma, arrastra un rectángulo sobre una tos, un golpe o un chirrido y pulsa aquí", [this] { if (onMarkRegion) onMarkRegion(); }, false);
        button (clearMarks, "Quitar las marcas", "", [this] { if (onClearRegions) onClearRegions(); }, true);
        // ---- velocidad
        header ("Velocidad", "Discos a otras revoluciones y casetes acelerados o lentos");
        slider (speed, "Velocidad (cents)", "100 cents = un semitono. + más rápido y agudo, − más lento y grave", -600, 600, 1, 0, "", false);
        button (autotune, "Afinar solo (La 440)", "Mide la afinación de la música y la corrige: sirve para casetes y tornamesas que van un poco rápido o lento", [this] { if (onAutoTune) onAutoTune(); }, false);
        combo (rpm, "Revoluciones", "Si se grabó a la velocidad equivocada", { "—", "Se grabó a 33 y era de 45", "Se grabó a 45 y era de 33", "Se grabó a 78 y era de 80", "Se grabó a 80 y era de 78" }, false);
        toggle (wow, "Corregir el lloro y el trémolo", "La cinta que se estira o el plato que no gira parejo hacen que la música «flote». TornaDJ sigue la afinación de la música y lo corrige. Desactívalo en canciones con mucho vibrato en la voz.", false);
        slider (wowAmount, "Cuánto corregir", "", 0, 100, 1, 100, " %", true);
        // ---- final
        header ("Final", "El volumen y los picos de lo que se guarda");
        toggle (normalize, "Igualar el volumen", "", false);
        combo (target, "Volumen objetivo", "", [] { juce::StringArray a; for (auto& t : processed::targets()) a.add (juce::String::fromUTF8 (t.name)); return a; }(), false);
        toggle (limiter, "Limitador de pico real", "Ningún pico pasa del techo (sin distorsión)", true);
        toggle (genreEq, "Ecualizar con la curva de su género (si se sabe)", "Al guardar, si la canción tiene género, se le aplica su curva de «Sonido parejo»", false);
        rpm.onChange = [this]
        {
            const double ratio[] = { 1.0, 45.0 / (100.0 / 3.0), (100.0 / 3.0) / 45.0, 80.0 / 78.0, 78.0 / 80.0 };
            const int i = rpm.getSelectedId() - 1;
            if (i > 0) speed.setValue (std::round (1200.0 * std::log2 (ratio[i])), juce::sendNotificationSync);
        };
        setExpert (false);
    }

    void setExpert (bool e) { expert = e; for (auto& r : rows) if (r.headerIndex < 0) r.comp->setVisible (e || ! r.expertOnly); syncLabels(); layout(); }

    restore::Settings get() const
    {
        restore::Settings s = base;
        s.phonoMode = phonoMode.getSelectedId() - 1; s.phonoCurve = phonoCurve.getSelectedId() - 1;
        s.dolby = dolby.getSelectedId() - 1; s.dolbyLevelDb = (float) dolbyLevel.getValue();
        s.azimuth = azimuth.getToggleState(); s.mono = mono.getSelectedId() - 1; s.balance = balance.getToggleState(); s.dc = dc.getToggleState();
        s.declip = declip.getToggleState(); s.clipLevel = (float) clipLevel.getValue();
        s.declick = declick.getToggleState(); s.clickSens = (float) clickSens.getValue(); s.clickMaxMs = (float) clickMax.getValue();
        s.decrackle = decrackle.getToggleState(); s.crackle = (float) crackle.getValue();
        s.hum = hum.getToggleState(); s.humBase = humBase.getSelectedId() == 2 ? 50 : humBase.getSelectedId() == 3 ? 60 : 0;
        s.humHarmonics = (int) humHarmonics.getValue(); s.humAmount = (float) humAmount.getValue();
        s.rumble = rumble.getToggleState(); s.rumbleHz = (float) rumbleHz.getValue();
        s.denoise = denoise.getToggleState(); s.noiseReductionDb = (float) reduction.getValue(); s.noiseSmoothing = (float) smoothing.getValue();
        s.noiseSensitivity = (float) sensitivity.getValue();
        s.speedCents = (float) speed.getValue(); s.wowFlutter = wow.getToggleState(); s.wowAmount = (float) wowAmount.getValue();
        s.normalize = normalize.getToggleState();
        const int ti = juce::jlimit (0, (int) processed::targets().size() - 1, target.getSelectedId() - 1);
        s.targetLufs = processed::targets()[(size_t) ti].lufs;
        if (! processed::targets()[(size_t) ti].changeVolume) s.normalize = false;
        s.limiter = limiter.getToggleState();
        return s;
    }

    void set (const restore::Settings& s)
    {
        base = s;
        phonoMode.setSelectedId (s.phonoMode + 1, juce::dontSendNotification); phonoCurve.setSelectedId (s.phonoCurve + 1, juce::dontSendNotification);
        dolby.setSelectedId (s.dolby + 1, juce::dontSendNotification); dolbyLevel.setValue (s.dolbyLevelDb, juce::dontSendNotification);
        azimuth.setToggleState (s.azimuth, juce::dontSendNotification); mono.setSelectedId (s.mono + 1, juce::dontSendNotification);
        balance.setToggleState (s.balance, juce::dontSendNotification); dc.setToggleState (s.dc, juce::dontSendNotification);
        declip.setToggleState (s.declip, juce::dontSendNotification); clipLevel.setValue (s.clipLevel, juce::dontSendNotification);
        declick.setToggleState (s.declick, juce::dontSendNotification); clickSens.setValue (s.clickSens, juce::dontSendNotification); clickMax.setValue (s.clickMaxMs, juce::dontSendNotification);
        decrackle.setToggleState (s.decrackle, juce::dontSendNotification); crackle.setValue (s.crackle, juce::dontSendNotification);
        hum.setToggleState (s.hum, juce::dontSendNotification); humBase.setSelectedId (s.humBase == 50 ? 2 : s.humBase == 60 ? 3 : 1, juce::dontSendNotification);
        humHarmonics.setValue (s.humHarmonics, juce::dontSendNotification); humAmount.setValue (s.humAmount, juce::dontSendNotification);
        rumble.setToggleState (s.rumble, juce::dontSendNotification); rumbleHz.setValue (s.rumbleHz, juce::dontSendNotification);
        denoise.setToggleState (s.denoise, juce::dontSendNotification); reduction.setValue (s.noiseReductionDb, juce::dontSendNotification);
        smoothing.setValue (s.noiseSmoothing, juce::dontSendNotification); sensitivity.setValue (s.noiseSensitivity, juce::dontSendNotification);
        speed.setValue (s.speedCents, juce::dontSendNotification); rpm.setSelectedId (1, juce::dontSendNotification);
        wow.setToggleState (s.wowFlutter, juce::dontSendNotification); wowAmount.setValue (s.wowAmount, juce::dontSendNotification);
        normalize.setToggleState (s.normalize, juce::dontSendNotification);
        int ti = 0;
        for (int i = 0; i < (int) processed::targets().size(); ++i) if (std::abs (processed::targets()[(size_t) i].lufs - s.targetLufs) < 0.1f && processed::targets()[(size_t) i].changeVolume) ti = i;
        target.setSelectedId (ti + 1, juce::dontSendNotification);
        limiter.setToggleState (s.limiter, juce::dontSendNotification);
        noiseLearned = ! s.noiseProfile.empty();
        repaint();
    }

    bool genreCurve() const { return genreEq.getToggleState(); }
    void setNoiseProfile (std::vector<float> p, double rate) { base.noiseProfile = std::move (p); base.noiseProfileRate = rate; noiseLearned = ! base.noiseProfile.empty(); repaint(); }
    void addRegion (const restore::SpectralRegion& r) { base.regions.push_back (r); repaint(); }
    void clearRegions() { base.regions.clear(); repaint(); }
    const std::vector<restore::SpectralRegion>& regions() const { return base.regions; }
    void setSpeed (float cents) { speed.setValue (cents, juce::sendNotificationSync); }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        for (auto& h : headers)
        {
            g.setColour (colours::cue); g.setFont (uiFont (15.0f, true));
            g.drawText (h.title, 4, h.y, getWidth() - 8, 20, juce::Justification::centredLeft);
            g.setColour (colours::dim); g.setFont (uiFont (11.5f));
            g.drawText (h.sub, 4, h.y + 19, getWidth() - 8, 14, juce::Justification::centredLeft);
        }
        g.setColour (colours::dim); g.setFont (uiFont (11.5f));
        if (noiseLearned) g.drawText (T ("✓ Ruido aprendido de la grabación"), learn.getX(), learn.getBottom() + 1, learn.getWidth(), 14, juce::Justification::centredLeft);
        if (! base.regions.empty()) g.drawText (juce::String ((int) base.regions.size()) + T (" ruidos marcados para borrar"), mark.getX(), mark.getBottom() + 1, mark.getWidth(), 14, juce::Justification::centredLeft);
    }

    int layout()
    {
        int y = 4;
        const int w = juce::jmax (200, getWidth() - 8);
        size_t hi = 0;
        for (auto& r : rows)
        {
            if (r.headerIndex >= 0) { headers[(size_t) r.headerIndex].y = y; y += 40; ++hi; continue; }
            if (! r.comp->isVisible()) continue;
            if (r.label != nullptr) { r.label->setBounds (4, y, w, 18); r.label->setVisible (true); y += 18; }
            r.comp->setBounds (4, y, w, r.height);
            y += r.height + (r.comp == &learn || r.comp == &mark ? 18 : 6);
        }
        juce::ignoreUnused (hi);
        setSize (getWidth(), y + 10);
        return y + 10;
    }
    void resized() override { if (! inLayout) { inLayout = true; layout(); inLayout = false; } }

private:
    struct Row { juce::Component* comp = nullptr; juce::Label* label = nullptr; int height = 26; bool expertOnly = false; int headerIndex = -1; };
    struct Header { juce::String title, sub; int y = 0; };
    void header (const char* t, const char* sub) { headers.push_back ({ T (t), T (sub), 0 }); Row r; r.headerIndex = (int) headers.size() - 1; r.comp = this; rows.push_back (r); }
    juce::Label* makeLabel (const char* text, const char* tip, bool expertOnly)
    {
        labels.push_back (std::make_unique<juce::Label>());
        auto* l = labels.back().get();
        l->setText (T (text), juce::dontSendNotification); l->setTooltip (T (tip));
        l->setColour (juce::Label::textColourId, colours::text);
        l->setFont (uiFont (13.0f));
        addAndMakeVisible (l);
        juce::ignoreUnused (expertOnly);
        return l;
    }
    void toggle (juce::ToggleButton& b, const char* text, const char* tip, bool expertOnly)
    {
        b.setButtonText (T (text)); b.setTooltip (T (tip));
        b.onClick = [this] { if (onChange) onChange(); };
        addAndMakeVisible (b);
        rows.push_back ({ &b, nullptr, 24, expertOnly, -1 });
    }
    void slider (juce::Slider& s, const char* text, const char* tip, double lo, double hi, double step, double v, const char* suffix, bool expertOnly)
    {
        s.setSliderStyle (juce::Slider::LinearHorizontal);
        s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 70, 20);
        s.setRange (lo, hi, step); s.setValue (v, juce::dontSendNotification);
        s.setTextValueSuffix (T (suffix)); s.setTooltip (T (tip));
        s.onDragEnd = [this] { if (onChange) onChange(); };
        addAndMakeVisible (s);
        auto* l = makeLabel (text, tip, expertOnly);
        rows.push_back ({ &s, l, 24, expertOnly, -1 });
        labelOf[&s] = l;
    }
    void combo (juce::ComboBox& c, const char* text, const char* tip, const juce::StringArray& items, bool expertOnly)
    {
        for (int i = 0; i < items.size(); ++i) c.addItem (items[i], i + 1);
        c.setSelectedId (1, juce::dontSendNotification);
        c.setTooltip (T (tip));
        c.onChange = [this] { if (onChange) onChange(); };
        addAndMakeVisible (c);
        auto* l = makeLabel (text, tip, expertOnly);
        rows.push_back ({ &c, l, 26, expertOnly, -1 });
        labelOf[&c] = l;
    }
    void combo (juce::ComboBox& c, const char* text, const char* tip, std::initializer_list<const char*> items, bool expertOnly)
    {
        juce::StringArray a; for (auto* i : items) a.add (juce::String::fromUTF8 (i));
        combo (c, text, tip, a, expertOnly);
    }
    void button (juce::TextButton& b, const char* text, const char* tip, std::function<void()> fn, bool expertOnly)
    {
        b.setButtonText (T (text)); b.setTooltip (T (tip)); b.onClick = std::move (fn);
        addAndMakeVisible (b);
        rows.push_back ({ &b, nullptr, 26, expertOnly, -1 });
    }

public:
    // los labels siguen la visibilidad de su control
    void visibilityChanged() override {}
    void syncLabels() { for (auto& [c, l] : labelOf) l->setVisible (c->isVisible()); }

private:
    restore::Settings base;
    bool expert = false, noiseLearned = false, inLayout = false;
    std::vector<Row> rows;
    std::vector<Header> headers;
    std::vector<std::unique_ptr<juce::Label>> labels;
    std::map<juce::Component*, juce::Label*> labelOf;
    juce::ComboBox phonoMode, phonoCurve, dolby, mono, humBase, rpm, target;
    juce::Slider dolbyLevel, clipLevel, clickSens, clickMax, crackle, humHarmonics, humAmount, rumbleHz, reduction, smoothing, sensitivity, speed, wowAmount;
    juce::ToggleButton azimuth, balance, dc, declip, declick, decrackle, hum, rumble, denoise, wow, normalize, limiter, genreEq;
    juce::TextButton learn, forget, mark, clearMarks, autotune;
};

/** Una canción de la cara (después de partir). */
struct Track
{
    double t0 = 0, t1 = 0;
    bool include = true;
    juce::String title, artist, album, year, genre;
};
} // namespace

// ===================================================================================================== ventana
class RestoreWindow::Content : public juce::Component, private juce::ListBoxModel, private juce::Timer
{
public:
    explicit Content (AppContext& c) : ctx (c), player (c)
    {
        auto tb = [this] (juce::TextButton& b, const char* t, const char* tip, std::function<void()> fn)
        { b.setButtonText (T (t)); b.setTooltip (T (tip)); b.onClick = std::move (fn); addAndMakeVisible (b); };
        tb (libBtn, "1 · De mi biblioteca…", "Elige una canción de tu biblioteca escribiendo parte del título o del artista", [this]
        {
            juce::Component::SafePointer<Content> safe (this);
            pickLibrarySong (ctx, libBtn, [safe] (const juce::String& p) { if (safe != nullptr) safe->openFile (juce::File (p)); });
        });
        tb (openBtn, "1 · Abrir archivo…", "Un archivo con la cara de un disco o un casete (WAV, FLAC, MP3…), o un MP3 viejo que quieras limpiar", [this] { chooseFile(); });
        tb (recBtn, "● Grabar desde la entrada…", "Graba el disco o el casete directamente desde la entrada de tu tarjeta de sonido", [this] { showRecorder(); });
        tb (myBtn, "Mis ajustes ▾", "Guarda tus ajustes con nombre («Mis vinilos de salsa»), ábrelos, compártelos", [this] { presetsMenu(); });
        tb (queueBtn, "Cola nocturna…", "Deja muchas grabaciones en cola: se restauran solas (de noche, por ejemplo) y al otro día está todo listo con su informe", [this] { showQueue(); });
        tb (zoomBtn, "Ver todo", "Ver la grabación completa (la rueda del ratón acerca y aleja; con Mayús se desplaza)", [this] { view.zoomAll(); });
        tb (selAllBtn, "Seleccionar todo", "Selecciona toda la grabación (Ctrl+A). La restauración se aplica siempre a toda la canción: la selección es para escuchar, aprender el ruido o medir la velocidad", [this] { view.selectAll(); });
        tb (selNoneBtn, "Quitar la selección", "Quita la selección (Esc)", [this] { view.clearSelection(); });
        for (auto* ed : { &selFrom, &selTo })
        {
            ed->setJustification (juce::Justification::centred);
            ed->setTooltip (T ("Escribe minutos:segundos (por ejemplo 1:23.5) y pulsa Intro"));
            ed->onReturnKey = [this] { selectionFromEditors(); };
            ed->onFocusLost = [this] { selectionFromEditors(); };
            addAndMakeVisible (*ed);
        }
        selFrom.setTextToShowWhenEmpty (T ("desde"), colours::dim);
        selTo.setTextToShowWhenEmpty (T ("hasta"), colours::dim);
        preset.addItem (T ("2 · Elige el soporte (vinilo, casete…)"), 1);
        const auto presets = restore::builtInPresets();
        for (int i = 0; i < (int) presets.size(); ++i) preset.addItem (presets[(size_t) i].name, i + 2);
        preset.setSelectedId (1, juce::dontSendNotification);
        preset.setTooltip (T ("Ajustes de partida para cada soporte. Después puedes cambiar lo que quieras."));
        preset.onChange = [this]
        {
            const int i = preset.getSelectedId() - 2;
            const auto ps = restore::builtInPresets();
            if (i >= 0 && i < (int) ps.size()) { auto s = ps[(size_t) i].settings; s.noiseProfile = panel.get().noiseProfile; s.noiseProfileRate = panel.get().noiseProfileRate; panel.set (s); changed(); }
        };
        addAndMakeVisible (preset);
        expert.setButtonText (T ("Modo experto"));
        expert.setTooltip (T ("Muestra todos los ajustes técnicos. En el modo simple, un control por problema."));
        expert.onClick = [this] { panel.setExpert (expert.getToggleState()); panel.syncLabels(); panel.layout(); };
        addAndMakeVisible (expert);
        viewMode.addItem (T ("Forma de onda"), 1); viewMode.addItem (T ("Espectrograma"), 2);
        viewMode.setSelectedId (1, juce::dontSendNotification);
        viewMode.onChange = [this] { view.spectral = viewMode.getSelectedId() == 2; view.repaint(); };
        addAndMakeVisible (viewMode);
        addAndMakeVisible (view);
        view.onSelection = [this] { selectionChanged(); };
        view.onSeek = [this] (double) {};
        panel.onChange = [this] { changed(); };
        panel.onLearnNoise = [this] { learnNoise(); };
        panel.onForgetNoise = [this] { panel.setNoiseProfile ({}, 0); changed(); };
        panel.onMarkRegion = [this] { markRegion(); };
        panel.onClearRegions = [this] { panel.clearRegions(); view.regions.clear(); view.repaint(); changed(); };
        panel.onAutoTune = [this] { autoTune(); };
        viewport.setViewedComponent (&panel, false);
        viewport.setScrollBarsShown (true, false);
        addAndMakeVisible (viewport);
        addAndMakeVisible (player);
        tb (previewBtn, "3 · Escuchar el cambio", "Restaura el trozo elegido (o 30 s desde donde hiciste clic) para compararlo: A original, B restaurado, C lo que se quitó", [this] { preview(); });
        setAccent (previewBtn, colours::loop);
        tb (splitBtn, "Partir en canciones", "Busca los silencios entre canciones. Luego puedes ajustar los cortes", [this] { split(); });
        tb (cutBtn, "Cortar aquí", "Parte la canción en el punto donde hiciste clic", [this] { cutHere(); });
        tb (joinBtn, "Unir con la siguiente", "Une la canción elegida con la siguiente", [this] { joinNext(); });
        tb (identifyBtn, "Identificar por internet", "Busca el título y el artista de cada canción por cómo suena (AcoustID)", [this] { identifyTracks(); });
        tb (saveBtn, "4 · Guardar canciones…", "Restaura cada canción y la guarda en tu biblioteca (FLAC o MP3), con sus datos y un informe", [this] { save(); });
        setAccent (saveBtn, colours::cue);
        tb (reportBtn, "Informe", "Qué se reparó en la última escucha", [this] { showReport(); });
        tracksList.setRowHeight (24);
        tracksList.setColour (juce::ListBox::backgroundColourId, colours::well);
        addAndMakeVisible (tracksList);
        panel.set (restore::Settings());
        status = T ("Empieza aquí: 1 · abre una grabación (o elige una de tu biblioteca) · 2 · elige el soporte · 3 · escucha el cambio · 4 · guarda.");
        player.setPlaceholder (T ("Pulsa «3 · Escuchar el cambio» para comparar el original con el restaurado"));
        setSize (1280, 860);
        startTimerHz (4);
    }

    ~Content() override { player.clear(); }
    void stopPlayback() { player.stop(); }

    void openFile (const juce::File& f)
    {
        if (! f.existsAsFile()) return;
        status = T ("Abriendo ") + f.getFileName() + T ("…");
        busy = true; repaint();
        source = f;
        juce::Component::SafePointer<Content> safe (this);
        launchBackground ([safe, f]
        {
            juce::AudioFormatManager fm; fm.registerBasicFormats();
            auto b = std::make_shared<Buffer>();
            double sr = 0; juce::String err;
            const bool ok = analyzer::decodeFile (fm, f, *b, sr, err);
            if (ok && b->getNumChannels() == 1) { Buffer s (2, b->getNumSamples()); s.copyFrom (0, 0, *b, 0, 0, b->getNumSamples()); s.copyFrom (1, 0, *b, 0, 0, b->getNumSamples()); *b = std::move (s); }
            // análisis de toda la grabación: el ruido de fondo (de los silencios) y la red eléctrica
            std::vector<float> noise;
            int humBase = 0;
            double clicksPerMin = -1;
            if (ok)
            {
                noise = restore::estimateNoise (*b, sr);
                const int len = juce::jmin (b->getNumSamples(), (int) (60 * sr));
                Buffer probe (2, len);
                for (int c = 0; c < 2; ++c) probe.copyFrom (c, 0, *b, c, (b->getNumSamples() - len) / 2, len);
                int used = 0;
                const float hz = restore::removeHum (probe, sr, 0, 8, 100, used);
                humBase = hz > 55 ? 60 : hz > 45 ? 50 : 0;
                // clics por minuto (el mismo detector que «Revisar la salud»), en el mismo minuto del centro
                Buffer probe2 (2, len);
                for (int c = 0; c < 2; ++c) probe2.copyFrom (c, 0, *b, c, (b->getNumSamples() - len) / 2, len);
                clicksPerMin = (double) restore::findClicks (probe2, sr, 40.0f, 3.0f, false).size() / juce::jmax (0.05, len / sr / 60.0);
            }
            juce::MessageManager::callAsync ([safe, b, sr, ok, err, noise, humBase, f, clicksPerMin]
            {
                if (safe == nullptr) return;
                safe->busy = false;
                if (! ok) { safe->status = T ("No se pudo abrir: ") + err; safe->repaint(); return; }
                safe->original = b; safe->rate = sr;
                safe->autoNoise = noise; safe->detectedHum = humBase;
                safe->view.setAudio (b, sr);
                safe->tracks.clear(); safe->tracksList.updateContent();
                safe->status = f.getFileName() + T (" · ") + timeText (b->getNumSamples() / sr) + T (" · ") + juce::String (sr / 1000.0, 1) + T (" kHz")
                               + (humBase > 0 ? T (" · se oye zumbido de ") + juce::String (humBase) + T (" Hz (actívalo en Reparación)") : juce::String())
                               + (clicksPerMin < 0 ? juce::String()
                                  : clicksPerMin < 20.0 ? T (" · sin clics que quitar (") + juce::String (clicksPerMin, 0) + T ("/min)")
                                                        : T (" · ") + juce::String (clicksPerMin, 0) + T (" clics por minuto"));
                safe->player.clear();
                safe->repaint();
                safe->demoRun();
            });
        }, 6);
    }

    /** Prueba automática (TORNADJ_DEMO_RESTORE=carpeta): vinilo gastado + zumbido + soplido, escucha 30 s, parte
        en canciones y guarda en esa carpeta. */
    void demoRun()
    {
        const auto out = juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_RESTORE", {});
        if (out.isEmpty()) return;
        preset.setSelectedId (3, juce::sendNotificationSync);   // vinilo gastado
        auto s = panel.get(); s.hum = true; s.denoise = true; panel.set (s);
        viewMode.setSelectedId (2, juce::sendNotificationSync);
        view.playhead = 0;
        preview();
        split();
        juce::Component::SafePointer<Content> safe (this);
        juce::Timer::callAfterDelay (6000, [safe, out]
        {
            if (safe == nullptr) return;
            std::vector<Track> list (safe->tracks.begin(), safe->tracks.end());
            safe->runSave (list, juce::File (out), ".flac");
        });
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (10);
        auto top = r.removeFromTop (30);
        libBtn.setBounds (top.removeFromLeft (170)); top.removeFromLeft (6);
        openBtn.setBounds (top.removeFromLeft (150)); top.removeFromLeft (6);
        recBtn.setBounds (top.removeFromLeft (175)); top.removeFromLeft (12);
        preset.setBounds (top.removeFromLeft (245)); top.removeFromLeft (6);
        myBtn.setBounds (top.removeFromLeft (120)); top.removeFromLeft (6);
        expert.setBounds (top.removeFromLeft (120));
        queueBtn.setBounds (top.removeFromRight (140)); top.removeFromRight (6);
        reportBtn.setBounds (top.removeFromRight (90));
        r.removeFromTop (8);
        auto right = r.removeFromRight (360);
        viewport.setBounds (right);
        panel.setSize (right.getWidth() - viewport.getScrollBarThickness() - 2, panel.getHeight());
        panel.syncLabels(); panel.layout();
        r.removeFromRight (10);
        auto bottom = r.removeFromBottom (300);
        auto vtop = r.removeFromTop (28);
        viewMode.setBounds (vtop.removeFromLeft (160)); vtop.removeFromLeft (6);
        zoomBtn.setBounds (vtop.removeFromLeft (90));
        statusArea = vtop.withTrimmedLeft (10);
        r.removeFromTop (6);
        auto srow = r.removeFromBottom (26);
        r.removeFromBottom (4);
        view.setBounds (r);
        selAllBtn.setBounds (srow.removeFromLeft (130)); srow.removeFromLeft (6);
        selNoneBtn.setBounds (srow.removeFromLeft (140)); srow.removeFromLeft (12);
        selFromLabel = srow.removeFromLeft (64);
        selFrom.setBounds (srow.removeFromLeft (80)); srow.removeFromLeft (6);
        selToLabel = srow.removeFromLeft (46);
        selTo.setBounds (srow.removeFromLeft (80)); srow.removeFromLeft (10);
        selInfoArea = srow;
        bottom.removeFromTop (8);
        auto row = bottom.removeFromTop (30);
        previewBtn.setBounds (row.removeFromLeft (170)); row.removeFromLeft (8);
        progressArea = row;
        bottom.removeFromTop (6);
        player.setBounds (bottom.removeFromTop (130));
        bottom.removeFromTop (8);
        auto trow = bottom.removeFromTop (28);
        for (auto* b : { &splitBtn, &cutBtn, &joinBtn, &identifyBtn }) { b->setBounds (trow.removeFromLeft (b == &identifyBtn ? 170 : 150)); trow.removeFromLeft (6); }
        saveBtn.setBounds (trow.removeFromRight (180));
        bottom.removeFromTop (6);
        tracksList.setBounds (bottom);
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        g.setColour (colours::text); g.setFont (uiFont (13.0f));
        g.drawFittedText (status, statusArea, juce::Justification::centredLeft, 2);
        g.setFont (uiFont (12.5f)); g.setColour (colours::dim);
        g.drawText (T ("Selección:"), selFromLabel, juce::Justification::centredLeft);
        g.drawText (T ("hasta"), selToLabel, juce::Justification::centred);
        const bool hasSel = view.sel1 > view.sel0;
        g.drawFittedText (hasSel ? T ("Dura ") + selTime (view.sel1 - view.sel0) + T ("  ·  Mayús + clic la alarga o acorta  ·  la restauración se aplica a toda la canción")
                                 : T ("Arrastra sobre la onda para elegir un trozo · clic = ir a ese punto · la restauración se aplica a toda la canción"),
                          selInfoArea, juce::Justification::centredLeft, 1, 0.85f);
        if (progress >= 0)
        {
            g.setColour (colours::well); g.fillRoundedRectangle (progressArea.toFloat(), 4.0f);
            g.setColour (colours::loop.withAlpha (0.6f));
            g.fillRoundedRectangle (progressArea.withWidth ((int) (progressArea.getWidth() * progress)).toFloat(), 4.0f);
            g.setColour (colours::text);
            g.drawText (progressText, progressArea.reduced (8, 0), juce::Justification::centredLeft);
        }
        else
        {
            g.setColour (colours::dim);
            g.drawFittedText (previewInfo.isNotEmpty() ? previewInfo : T ("Ajusta a la derecha y pulsa «Escuchar el cambio». Arrastra sobre la grabación para elegir el trozo (el coro, una parte con mucho ruido)."),
                              progressArea.reduced (6, 0), juce::Justification::centredLeft, 2);
        }
    }

    bool keyPressed (const juce::KeyPress& k) override
    {
        if (selFrom.hasKeyboardFocus (false) || selTo.hasKeyboardFocus (false)) return false;
        if (k == juce::KeyPress ('a', juce::ModifierKeys::commandModifier, 0)) { view.selectAll(); return true; }
        if (k == juce::KeyPress::escapeKey && view.sel1 > view.sel0) { view.clearSelection(); return true; }
        return player.keyPressed (k);
    }

private:
    static juce::String selTime (double s)
    {
        s = juce::jmax (0.0, s);
        const int m = (int) (s / 60.0);
        const double rest = s - m * 60.0;
        return juce::String (m) + ":" + juce::String (rest, 1).paddedLeft ('0', 4);
    }
    static double parseSelTime (const juce::String& t)
    {
        const auto x = t.trim().replaceCharacter (',', '.');
        if (x.isEmpty()) return -1;
        if (x.containsChar (':')) return x.upToFirstOccurrenceOf (":", false, false).getIntValue() * 60.0 + x.fromFirstOccurrenceOf (":", false, false).getDoubleValue();
        return x.getDoubleValue();
    }
    void selectionFromEditors()
    {
        const double a = parseSelTime (selFrom.getText()), b = parseSelTime (selTo.getText());
        if (a >= 0 && b > a) view.select (a, b);
        else selectionChanged();   // vuelve a mostrar lo que hay
    }
    void showSelectionInEditors()
    {
        const bool hasSel = view.sel1 > view.sel0;
        if (! selFrom.hasKeyboardFocus (false)) selFrom.setText (hasSel ? selTime (view.sel0) : juce::String(), false);
        if (! selTo.hasKeyboardFocus (false)) selTo.setText (hasSel ? selTime (view.sel1) : juce::String(), false);
    }
    // ---------------------------------------------------------------------------------- ajustes
    void changed() { previewDirty = true; repaint(); }

    restore::Settings settingsForRun() const
    {
        auto s = panel.get();
        if (s.noiseProfile.empty() && ! autoNoise.empty()) { s.noiseProfile = autoNoise; s.noiseProfileRate = rate; }   // el ruido de toda la grabación
        if (s.humBase == 0 && detectedHum > 0) s.humBase = detectedHum;
        return s;
    }

    void timerCallback() override
    {
        view.refreshSpectrogram();
        showSelectionInEditors();   // también tras abrir otra grabación (la selección se borra)
        if (view.playhead >= 0 && player.hasAudio() && previewStart >= 0) { view.playhead = previewStart + player.position(); view.repaint(); }
    }

    void selectionChanged()
    {
        showSelectionInEditors();
        if (view.sel1 > view.sel0 && player.hasAudio() && previewStart >= 0 && view.sel0 >= previewStart && view.sel1 <= previewStart + previewLen)
            player.setLoop (view.sel0 - previewStart, view.sel1 - previewStart);
        repaint();
    }

    void learnNoise()
    {
        if (original == nullptr || view.sel1 - view.sel0 < 0.3) { ctx.notify (T ("Elige arriba un trozo sin música de al menos medio segundo (el surco del principio o una pausa)")); return; }
        panel.setNoiseProfile (restore::learnNoise (*original, rate, (int) (view.sel0 * rate), (int) (view.sel1 * rate)), rate);
        ctx.notify (T ("Ruido aprendido de ") + juce::String (view.sel1 - view.sel0, 1) + T (" s. Actívalo en «Quitar el soplido y el ruido de fondo»"));
        changed();
    }

    void markRegion()
    {
        if (! view.spectral || view.sel1 <= view.sel0 || view.f1 <= view.f0) { ctx.notify (T ("Cambia la vista a «Espectrograma» y arrastra un rectángulo sobre el ruido que quieres borrar")); return; }
        restore::SpectralRegion r { view.sel0, view.sel1, view.f0, view.f1 };
        panel.addRegion (r);
        view.regions = panel.regions();
        view.sel0 = view.sel1 = -1;
        view.repaint();
        changed();
    }

    void autoTune()
    {
        if (original == nullptr) return;
        const double t0 = view.sel1 > view.sel0 ? view.sel0 : 0.0;
        const double len = view.sel1 > view.sel0 ? view.sel1 - view.sel0 : juce::jmin (90.0, original->getNumSamples() / rate);
        Buffer part (2, juce::jmax (1, (int) (len * rate)));
        for (int c = 0; c < 2; ++c) part.copyFrom (c, 0, *original, c, (int) (t0 * rate), part.getNumSamples());
        const float cents = restore::estimateTuningCents (part, rate);
        panel.setSpeed (-std::round (cents));
        ctx.notify (T ("La grabación está ") + juce::String (std::abs (cents), 0) + (cents > 0 ? T (" cents alta (rápida)") : T (" cents baja (lenta)"))
                    + T (". Corregido. Si la canción no estaba afinada a La 440 (algunas antiguas), escucha y ajusta a mano."));
        changed();
    }

    // ---------------------------------------------------------------------------------- escuchar
    void preview()
    {
        if (original == nullptr || running) return;
        const double dur = original->getNumSamples() / rate;
        double t0 = view.sel1 - view.sel0 > 2.0 ? view.sel0 : juce::jmax (0.0, view.playhead >= 0 ? view.playhead : 0.0);
        double len = view.sel1 - view.sel0 > 2.0 ? view.sel1 - view.sel0 : 30.0;
        len = juce::jmin (len, 300.0);   // hasta 5 minutos de una vez
        t0 = juce::jlimit (0.0, juce::jmax (0.0, dur - 1.0), t0);
        len = juce::jmin (len, dur - t0);
        const double margin = 2.0;       // contexto antes y después (para clics y ruido en los bordes)
        const double a0 = juce::jmax (0.0, t0 - margin), a1 = juce::jmin (dur, t0 + len + margin);
        auto part = std::make_shared<Buffer> (2, (int) ((a1 - a0) * rate));
        for (int c = 0; c < 2; ++c) part->copyFrom (c, 0, *original, c, (int) (a0 * rate), part->getNumSamples());
        const auto s = settingsForRun();
        // las zonas espectrales están en el tiempo de toda la grabación: se pasan al del trozo
        auto sp = s;
        sp.regions.clear();
        for (const auto& r : s.regions) if (r.t1 > a0 && r.t0 < a1) sp.regions.push_back ({ r.t0 - a0, r.t1 - a0, r.f0, r.f1 });
        running = true; progress = 0; progressText = T ("Restaurando el trozo…");
        repaint();
        juce::Component::SafePointer<Content> safe (this);
        const double sr = rate;
        auto stop = cancelFlag = std::make_shared<std::atomic<bool>> (false);
        launchBackground ([safe, part, sp, sr, a0, t0, len, stop]
        {
            Buffer out; out.makeCopyOf (*part);
            Buffer removed;
            restore::Report rep;
            const bool ok = restore::process (out, sr, sp, rep, &removed,
                [safe] (float f, const juce::String& what) { juce::MessageManager::callAsync ([safe, f, what] { if (safe != nullptr) { safe->progress = f; safe->progressText = what; safe->repaint (safe->progressArea); } }); },
                [stop] { return stop->load(); });
            // recortar los márgenes (en B, proporcional por si cambió la velocidad)
            const double pre = t0 - a0;
            auto trim = [sr] (const Buffer& b, double from, double length)
            {
                Buffer r (2, juce::jmax (1, (int) (length * sr)));
                r.clear();
                const int s0 = juce::jlimit (0, b.getNumSamples(), (int) (from * sr));
                const int m = juce::jmin (r.getNumSamples(), b.getNumSamples() - s0);
                for (int c = 0; c < 2; ++c) if (m > 0) r.copyFrom (c, 0, b, c, s0, m);
                return r;
            };
            const double scale = part->getNumSamples() > 0 ? (double) out.getNumSamples() / part->getNumSamples() : 1.0;
            Buffer A = trim (*part, pre, len), B = trim (out, pre * scale, len * scale), C = trim (removed, pre, len);
            const auto lufs = ABPlayer::measureLufs (A, sr, B, sr, C, sr);   // aquí, no en la ventana
            juce::MessageManager::callAsync ([safe, ok, rep, A = std::move (A), B = std::move (B), C = std::move (C), sr, t0, len, lufs] () mutable
            {
                if (safe == nullptr) return;
                safe->running = false; safe->progress = -1;
                if (! ok) { safe->repaint(); return; }
                safe->lastReport = rep;
                safe->previewStart = t0; safe->previewLen = len;
                safe->previewDirty = false;
                safe->player.setAudio (std::move (A), sr, std::move (B), sr, std::move (C), sr, T ("A · Original"), T ("B · Restaurado"), T ("C · Lo que se quitó"), &lufs);
                safe->previewInfo = T ("Escuchando ") + timeText (t0) + T ("–") + timeText (t0 + len) + T ("  ·  ") + rep.text().replace ("\n", T ("  ·  "));
                safe->view.playhead = t0;
                safe->repaint();
            });
        }, 4);
    }

    void showReport()
    {
        auto txt = lastReport.text();
        if (txt.isEmpty()) txt = T ("Aún no has escuchado ningún cambio.");
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, T ("Informe de la restauración"), txt);
    }

    // ---------------------------------------------------------------------------------- canciones
    int getNumRows() override { return (int) tracks.size(); }
    void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool sel) override
    {
        if (row < 0 || row >= (int) tracks.size()) return;
        const auto& t = tracks[(size_t) row];
        if (sel) { g.setColour (colours::deckA.withAlpha (0.25f)); g.fillRect (0, 0, w, h); }
        g.setColour (t.include ? colours::loop : colours::dim);
        g.drawRect (6, 5, 14, 14, 1);
        if (t.include) g.fillRect (9, 8, 8, 8);
        g.setColour (colours::text); g.setFont (uiFont (13.0f));
        g.drawText (juce::String (row + 1).paddedLeft ('0', 2) + "   " + timeText (t.t0) + " – " + timeText (t.t1) + "   ("
                    + timeText (t.t1 - t.t0) + ")   " + (t.artist.isNotEmpty() ? t.artist + T (" — ") : juce::String()) + (t.title.isNotEmpty() ? t.title : T ("(sin título: doble clic para ponerlo)")),
                    28, 0, w - 34, h, juce::Justification::centredLeft);
    }
    void listBoxItemClicked (int row, const juce::MouseEvent& e) override
    {
        if (row < 0 || row >= (int) tracks.size()) return;
        if (e.x < 24) { tracks[(size_t) row].include = ! tracks[(size_t) row].include; tracksList.repaintRow (row); }
        view.playhead = tracks[(size_t) row].t0; view.repaint();
    }
    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override { editTrack (row); }

    void syncViewTracks()
    {
        view.tracks.clear();
        for (auto& t : tracks) view.tracks.push_back ({ t.t0, t.t1 });
        view.repaint(); tracksList.updateContent(); tracksList.repaint();
    }

    void split()
    {
        if (original == nullptr) return;
        const auto found = restore::findTracks (*original, rate);
        tracks.clear();
        for (auto& [a, b] : found) { Track t; t.t0 = a; t.t1 = b; tracks.push_back (t); }
        syncViewTracks();
        ctx.notify (juce::String ((int) tracks.size()) + T (" canciones encontradas. Revisa los cortes: clic en la grabación y «Cortar aquí», o elige una y «Unir con la siguiente»"));
    }

    void cutHere()
    {
        const double t = view.playhead;
        if (original == nullptr || t <= 0) return;
        if (tracks.empty()) { Track a; a.t0 = 0; a.t1 = original->getNumSamples() / rate; tracks.push_back (a); }
        for (size_t i = 0; i < tracks.size(); ++i)
            if (t > tracks[i].t0 + 1 && t < tracks[i].t1 - 1)
            {
                Track b = tracks[i]; b.t0 = t; b.title.clear();
                tracks[i].t1 = t;
                tracks.insert (tracks.begin() + (long) i + 1, b);
                break;
            }
        syncViewTracks();
    }

    void joinNext()
    {
        const int i = tracksList.getSelectedRow();
        if (i < 0 || i + 1 >= (int) tracks.size()) return;
        tracks[(size_t) i].t1 = tracks[(size_t) i + 1].t1;
        tracks.erase (tracks.begin() + i + 1);
        syncViewTracks();
    }

    void editTrack (int row)
    {
        if (row < 0 || row >= (int) tracks.size()) return;
        auto* w = new juce::AlertWindow (T ("Datos de la canción ") + juce::String (row + 1), {}, juce::MessageBoxIconType::NoIcon);
        const auto& t = tracks[(size_t) row];
        w->addTextEditor ("title", t.title, T ("Título"));
        w->addTextEditor ("artist", t.artist, T ("Artista"));
        w->addTextEditor ("album", t.album, T ("Álbum"));
        w->addTextEditor ("year", t.year, T ("Año"));
        w->addTextEditor ("genre", t.genre, T ("Género"));
        w->addButton (T ("Guardar"), 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton (T ("Para todas: artista, álbum, año y género"), 2);
        w->addButton (T ("Cancelar"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
        juce::Component::SafePointer<Content> safe (this);
        w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w, row] (int r)
        {
            if (safe == nullptr || r == 0 || row >= (int) safe->tracks.size()) return;
            auto& t = safe->tracks[(size_t) row];
            t.title = w->getTextEditorContents ("title").trim(); t.artist = w->getTextEditorContents ("artist").trim();
            t.album = w->getTextEditorContents ("album").trim(); t.year = w->getTextEditorContents ("year").trim(); t.genre = w->getTextEditorContents ("genre").trim();
            if (r == 2) for (auto& o : safe->tracks) { o.artist = t.artist; o.album = t.album; o.year = t.year; o.genre = t.genre; }
            safe->tracksList.repaint();
        }), true);
    }

    void identifyTracks()
    {
        if (original == nullptr) return;
        if (tracks.empty()) split();
        const auto key = ctx.props.getUserSettings()->getValue ("acoustidKey");
        if (key.trim().isEmpty()) { ctx.notify (T ("Para identificar por el sonido hace falta la clave gratuita de AcoustID (se pone una vez en «Editar etiquetas › Identificar en Internet»)")); return; }
        if (! identify::fpcalcProgram().existsAsFile()) { ctx.notify (T ("Falta el programa de huellas (fpcalc): instálalo en Ajustes › Componentes › Identificar canciones")); return; }
        auto list = std::make_shared<std::vector<Track>> (tracks);
        auto a = original; const double sr = rate;
        const int task = ctx.tasks.begin (T ("Identificar ") + juce::String ((int) list->size()) + T (" canciones de la grabación"));
        auto* tasks = &ctx.tasks;
        juce::Component::SafePointer<Content> safe (this);
        launchBackground ([safe, list, a, sr, key, task, tasks]
        {
            int found = 0;
            for (size_t i = 0; i < list->size(); ++i)
            {
                auto& t = (*list)[i];
                const int s0 = (int) (t.t0 * sr), len = juce::jmin ((int) ((t.t1 - t.t0) * sr), (int) (120 * sr));
                Buffer part (2, juce::jmax (1, len));
                for (int c = 0; c < 2; ++c) part.copyFrom (c, 0, *a, c, s0, part.getNumSamples());
                const auto tmp = juce::File::createTempFile (".wav");
                juce::String err;
                if (processed::write (part, sr, {}, tmp, err))
                {
                    const auto r = identify::bySound (tmp, key, err);
                    if (! r.empty()) { t.title = r[0].title; t.artist = r[0].artist; t.album = r[0].album; t.year = r[0].year; if (r[0].genre.isNotEmpty()) t.genre = r[0].genre; ++found; }
                }
                tmp.deleteFile();
                const float fr = (float) (i + 1) / (float) list->size();
                juce::MessageManager::callAsync ([tasks, task, fr] { tasks->progress (task, fr); });
            }
            juce::MessageManager::callAsync ([safe, list, found, task, tasks]
            {
                tasks->end (task, juce::String (found) + T (" de ") + juce::String ((int) list->size()) + T (" identificadas"));
                if (safe == nullptr || safe->tracks.size() != list->size()) return;
                for (size_t i = 0; i < list->size(); ++i) { auto& t = safe->tracks[i]; const auto& n = (*list)[i]; if (n.title.isNotEmpty()) { t.title = n.title; t.artist = n.artist; t.album = n.album; t.year = n.year; t.genre = n.genre; } }
                safe->tracksList.repaint();
                safe->ctx.notify (juce::String (found) + T (" canciones identificadas. Las demás: doble clic para escribir sus datos"));
            });
        }, 8);
    }

    // ---------------------------------------------------------------------------------- guardar
    void save()
    {
        if (original == nullptr) return;
        std::vector<Track> list;
        if (tracks.empty()) { Track t; t.t0 = 0; t.t1 = original->getNumSamples() / rate; t.title = cleanTitle (source.getFileNameWithoutExtension()); list.push_back (t); }
        else for (auto& t : tracks) if (t.include) list.push_back (t);
        if (list.empty()) { ctx.notify (T ("No hay canciones marcadas para guardar")); return; }
        auto* w = new juce::AlertWindow (T ("Guardar ") + juce::String ((int) list.size()) + T (" canciones restauradas"),
                                         T ("Cada canción se restaura con los ajustes de la derecha y se guarda con sus datos. La grabación original no se toca."), juce::MessageBoxIconType::NoIcon);
        w->addTextEditor ("folder", restoreFolder().getChildFile (list[0].album.isNotEmpty() ? list[0].album : source.getFileNameWithoutExtension()).getFullPathName(), T ("Carpeta"));
        w->addComboBox ("format", { T ("FLAC (sin pérdida, recomendado)"), T ("MP3 a 320 kbps"), T ("WAV de 24 bits") }, T ("Formato"));
        w->addButton (T ("Guardar"), 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton (T ("Cancelar"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
        juce::Component::SafePointer<Content> safe (this);
        w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w, list] (int r)
        {
            if (safe == nullptr || r == 0) return;
            const juce::File folder (w->getTextEditorContents ("folder").trim());
            const int fmt = w->getComboBoxComponent ("format")->getSelectedItemIndex();
            safe->runSave (list, folder, fmt == 1 ? ".mp3" : fmt == 2 ? ".wav" : ".flac");
        }), true);
    }

    void runSave (std::vector<Track> list, const juce::File& folder, const juce::String& ext)
    {
        auto a = original; const double sr = rate;
        const auto s = settingsForRun();
        const bool genreEq = panel.genreCurve();
        eqcurves::Book* book = ctx.curves;
        auto stop = std::make_shared<std::atomic<bool>> (false);
        const int task = ctx.tasks.begin (T ("Restaurar y guardar ") + juce::String ((int) list.size()) + T (" canciones"), [stop] { stop->store (true); });
        auto* tasks = &ctx.tasks;
        auto addFolder = ctx.addLibraryFolder;
        auto notify = ctx.notify;
        const auto srcName = source.getFileName();
        launchBackground ([=]
        {
            folder.createDirectory();
            juce::StringArray reportLines;
            reportLines.add (T ("Informe de restauración — TornaDJ"));
            reportLines.add (T ("Grabación: ") + srcName + T ("  ·  ") + juce::Time::getCurrentTime().toString (true, true));
            {
                auto shown = s; shown.noiseProfile.clear();
                reportLines.add (T ("Ajustes: ") + juce::JSON::toString (shown.toVar(), true) + (s.noiseProfile.empty() ? juce::String() : T (" (con el perfil de ruido de la grabación)")));
            }
            reportLines.add ({});
            int ok = 0, failed = 0;
            for (size_t i = 0; i < list.size() && ! stop->load(); ++i)
            {
                const auto& t = list[i];
                const double margin = 1.5;
                const double a0 = juce::jmax (0.0, t.t0 - margin), a1 = juce::jmin (a->getNumSamples() / sr, t.t1 + margin);
                Buffer part (2, juce::jmax (1, (int) ((a1 - a0) * sr)));
                for (int c = 0; c < 2; ++c) part.copyFrom (c, 0, *a, c, (int) (a0 * sr), part.getNumSamples());
                auto st = s;
                st.regions.clear();
                for (const auto& r : s.regions) if (r.t1 > a0 && r.t0 < a1) st.regions.push_back ({ r.t0 - a0, r.t1 - a0, r.f0, r.f1 });
                // el volumen se iguala al final, después de quitar los márgenes
                const bool norm = st.normalize, lim = st.limiter;
                st.normalize = false; st.limiter = false;
                restore::Report rep;
                const size_t idx = i;
                // comprobación con el mismo detector que «Revisar la salud»: cuántos clics había y cuántos quedan
                const double partMin = juce::jmax (0.05, part.getNumSamples() / sr / 60.0);
                const double clicksBefore = (double) restore::findClicks (part, sr, 40.0f, 3.0f, false).size() / partMin;
                if (! restore::process (part, sr, st, rep, nullptr,
                        [tasks, task, idx, n = list.size()] (float f, const juce::String& w) { const float fr = ((float) idx + f) / (float) n; juce::MessageManager::callAsync ([tasks, task, fr, w] { tasks->progress (task, fr, w); }); },
                        [stop] { return stop->load(); })) break;
                const double scale = (double) part.getNumSamples() / juce::jmax (1.0, (a1 - a0) * sr);
                const int s0 = (int) ((t.t0 - a0) * sr * scale), len = (int) ((t.t1 - t.t0) * sr * scale);
                Buffer song (2, juce::jmax (1, juce::jmin (len, part.getNumSamples() - s0)));
                for (int c = 0; c < 2; ++c) song.copyFrom (c, 0, part, c, juce::jlimit (0, part.getNumSamples() - 1, s0), song.getNumSamples());
                // fundidos muy cortos para que no empiece ni termine con un clic
                const int fade = juce::jmin (song.getNumSamples() / 4, (int) (0.01 * sr));
                song.applyGainRamp (0, fade, 0.0f, 1.0f);
                song.applyGainRamp (song.getNumSamples() - fade, fade, 1.0f, 0.0f);
                if (genreEq && book != nullptr && t.genre.isNotEmpty())
                {
                    tone::Bands b {};
                    if (tone::measureBands (song, sr, b))
                    {
                        LibEntry e; e.genre = t.genre; e.path = "restauracion:" + juce::String ((int) i);
                        std::copy (b.begin(), b.end(), e.analysis.bands.begin()); e.analysis.hasBands = true;
                        tone::GraphicEq eq; eq.prepare (sr); eq.setTarget (book->correctionFor (e)); eq.processBuffer (song);
                    }
                }
                if (norm) { const auto ld = analyzer::measureLoudness (song, sr); if (ld.valid) song.applyGain (juce::Decibels::decibelsToGain (juce::jlimit (-20.0f, 30.0f, s.targetLufs - ld.lufs))); }
                if (lim) tone::truePeakLimit (song, sr, s.ceilingDb);
                const auto name = juce::String ((int) i + 1).paddedLeft ('0', 2) + " - " + (t.artist.isNotEmpty() ? t.artist + " - " : juce::String())
                                  + (t.title.isNotEmpty() ? cleanTitle (t.title) : T ("Pista ") + juce::String ((int) i + 1));
                const auto dest = folder.getChildFile (name.replaceCharacters ("\\/:*?\"<>|", "_________") + ext);
                juce::String err;
                if (processed::write (song, sr, {}, dest, err))
                {
                    juce::StringPairArray tags;
                    if (t.title.isNotEmpty()) tags.set ("title", t.title);
                    if (t.artist.isNotEmpty()) tags.set ("artist", t.artist);
                    if (t.album.isNotEmpty()) tags.set ("album", t.album);
                    if (t.year.isNotEmpty()) tags.set ("date", t.year);
                    if (t.genre.isNotEmpty()) tags.set ("genre", t.genre);
                    tags.set ("track", juce::String ((int) i + 1));
                    tags.set ("comment", T ("Restaurada con TornaDJ"));
                    juce::String terr;
                    if (ffmpeg::available() && ext != ".wav") ffmpeg::writeTags (dest, tags, terr);
                    ++ok;
                    const double clicksAfter = (double) restore::findClicks (song, sr, 40.0f, 3.0f, false).size() / juce::jmax (0.05, song.getNumSamples() / sr / 60.0);
                    juce::String check = T ("Comprobación (como «Revisar la salud»): ") + juce::String (clicksBefore, 1) + T (" clics por minuto antes, ")
                                         + juce::String (clicksAfter, 1) + T (" después");
                    check << (clicksAfter < 20.0 ? T (" → sana") : T (" → aún se notan: sube «Sensibilidad a los clics» o «Clic más largo» (modo experto)"));
                    if (clicksBefore < 20.0 && (st.declick || st.decrackle))
                        check << T ("\n  (No tenía clics que quitar: si es de un CD en buen estado, no hace falta restaurarla.)");
                    reportLines.add (dest.getFileName() + "\n  " + rep.text().replace ("\n", "\n  ") + "\n  " + check);
                }
                else { ++failed; reportLines.add (name + T (": ERROR ") + err); }
            }
            folder.getChildFile (T ("informe de restauración.txt")).replaceWithText (reportLines.joinIntoString ("\n"));
            juce::MessageManager::callAsync ([=]
            {
                tasks->end (task, juce::String (ok) + T (" guardadas") + (failed > 0 ? T (", ") + juce::String (failed) + T (" con error") : juce::String()), failed > 0);
                if (ok > 0 && addFolder) addFolder (folder);
                if (notify) notify (juce::String (ok) + T (" canciones restauradas en ") + folder.getFullPathName() + T (" (con su informe). Ya están en tu biblioteca."));
            });
        }, 10);
    }

    // ---------------------------------------------------------------------------------- mis ajustes
    void presetsMenu()
    {
        juce::PopupMenu m;
        m.addItem (T ("Guardar estos ajustes con un nombre…"), [this] { savePreset(); });
        juce::PopupMenu load, del;
        for (const auto& f : presetFolder().findChildFiles (juce::File::findFiles, false, "*.json"))
        {
            load.addItem (f.getFileNameWithoutExtension(), [this, f] { loadPresetFile (f); });
            del.addItem (f.getFileNameWithoutExtension(), [this, f] { f.deleteFile(); ctx.notify (T ("Ajustes borrados")); });
        }
        m.addSubMenu (T ("Abrir mis ajustes"), load, load.getNumItems() > 0);
        m.addSeparator();
        m.addItem (T ("Importar ajustes de un archivo…"), [this]
        {
            chooser = std::make_unique<juce::FileChooser> (T ("Abrir ajustes"), juce::File::getSpecialLocation (juce::File::userDocumentsDirectory), "*.json");
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& fc)
            {
                const auto f = fc.getResult();
                if (! f.existsAsFile()) return;
                presetFolder().createDirectory();
                f.copyFileTo (presetFolder().getChildFile (f.getFileName()));
                loadPresetFile (f);
            });
        });
        m.addItem (T ("Exportar estos ajustes a un archivo…"), [this]
        {
            chooser = std::make_unique<juce::FileChooser> (T ("Guardar ajustes"), juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile (T ("Mis ajustes de restauración.json")), "*.json");
            const auto v = panel.get().toVar();
            chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting, [this, v] (const juce::FileChooser& fc)
            {
                if (fc.getResult() == juce::File()) return;
                fc.getResult().withFileExtension ("json").replaceWithText (juce::JSON::toString (v));
                ctx.notify (T ("Ajustes guardados en ") + fc.getResult().getFullPathName());
            });
        });
        m.addSubMenu (T ("Borrar"), del, del.getNumItems() > 0);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&myBtn));
    }

    void savePreset()
    {
        auto* w = new juce::AlertWindow (T ("Guardar mis ajustes"), T ("Un nombre que recuerdes, por ejemplo «Vinilos de salsa de la cantina»"), juce::MessageBoxIconType::NoIcon);
        w->addTextEditor ("name", {}, T ("Nombre"));
        w->addButton (T ("Guardar"), 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton (T ("Cancelar"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
        juce::Component::SafePointer<Content> safe (this);
        w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w] (int r)
        {
            if (safe == nullptr || r == 0) return;
            const auto name = w->getTextEditorContents ("name").trim().replaceCharacters ("\\/:*?\"<>|", "_________");
            if (name.isEmpty()) return;
            presetFolder().createDirectory();
            auto s = safe->panel.get();
            s.regions.clear();   // las marcas son de esta grabación
            presetFolder().getChildFile (name + ".json").replaceWithText (juce::JSON::toString (s.toVar()));
            safe->ctx.notify (T ("Ajustes «") + name + T ("» guardados"));
        }), true);
    }

    void loadPresetFile (const juce::File& f)
    {
        const auto v = juce::JSON::parse (f);
        if (! v.isObject()) { ctx.notify (T ("Ese archivo no tiene ajustes de TornaDJ")); return; }
        auto s = restore::Settings::fromVar (v);
        s.regions = panel.get().regions;
        panel.set (s);
        preset.setSelectedId (1, juce::dontSendNotification);
        ctx.notify (T ("Ajustes «") + f.getFileNameWithoutExtension() + T ("» abiertos"));
        changed();
    }

    // ---------------------------------------------------------------------------------- otras ventanas
    void chooseFile()
    {
        chooser = std::make_unique<juce::FileChooser> (T ("Abrir una grabación"), restoreFolder().isDirectory() ? restoreFolder() : juce::File::getSpecialLocation (juce::File::userMusicDirectory), "*.wav;*.flac;*.mp3;*.aif;*.aiff;*.ogg;*.m4a;*.wma;*.opus");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& fc) { if (fc.getResult().existsAsFile()) openFile (fc.getResult()); });
    }

    void showRecorder()
    {
        auto* p = new RecordPanel (ctx);
        juce::Component::SafePointer<Content> safe (this);
        p->onRecorded = [safe] (const juce::File& f) { if (safe != nullptr) safe->openFile (f); };
        juce::DialogWindow::LaunchOptions o;
        o.content.setOwned (p);
        o.dialogTitle = T ("Grabar un disco o un casete");
        o.dialogBackgroundColour = colours::panel;
        o.useNativeTitleBar = false;
        o.resizable = false;
        o.componentToCentreAround = this;
        launchWithAllButtons (o);
    }

    void showQueue();

    AppContext& ctx;
    ABPlayer player;
    RecordingView view;
    SettingsPanel panel;
    juce::Viewport viewport;
    juce::TextButton libBtn, openBtn, recBtn, myBtn, queueBtn, zoomBtn, previewBtn, splitBtn, cutBtn, joinBtn, identifyBtn, saveBtn, reportBtn, selAllBtn, selNoneBtn;
    juce::TextEditor selFrom, selTo;
    juce::Rectangle<int> selFromLabel, selToLabel, selInfoArea;
    juce::ComboBox preset, viewMode;
    juce::ToggleButton expert;
    juce::ListBox tracksList { "canciones", this };
    std::vector<Track> tracks;
    BufferPtr original;
    double rate = 44100;
    juce::File source;
    std::vector<float> autoNoise;
    int detectedHum = 0;
    juce::String status, progressText, previewInfo;
    juce::Rectangle<int> statusArea, progressArea;
    float progress = -1;
    bool busy = false, running = false, previewDirty = true;
    double previewStart = -1, previewLen = 0;
    restore::Report lastReport;
    std::shared_ptr<std::atomic<bool>> cancelFlag;
    std::unique_ptr<juce::FileChooser> chooser;
};

// ========================================================================================== cola nocturna
namespace
{
class QueuePanel : public juce::Component, private juce::ListBoxModel, private juce::Timer
{
public:
    explicit QueuePanel (AppContext& c) : ctx (c)
    {
        addAndMakeVisible (list);
        list.setRowHeight (24);
        list.setColour (juce::ListBox::backgroundColourId, colours::well);
        add.setButtonText (T ("Añadir grabaciones…"));
        add.onClick = [this]
        {
            chooser = std::make_unique<juce::FileChooser> (T ("Grabaciones para restaurar"), restoreFolder(), "*.wav;*.flac;*.mp3;*.aif;*.aiff;*.ogg;*.m4a");
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::canSelectMultipleItems,
                [this] (const juce::FileChooser& fc) { for (auto& f : fc.getResults()) jobs.push_back ({ f, T ("en cola") }); list.updateContent(); repaint(); });
        };
        clear.setButtonText (T ("Vaciar"));
        clear.onClick = [this] { if (! running) { jobs.clear(); list.updateContent(); } };
        preset.addItem (T ("Vinilo en buen estado"), 1);
        const auto ps = restore::builtInPresets();
        preset.clear();
        for (int i = 0; i < (int) ps.size(); ++i) preset.addItem (ps[(size_t) i].name, i + 1);
        int id = (int) ps.size() + 1;
        for (auto& f : presetFolder().findChildFiles (juce::File::findFiles, false, "*.json")) { userPresets.add (f.getFullPathName()); preset.addItem (T ("Mis ajustes: ") + f.getFileNameWithoutExtension(), id++); }
        preset.setSelectedId (1);
        splitT.setButtonText (T ("Partir cada grabación en canciones (por los silencios)"));
        splitT.setToggleState (true, juce::dontSendNotification);
        format.addItem (T ("FLAC"), 1); format.addItem (T ("MP3 320 kbps"), 2); format.addItem (T ("WAV 24 bits"), 3);
        format.setSelectedId (1);
        start.setButtonText (T ("Empezar"));
        setAccent (start, colours::loop);
        start.onClick = [this] { if (running) stop->store (true); else run(); };
        for (juce::Component* b : { (juce::Component*) &add, (juce::Component*) &clear, (juce::Component*) &preset, (juce::Component*) &splitT, (juce::Component*) &format, (juce::Component*) &start }) addAndMakeVisible (b);
        setSize (760, 520);
        startTimerHz (2);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (12);
        auto top = r.removeFromTop (28);
        add.setBounds (top.removeFromLeft (180)); top.removeFromLeft (6); clear.setBounds (top.removeFromLeft (90));
        auto b = r.removeFromBottom (32);
        start.setBounds (b.removeFromRight (140));
        r.removeFromBottom (8);
        auto o = r.removeFromBottom (28);
        preset.setBounds (o.removeFromLeft (300)); o.removeFromLeft (8); format.setBounds (o.removeFromLeft (150));
        auto o2 = r.removeFromBottom (28);
        splitT.setBounds (o2);
        r.removeFromBottom (6); r.removeFromTop (8);
        list.setBounds (r);
    }
    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        g.setColour (colours::dim); g.setFont (uiFont (12.0f));
        g.drawText (T ("Se guardan en ") + restoreFolder().getFullPathName() + T (", una carpeta por grabación, con su informe. Puedes cerrar esta ventana: sigue en segundo plano."),
                    12, getHeight() - 40, getWidth() - 170, 30, juce::Justification::centredLeft);
    }

private:
    struct Job { juce::File file; juce::String state; };
    int getNumRows() override { return (int) jobs.size(); }
    void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool sel) override
    {
        if (row < 0 || row >= (int) jobs.size()) return;
        if (sel) { g.setColour (colours::deckA.withAlpha (0.25f)); g.fillRect (0, 0, w, h); }
        g.setColour (colours::text); g.setFont (uiFont (13.0f));
        g.drawText (jobs[(size_t) row].file.getFileName(), 8, 0, w - 260, h, juce::Justification::centredLeft);
        g.setColour (colours::dim);
        g.drawText (jobs[(size_t) row].state, w - 250, 0, 242, h, juce::Justification::centredRight);
    }
    void timerCallback() override { list.repaint(); start.setButtonText (running ? T ("Parar") : T ("Empezar")); }

    restore::Settings chosen() const
    {
        const auto ps = restore::builtInPresets();
        const int i = preset.getSelectedId() - 1;
        if (i < (int) ps.size()) return ps[(size_t) juce::jmax (0, i)].settings;
        return restore::Settings::fromVar (juce::JSON::parse (juce::File (userPresets[i - (int) ps.size()])));
    }

    void run()
    {
        if (jobs.empty()) return;
        running = true;
        stop = std::make_shared<std::atomic<bool>> (false);
        const auto s = chosen();
        const bool doSplit = splitT.getToggleState();
        const juce::String ext = format.getSelectedId() == 2 ? ".mp3" : format.getSelectedId() == 3 ? ".wav" : ".flac";
        auto files = std::make_shared<std::vector<juce::File>>();
        for (auto& j : jobs) files->push_back (j.file);
        juce::Component::SafePointer<QueuePanel> safe (this);
        auto st = stop;
        const int task = ctx.tasks.begin (T ("Cola de restauración: ") + juce::String ((int) files->size()) + T (" grabaciones"), [st] { st->store (true); });
        auto* tasks = &ctx.tasks;
        auto addFolder = ctx.addLibraryFolder;
        auto notify = ctx.notify;
        launchBackground ([=]
        {
            auto setState = [safe] (size_t i, const juce::String& t) { juce::MessageManager::callAsync ([safe, i, t] { if (safe != nullptr && i < safe->jobs.size()) safe->jobs[i].state = t; }); };
            int songs = 0;
            for (size_t i = 0; i < files->size() && ! st->load(); ++i)
            {
                const auto f = (*files)[i];
                setState (i, T ("leyendo…"));
                juce::AudioFormatManager fm; fm.registerBasicFormats();
                Buffer a; double sr = 0; juce::String err;
                if (! analyzer::decodeFile (fm, f, a, sr, err)) { setState (i, T ("no se pudo leer")); continue; }
                if (a.getNumChannels() == 1) { Buffer s2 (2, a.getNumSamples()); s2.copyFrom (0, 0, a, 0, 0, a.getNumSamples()); s2.copyFrom (1, 0, a, 0, 0, a.getNumSamples()); a = std::move (s2); }
                auto set = s;
                if (set.noiseProfile.empty()) { set.noiseProfile = restore::estimateNoise (a, sr); set.noiseProfileRate = sr; }
                std::vector<std::pair<double, double>> parts;
                if (doSplit) parts = restore::findTracks (a, sr);
                if (parts.empty()) parts.push_back ({ 0.0, a.getNumSamples() / sr });
                const auto folder = restoreFolder().getChildFile (f.getFileNameWithoutExtension());
                folder.createDirectory();
                juce::StringArray rep;
                for (size_t k = 0; k < parts.size() && ! st->load(); ++k)
                {
                    setState (i, T ("canción ") + juce::String ((int) k + 1) + T (" de ") + juce::String ((int) parts.size()));
                    const double margin = 1.5;
                    const double a0 = juce::jmax (0.0, parts[k].first - margin), a1 = juce::jmin (a.getNumSamples() / sr, parts[k].second + margin);
                    Buffer part (2, juce::jmax (1, (int) ((a1 - a0) * sr)));
                    for (int c = 0; c < 2; ++c) part.copyFrom (c, 0, a, c, (int) (a0 * sr), part.getNumSamples());
                    auto s2 = set; const bool norm = s2.normalize, lim = s2.limiter; s2.normalize = s2.limiter = false;
                    restore::Report r;
                    if (! restore::process (part, sr, s2, r, nullptr, {}, [st] { return st->load(); })) break;
                    const double scale = (double) part.getNumSamples() / juce::jmax (1.0, (a1 - a0) * sr);
                    const int s0 = (int) ((parts[k].first - a0) * sr * scale), len = (int) ((parts[k].second - parts[k].first) * sr * scale);
                    Buffer song (2, juce::jmax (1, juce::jmin (len, part.getNumSamples() - s0)));
                    for (int c = 0; c < 2; ++c) song.copyFrom (c, 0, part, c, juce::jlimit (0, part.getNumSamples() - 1, s0), song.getNumSamples());
                    const int fade = juce::jmin (song.getNumSamples() / 4, (int) (0.01 * sr));
                    song.applyGainRamp (0, fade, 0.0f, 1.0f); song.applyGainRamp (song.getNumSamples() - fade, fade, 1.0f, 0.0f);
                    if (norm) { const auto ld = analyzer::measureLoudness (song, sr); if (ld.valid) song.applyGain (juce::Decibels::decibelsToGain (juce::jlimit (-20.0f, 30.0f, s.targetLufs - ld.lufs))); }
                    if (lim) tone::truePeakLimit (song, sr, s.ceilingDb);
                    const auto dest = folder.getChildFile (juce::String ((int) k + 1).paddedLeft ('0', 2) + " - " + cleanTitle (f.getFileNameWithoutExtension()) + ext);
                    juce::String e2;
                    if (processed::write (song, sr, {}, dest, e2)) { ++songs; rep.add (dest.getFileName() + "\n  " + r.text().replace ("\n", "\n  ")); }
                    else rep.add (dest.getFileName() + T (": ERROR ") + e2);
                }
                folder.getChildFile (T ("informe de restauración.txt")).replaceWithText (rep.joinIntoString ("\n"));
                setState (i, st->load() ? T ("parada") : T ("✓ lista (") + juce::String ((int) parts.size()) + T (" canciones)"));
                const float fr = (float) (i + 1) / (float) files->size();
                juce::MessageManager::callAsync ([tasks, task, fr] { tasks->progress (task, fr); });
                if (addFolder) { const auto fo = folder; juce::MessageManager::callAsync ([addFolder, fo] { addFolder (fo); }); }
            }
            juce::MessageManager::callAsync ([=]
            {
                tasks->end (task, juce::String (songs) + T (" canciones restauradas"));
                if (notify) notify (T ("Cola de restauración terminada: ") + juce::String (songs) + T (" canciones en ") + restoreFolder().getFullPathName());
                if (safe != nullptr) safe->running = false;
            });
        }, 14);
    }

    AppContext& ctx;
    juce::ListBox list { "cola", this };
    juce::TextButton add, clear, start;
    juce::ComboBox preset, format;
    juce::ToggleButton splitT;
    juce::StringArray userPresets;
    std::vector<Job> jobs;
    bool running = false;
    std::shared_ptr<std::atomic<bool>> stop = std::make_shared<std::atomic<bool>> (false);
    std::unique_ptr<juce::FileChooser> chooser;
};
} // namespace

void RestoreWindow::Content::showQueue()
{
    static juce::Component::SafePointer<juce::DialogWindow> open;
    if (open != nullptr) { open->toFront (true); return; }
    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned (new QueuePanel (ctx));
    o.dialogTitle = T ("Cola nocturna de restauración");
    o.dialogBackgroundColour = colours::panel;
    o.useNativeTitleBar = false;
    o.resizable = true;
    o.componentToCentreAround = this;
    open = launchWithAllButtons (o);
}

// =====================================================================================================
RestoreWindow::RestoreWindow (AppContext& c)
    : juce::DocumentWindow (T ("TornaDJ · Restaurar vinilos y casetes"), colours::panel, juce::DocumentWindow::allButtons)
{
    setUsingNativeTitleBar (true);
    content = new Content (c);
    setContentOwned (content, true);
    setResizable (true, false);
    centreWithSize (getWidth(), getHeight()); setupToolWindow (*this);
}
RestoreWindow::~RestoreWindow() = default;
void RestoreWindow::closeButtonPressed() { if (content != nullptr) content->stopPlayback(); setVisible (false); }
void RestoreWindow::openFile (const juce::File& f) { if (content != nullptr) content->openFile (f); }
} // namespace torna
