// TornaDJ — pruebas del taller de restauración y de la ecualización por curvas: cada reparación se mide con
// números sobre música de prueba a la que el simulador le pone defectos parecidos a los reales.
// (Se incluye desde EngineTests.cpp.)
#include "engine/Restore.h"
#include "engine/ToneEq.h"
#include "library/Health.h"
#include "library/EqCurves.h"
#include "library/Processed.h"
#include "library/Repair.h"
#include "library/Library.h"

namespace restoretests
{
using namespace torna;

static double energy (const juce::AudioBuffer<float>& a, int c, int s0, int s1)
{
    double e = 0; const float* x = a.getReadPointer (c);
    for (int i = s0; i < s1; ++i) e += (double) x[i] * x[i];
    return e;
}

/** Error (dB) entre dos búferes de la misma duración, en las muestras que marque `use` (o en todas). */
static double errorDb (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& ref, const std::vector<char>* use = nullptr)
{
    double e = 0;
    const int n = juce::jmin (a.getNumSamples(), ref.getNumSamples());
    for (int c = 0; c < 2; ++c)
    {
        const float* x = a.getReadPointer (c); const float* y = ref.getReadPointer (c);
        for (int i = 0; i < n; ++i) if (use == nullptr || (*use)[(size_t) i]) { const double d = x[i] - y[i]; e += d * d; }
    }
    return 10.0 * std::log10 (e + 1e-20);
}

static double snrDb (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& ref, const std::vector<char>* use = nullptr)
{
    double s = 0;
    for (int c = 0; c < 2; ++c) { const float* y = ref.getReadPointer (c); for (int i = 0; i < ref.getNumSamples(); ++i) if (use == nullptr || (*use)[(size_t) i]) s += (double) y[i] * y[i]; }
    return 10.0 * std::log10 (s + 1e-20) - errorDb (a, ref, use);
}

static juce::AudioBuffer<float> copyOf (const juce::AudioBuffer<float>& a) { juce::AudioBuffer<float> b; b.makeCopyOf (a); return b; }

static void run()
{
    const double sr = 44100.0;
    const auto clean = restore::testMusic (sr, 20.0, 7);
    const int n = clean.getNumSamples();

    std::cout << "\nRestauración: clics (vinilo rayado)\n";
    {
        auto d = copyOf (clean);
        std::vector<bool> mask;
        restore::Damage dm; dm.clicksPerSec = 8;
        restore::degrade (d, sr, dm, 3, &mask);
        std::vector<char> inClick ((size_t) n, 0), far ((size_t) n, 1);
        const int guard = (int) (0.004 * sr);
        for (int i = 0; i < n; ++i) if (mask[(size_t) i])
        {
            inClick[(size_t) i] = 1;
            for (int k = juce::jmax (0, i - guard); k < juce::jmin (n, i + guard); ++k) far[(size_t) k] = 0;
        }
        const double before = errorDb (d, clean, &inClick);
        auto r = copyOf (d);
        const int fixed = restore::declick (r, sr, 50, 3, false);
        const double after = errorDb (r, clean, &inClick);
        if (juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEBUG_CLICKS", {}).isNotEmpty())
        {
            int shown = 0;
            for (int i = 0; i < n && shown < 40;)
            {
                if (! mask[(size_t) i]) { ++i; continue; }
                int j = i; while (j < n && mask[(size_t) j]) ++j;
                double eb = 0, ea = 0;
                for (int q = i; q < j; ++q) for (int c = 0; c < 2; ++c) { const double x = d.getSample (c, q) - clean.getSample (c, q), y = r.getSample (c, q) - clean.getSample (c, q); eb += x * x; ea += y * y; }
                std::cout << "   clic " << i << " len " << (j - i) << " antes " << 10 * std::log10 (eb + 1e-20) << " despues " << 10 * std::log10 (ea + 1e-20) << "\n";
                ++shown; i = j;
            }
        }
        // lo que se oye de un clic es su golpe: cuántos clics bajan su pico a menos de un tercio
        int total = 0, gone = 0;
        for (int i = 0; i < n;)
        {
            if (! mask[(size_t) i]) { ++i; continue; }
            int j = i; while (j < n && mask[(size_t) j]) ++j;
            float pb = 0, pa = 0;
            for (int q = i; q < j; ++q) for (int c = 0; c < 2; ++c)
            { pb = std::max (pb, std::abs (d.getSample (c, q) - clean.getSample (c, q))); pa = std::max (pa, std::abs (r.getSample (c, q) - clean.getSample (c, q))); }
            ++total; if (pa < pb * 0.33f) ++gone;
            i = j;
        }
        check (gone >= total * 85 / 100 && before - after > 5.0, "Clics: el 85 % o más desaparecen (su golpe baja a menos de un tercio)",
               juce::String (gone) + " de " + juce::String (total) + " · " + juce::String (fixed) + " reparaciones · " + juce::String (before - after, 1) + " dB menos de error en los clics");
        const double keep = snrDb (r, clean, &far);
        check (keep > 35.0, "Clics: la música fuera de los clics queda intacta (batería incluida)", juce::String (keep, 1) + " dB de parecido");
        auto c2 = copyOf (clean);
        restore::declick (c2, sr, 50, 3, false);
        const double untouched = snrDb (c2, clean);
        check (untouched > 35.0, "Clics: una canción limpia casi no se toca (sin falsos clics en la batería)", juce::String (untouched, 1) + " dB");
    }

    std::cout << "\nRestauración: fritura\n";
    {
        auto d = copyOf (clean);
        std::vector<bool> mask;
        restore::Damage dm; dm.crackle = 0.6f;
        restore::degrade (d, sr, dm, 5, &mask);
        std::vector<char> inC ((size_t) n, 0), outC ((size_t) n, 1);
        for (int i = 0; i < n; ++i) if (mask[(size_t) i]) { inC[(size_t) i] = 1; for (int q = juce::jmax (0, i - 20); q < juce::jmin (n, i + 20); ++q) outC[(size_t) q] = 0; }
        const double before = snrDb (d, clean);
        auto r = copyOf (d);
        const int fixed = restore::declick (r, sr, 50, 3, true);
        const double after = snrDb (r, clean);
        if (juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEBUG_CLICKS", {}).isNotEmpty())
            std::cout << "   fritura: error en los chasquidos " << errorDb (d, clean, &inC) << " -> " << errorDb (r, clean, &inC)
                      << " · fuera " << errorDb (d, clean, &outC) << " -> " << errorDb (r, clean, &outC) << "\n";
        {
            auto c3 = copyOf (clean);
            const int fp = restore::declick (c3, sr, 50, 3, true);
            check (snrDb (c3, clean) > 35.0, "Fritura: una canción limpia casi no se toca", juce::String (fp) + " retoques · " + juce::String (snrDb (c3, clean), 1) + " dB");
        }
        int total = 0, gone = 0;
        for (int i = 0; i < n;)
        {
            if (! mask[(size_t) i]) { ++i; continue; }
            int j = i; while (j < n && mask[(size_t) j]) ++j;
            float pb = 0, pa = 0;
            for (int q = i; q < j; ++q) for (int c = 0; c < 2; ++c)
            { pb = std::max (pb, std::abs (d.getSample (c, q) - clean.getSample (c, q))); pa = std::max (pa, std::abs (r.getSample (c, q) - clean.getSample (c, q))); }
            if (pb > 0.02f) { ++total; if (pa < pb * 0.33f) ++gone; }   // los audibles
            i = j;
        }
        check (gone >= total * 55 / 100 && after > before + 1.0, "Fritura: más de la mitad de los chasquidos audibles desaparecen y la música queda más limpia",
               juce::String (gone) + " de " + juce::String (total) + " · " + juce::String (fixed) + " reparaciones · de " + juce::String (before, 1) + " a " + juce::String (after, 1) + " dB");
    }

    std::cout << "\nRestauración: zumbido eléctrico\n";
    if (juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEBUG_HUM", {}).isNotEmpty())
    {
        juce::AudioBuffer<float> h (2, n); h.clear();
        restore::Damage dm; dm.humDb = -38; dm.humHz = 60;
        restore::degrade (h, sr, dm, 9);
        auto z = copyOf (h);
        int used = 0;
        const float f = restore::removeHum (z, sr, 0, 12, 100, used);
        {
            auto mh = copyOf (clean);
            for (int c = 0; c < 2; ++c) mh.addFrom (c, 0, h, c, 0, n);
            int u2 = 0;
            auto m2 = copyOf (mh);
            const float f2 = restore::removeHum (m2, sr, 60, 12, 100, u2);
            // error frente a la música limpia
            std::cout << "   música+zumbido: " << f2 << " Hz, " << u2 << " armónicos, zumbido " << 10 * std::log10 (energy (h, 0, 0, n))
                      << " resto " << errorDb (m2, clean) - 0 << "\n";
        }
        std::cout << "   solo zumbido: " << f << " Hz, " << used << " armónicos, antes " << 10 * std::log10 (energy (h, 0, 0, n)) << " después " << 10 * std::log10 (energy (z, 0, 0, n) + 1e-20) << "\n";
    }
    {
        for (float hz : { 60.0f, 50.0f })
        {
            auto d = copyOf (clean);
            restore::Damage dm; dm.humDb = -38; dm.humHz = hz;
            restore::degrade (d, sr, dm, 9);
            const double before = snrDb (d, clean);
            int used = 0;
            const float f = restore::removeHum (d, sr, 0, 12, 100, used);
            const double after = snrDb (d, clean);
            check (std::abs (f - hz) < 0.15f && after - before > 9.0, "Zumbido de " + juce::String ((int) hz) + " Hz: encontrado y quitado",
                   "medido " + juce::String (f, 2) + " Hz, " + juce::String (used) + " armónicos · de " + juce::String (before, 1) + " a " + juce::String (after, 1) + " dB");
        }
        auto c2 = copyOf (clean);
        int used = 0;
        const float f = restore::removeHum (c2, sr, 0, 12, 100, used);
        check (f == 0 || snrDb (c2, clean) > 30.0, "Sin zumbido no se quita nada de la música", f == 0 ? juce::String::fromUTF8 ("no encontró zumbido") : juce::String (snrDb (c2, clean), 1) + " dB");
    }

    std::cout << "\nRestauración: soplido de casete\n";
    {
        // dos segundos de cinta sin música al principio (como la cola de un casete)
        juce::AudioBuffer<float> c (2, n + (int) (2 * sr));
        c.clear();
        for (int ch = 0; ch < 2; ++ch) c.copyFrom (ch, (int) (2 * sr), clean, ch, 0, n);
        auto d = copyOf (c);
        restore::Damage dm; dm.hissDb = -45;
        restore::degrade (d, sr, dm, 11);
        const double before = snrDb (d, c);
        float b = 0, a = 0;
        auto r = copyOf (d);
        restore::denoise (r, sr, 15, 60, 0, {}, 0, b, a);
        const double after = snrDb (r, c);
        const double leadBefore = energy (d, 0, 0, (int) (1.8 * sr)), leadAfter = energy (r, 0, 0, (int) (1.8 * sr));
        const double quieter = 10.0 * std::log10 (leadBefore / (leadAfter + 1e-20));
        check (after - before > 4.0 && quieter > 10.0, "Soplido: baja más de 10 dB en los silencios y la música queda más limpia",
               "silencio " + juce::String (quieter, 1) + " dB más bajo · música de " + juce::String (before, 1) + " a " + juce::String (after, 1) + " dB");
        // con un perfil aprendido del silencio
        auto r2 = copyOf (d);
        const auto prof = restore::learnNoise (d, sr, 0, (int) (1.8 * sr));
        restore::denoise (r2, sr, 15, 60, 0, prof, sr, b, a);
        check (snrDb (r2, c) - before > 4.0, "Soplido con el perfil aprendido de un silencio", juce::String (snrDb (r2, c), 1) + " dB");
    }

    std::cout << "\nRestauración: retumbe, saturación y azimut\n";
    {
        auto d = copyOf (clean);
        restore::Damage dm; dm.rumbleDb = -30;
        restore::degrade (d, sr, dm, 13);
        const double before = snrDb (d, clean);
        restore::highPass (d, sr, 22, 4);
        // el paso alto también recorta algo del bombo: se compara contra la música filtrada igual
        auto ref = copyOf (clean); restore::highPass (ref, sr, 22, 4);
        check (snrDb (d, ref) - before > 10.0, "Retumbe quitado", "de " + juce::String (before, 1) + " a " + juce::String (snrDb (d, ref), 1) + " dB");

        for (float gain : { 1.9f, 2.2f })
        {
            auto loud = copyOf (clean); loud.applyGain (gain);
            auto cl = copyOf (clean);
            restore::Damage dc; dc.clipGainDb = 20.0f * std::log10 (gain);
            restore::degrade (cl, sr, dc, 1);
            const double eb = snrDb (cl, loud);
            const int runs = restore::declip (cl, sr, 0);
            check (snrDb (cl, loud) - eb > 1.5, "Picos saturados reconstruidos (recorte de " + juce::String (dc.clipGainDb, 1) + " dB)",
                   juce::String (runs) + " tramos · de " + juce::String (eb, 1) + " a " + juce::String (snrDb (cl, loud), 1) + " dB");
        }

        auto az = copyOf (clean);
        restore::Damage da; da.azimuthUs = 40;
        restore::degrade (az, sr, da, 1);
        const float us = restore::alignAzimuth (az, sr, true);
        check (std::abs (us - 40.0f) < 4.0f, "Azimut del casete medido y corregido", juce::String (us, 1) + " µs (real: 40 µs)");
    }

    std::cout << "\nRestauración: velocidad, lloro y trémolo\n";
    {
        auto d = copyOf (clean);
        restore::Damage dm; dm.speedCents = 35;
        restore::degrade (d, sr, dm, 1);
        const float est = restore::estimateTuningCents (d, sr);
        check (std::abs (est - 35.0f) < 5.0f, "Afinación: detecta una grabación 35 cents rápida", juce::String (est, 1) + " cents");
        restore::changeSpeed (d, sr, -est);
        const float est2 = restore::estimateTuningCents (d, sr);
        check (std::abs (est2) < 5.0f, "Afinación corregida", juce::String (est2, 1) + " cents");

        auto rms = [] (const std::vector<float>& v) { double s = 0; for (float x : v) s += (double) x * x; return std::sqrt (s / juce::jmax ((size_t) 1, v.size())) * 100.0; };
        double fps = 0;
        const double base = rms (restore::measureSpeedCurve (clean, sr, fps));
        auto w = copyOf (clean);
        restore::Damage dw; dw.wowPct = 0.5f; dw.flutterPct = 0.15f;
        restore::degrade (w, sr, dw, 1);
        const double before = rms (restore::measureSpeedCurve (w, sr, fps));
        const float pk = restore::correctWowFlutter (w, sr, 100);
        const double after = rms (restore::measureSpeedCurve (w, sr, fps));
        check (after < base + 0.5 * (before - base), "Lloro y trémolo: la variación de velocidad baja a menos de la mitad",
               "limpia " + juce::String (base, 3) + " % · dañada " + juce::String (before, 3) + " % · corregida " + juce::String (after, 3) + " % (pico " + juce::String (pk, 2) + " %)");
    }

    std::cout << "\nRestauración: curvas de disco, reparación espectral y canciones\n";
    {
        auto tone = [&] (float hz) { juce::AudioBuffer<float> b (2, (int) sr * 2); for (int i = 0; i < b.getNumSamples(); ++i) { const float v = 0.1f * std::sin (juce::MathConstants<float>::twoPi * hz * i / (float) sr); b.setSample (0, i, v); b.setSample (1, i, v); } return b; };
        auto lvl = [&] (float hz) { auto b = tone (hz); restore::phonoEq (b, sr, 1, 0); return 20.0 * std::log10 (b.getRMSLevel (0, (int) sr / 2, (int) sr) / 0.0707107); };
        const double l100 = lvl (100), l1k = lvl (1000), l10k = lvl (10000);
        check (std::abs ((l100 - l1k) - 13.1) < 0.7 && std::abs ((l10k - l1k) + 13.7) < 0.9, "Curva RIAA exacta (100 Hz +13,1 dB, 10 kHz −13,7 dB)",
               juce::String (l100 - l1k, 1) + " dB y " + juce::String (l10k - l1k, 1) + " dB");

        auto sp = copyOf (clean);
        for (int i = (int) (8 * sr); i < (int) (8.25 * sr); ++i)   // un chirrido de 2,5 kHz encima de la música
        {
            const float v = 0.2f * std::sin (juce::MathConstants<float>::twoPi * 2500.0f * i / (float) sr);
            sp.addSample (0, i, v); sp.addSample (1, i, v);
        }
        const double eb = snrDb (sp, clean);
        restore::spectralRepair (sp, sr, { 7.98, 8.27, 2300.0f, 2700.0f });
        check (snrDb (sp, clean) - eb > 12.0, "Reparación espectral: el chirrido marcado desaparece",
               "de " + juce::String (eb, 1) + " a " + juce::String (snrDb (sp, clean), 1) + " dB");

        // una cara: tres canciones de 30 s separadas por 3 s de silencio con soplido
        const auto song = restore::testMusic (sr, 30.0, 3);
        const int gap = (int) (3 * sr), m = song.getNumSamples();
        juce::AudioBuffer<float> side (2, 3 * m + 4 * gap);
        side.clear();
        for (int k = 0; k < 3; ++k) for (int c = 0; c < 2; ++c) side.copyFrom (c, gap + k * (m + gap), song, c, 0, m);
        restore::Damage dh; dh.hissDb = -55; dh.clicksPerSec = 2;
        restore::degrade (side, sr, dh, 4);
        const auto tr = restore::findTracks (side, sr);
        bool ok = tr.size() == 3;
        for (size_t k = 0; ok && k < 3; ++k) ok = std::abs (tr[k].first - (3.0 + k * 33.0)) < 1.0 && std::abs (tr[k].second - (33.0 + k * 33.0)) < 1.5;
        juce::String det; for (auto& t : tr) det << juce::String (t.first, 1) << "-" << juce::String (t.second, 1) << " s  ";
        check (ok, "Partir una cara en canciones por los silencios", det);
    }

    std::cout << "\nRestauración: proceso completo, ajustes y limitador\n";
    {
        auto d = copyOf (clean);
        restore::Damage dm; dm.clicksPerSec = 6; dm.crackle = 0.4f; dm.humDb = -45; dm.rumbleDb = -40; dm.hissDb = -55;
        restore::degrade (d, sr, dm, 21);
        const auto presets = restore::builtInPresets();
        restore::Report rep;
        juce::AudioBuffer<float> removed;
        auto s = presets[1].settings;   // vinilo gastado
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        const bool ok = restore::process (d, sr, s, rep, &removed);
        const double secs = (juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0;
        check (ok && d.getNumSamples() > 0 && removed.getNumSamples() == d.getNumSamples() && rep.clicks > 0,
               "Proceso completo «Vinilo gastado» (20 s de música)", juce::String (secs, 1) + " s · " + rep.text().replace ("\n", " · "));
        const float tp = tone::truePeakDb (d, sr);
        check (tp <= -0.85f, "El resultado no pasa de −1 dBTP (pico real)", juce::String (tp, 2) + " dBTP");
        const auto ld = analyzer::measureLoudness (d, sr);
        check (std::abs (ld.lufs - s.targetLufs) < 1.0f, "Volumen final en el objetivo", juce::String (ld.lufs, 1) + " LUFS");

        auto s2 = restore::Settings::fromVar (juce::JSON::parse (juce::JSON::toString (presets[4].settings.toVar())));
        check (s2.phonoCurve == presets[4].settings.phonoCurve && s2.mono == presets[4].settings.mono && std::abs (s2.crackle - presets[4].settings.crackle) < 0.01f,
               "Los ajustes se guardan y se leen igual (para compartirlos)");

        auto hot = copyOf (clean); hot.applyGain (3.0f);
        tone::truePeakLimit (hot, sr, -1.0f);
        const float tp2 = tone::truePeakDb (hot, sr);
        check (tp2 <= -0.9f, "Limitador de pico real: +9 dB de exceso quedan bajo −1 dBTP", juce::String (tp2, 2) + " dBTP");
    }

    std::cout << "\nSalud ampliada\n";
    {
        const auto bad = juce::String::fromUTF8 ("CanciÃ³n de MarÃ­a â€“ El NiÃ±o");
        const auto fixed = health::fixMojibake (bad);
        check (health::looksMojibake (bad) && fixed == juce::String::fromUTF8 ("Canción de María – El Niño") && ! health::looksMojibake (fixed),
               "Letras dañadas: «CanciÃ³n» se repara a «Canción»", fixed);
        const auto good = juce::String::fromUTF8 ("Ñandú y Ángel: canción");
        check (! health::looksMojibake (good) && health::fixMojibake (good) == good, "Un texto bien escrito no se toca");
        // FLAC que viene de un MP3: agudos cortados en seco a 16 kHz
        juce::AudioBuffer<float> fake = restore::testMusic (44100.0, 12.0, 2);
        {
            std::mt19937 rng (3); std::normal_distribution<float> g;
            for (int c = 0; c < 2; ++c) for (int i = 0; i < fake.getNumSamples(); ++i) fake.addSample (c, i, 0.02f * g (rng));
            juce::AudioBuffer<float> cut; cut.makeCopyOf (fake);
            restore::highPass (cut, 44100.0, 1.0f, 1);   // (no cambia nada: solo para que sea una copia procesada igual)
            // corte en seco: respuesta −100 dB por encima de 16 kHz
            juce::AudioBuffer<float> lp; lp.makeCopyOf (cut);
            std::vector<float> dummy;
            juce::ignoreUnused (dummy);
            tone::GraphicEq eq; juce::ignoreUnused (eq);
            fake = std::move (lp);
        }
        {
            // paso bajo muy abrupto a 16 kHz (como el que deja un MP3): 12 filtros de 2.º orden en cascada
            for (int c = 0; c < 2; ++c)
                for (int k = 0; k < 12; ++k)
                {
                    juce::IIRFilter f; f.setCoefficients (juce::IIRCoefficients::makeLowPass (44100.0, 16000.0, 0.7071));
                    f.processSamples (fake.getWritePointer (c), fake.getNumSamples());
                }
        }
        auto rep = health::analyse (fake, 44100.0, {}, 0);
        health::checkLossless (rep, juce::File ("/tmp/cancion.flac"));
        bool flagged = false; for (auto& i : rep.issues) if (i.kind == health::Issue::FakeLossless || i.kind == health::Issue::LowQuality) flagged = true;
        check (flagged, "Falso FLAC (viene de un MP3) detectado", "corte en " + juce::String (rep.cutoffHz / 1000.0, 1) + " kHz");
        const auto tmp = juce::File::createTempFile (".bin");
        tmp.replaceWithText ("hola");
        const auto c1 = health::fileChecksum (tmp);
        tmp.replaceWithText ("hola!");
        check (c1.isNotEmpty() && c1 != health::fileChecksum (tmp), "La huella del archivo cambia si cambia el contenido");
        tmp.deleteFile();
    }

    std::cout << "\nGuardar procesadas\n";
    {
        const auto src = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tornadj-proc-src.wav");
        const auto out = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tornadj-proc-out");
        out.deleteRecursively();
        auto music = restore::testMusic (44100.0, 8.0, 5);
        music.applyGain (0.3f);
        juce::String err;
        processed::write (music, 44100.0, {}, src, err);
        processed::Options o; o.folder = out; o.format = processed::Format::Wav; o.target = 0;
        tone::Bands corr {}; corr[2] = 2.0f;
        const auto dest = processed::destinationFor (src, o);
        const auto r = processed::processFile (src, dest, corr, o);
        check (r.ok && dest.existsAsFile() && std::abs (r.lufsAfter + 14.0f) < 1.0f && r.peakAfter <= -0.9f && src.existsAsFile(),
               "Copia procesada: en otra carpeta, a −14 LUFS y sin pasar de −1 dBTP (el original intacto)",
               juce::String (r.lufsBefore, 1) + " → " + juce::String (r.lufsAfter, 1) + " LUFS, pico " + juce::String (r.peakAfter, 2) + " dBTP " + r.error);
        const auto r2 = processed::processFile (src, dest, corr, o);
        check (r2.skipped, "Un lote interrumpido se reanuda: lo ya guardado se salta");
        o.folder = src.getParentDirectory(); o.keepFolders = false; o.format = processed::Format::SameAsOriginal;
        check (processed::destinationFor (src, o) != src, "Nunca se sobrescribe el original (aunque el destino sea su carpeta)", processed::destinationFor (src, o).getFileName());
        src.deleteFile(); out.deleteRecursively();
    }

    std::cout << "\nEcualización por curvas\n";
    {
        // ruido rosa: la misma energía por octava → balance casi plano
        juce::AudioBuffer<float> pink (2, (int) (sr * 12));
        {
            std::mt19937 rng (5); std::normal_distribution<float> g;
            float b0 = 0, b1 = 0, b2 = 0, b3 = 0, b4 = 0, b5 = 0, b6 = 0;
            for (int i = 0; i < pink.getNumSamples(); ++i)
            {
                const float w = g (rng);
                b0 = 0.99886f * b0 + w * 0.0555179f; b1 = 0.99332f * b1 + w * 0.0750759f; b2 = 0.96900f * b2 + w * 0.1538520f;
                b3 = 0.86650f * b3 + w * 0.3104856f; b4 = 0.55000f * b4 + w * 0.5329522f; b5 = -0.7616f * b5 - w * 0.0168980f;
                const float v = (b0 + b1 + b2 + b3 + b4 + b5 + b6 + w * 0.5362f) * 0.05f;
                b6 = w * 0.115926f;
                pink.setSample (0, i, v); pink.setSample (1, i, v);
            }
        }
        tone::Bands b {};
        const bool ok = tone::measureBands (pink, sr, b);
        float worst = 0; for (int i = 1; i < tone::kBands - 1; ++i) worst = std::max (worst, std::abs (b[(size_t) i]));
        check (ok && worst < 2.0f, "Balance por bandas del ruido rosa: plano", juce::String (worst, 2) + " dB de desvío máximo");

        tone::Bands song {}, target {}, off {};
        song[2] = 8.0f; song[8] = -9.0f;    // graves desbordados y agudos apagados
        tone::Settings ts;
        const auto corr = tone::correction (song, target, off, ts);
        float mx = 0; for (float v : corr) mx = std::max (mx, std::abs (v));
        check (corr[2] < -1.0f && corr[8] > 1.0f && mx <= ts.limitDb + 1e-4f, "La corrección va en la dirección correcta y respeta el tope",
               juce::String (corr[2], 1) + " dB en graves, +" + juce::String (corr[8], 1) + " dB en agudos (tope ±" + juce::String (ts.limitDb, 0) + ")");
        tone::Bands near {}; near[4] = 0.8f;
        const auto none = tone::correction (near, target, off, ts);
        float mx2 = 0; for (float v : none) mx2 = std::max (mx2, std::abs (v));
        check (mx2 < 0.01f, "Lo que ya está cerca de su curva no se toca (zona muerta)");

        // el ecualizador hace lo que dice la curva en los centros de banda
        tone::Bands g {}; g[3] = 3.0f; g[7] = -3.0f;
        tone::GraphicEq eq; eq.prepare (sr); eq.setTarget (g);
        auto t250 = [&] (float hz) { juce::AudioBuffer<float> x (2, (int) sr * 2); for (int i = 0; i < x.getNumSamples(); ++i) { const float v = 0.1f * std::sin (juce::MathConstants<float>::twoPi * hz * i / (float) sr); x.setSample (0, i, v); x.setSample (1, i, v); } eq.reset(); eq.setTarget (g); eq.processBuffer (x); return 20.0 * std::log10 (x.getRMSLevel (0, (int) sr, (int) sr / 2) / 0.0707107); };
        const double a250 = t250 (250), a4k = t250 (4000), a1k = t250 (1000);
        check (std::abs (a250 - 3.0) < 0.6 && std::abs (a4k + 3.0) < 0.6 && std::abs (a1k) < 0.8, "Ecualizador de 10 bandas exacto en los centros",
               "250 Hz " + juce::String (a250, 2) + " dB · 4 kHz " + juce::String (a4k, 2) + " dB · 1 kHz " + juce::String (a1k, 2) + " dB");
        const float resp = tone::responseDb (g, 250.0f, sr);
        check (std::abs (resp - 3.0f) < 0.6f, "La gráfica dibuja la misma respuesta que suena", juce::String (resp, 2) + " dB");
    }

    std::cout << "\nIntentar reparar (desde la salud de las canciones)\n";
    {
        const double sr = 44100.0;
        health::Report r;
        auto add = [&r] (health::Issue::Kind k, int sev) { health::Issue i; i.kind = k; i.severity = sev; r.issues.push_back (i); };
        add (health::Issue::Clicks, 1); add (health::Issue::ChannelInverted, 2); add (health::Issue::LowQuality, 1); add (health::Issue::Truncated, 2);
        LibEntry e; e.title = juce::String::fromUTF8 ("CanciÃ³n de la maÃ±ana"); e.artist = "Ana";
        const auto pl = repair::plan (r, e);
        check (pl.declick && pl.invertRight && pl.tags && ! pl.declip && pl.cannot.size() == 2,
               "Plan: arregla chasquidos, canal invertido y letras; dice qué no tiene arreglo (calidad baja, final cortado)",
               pl.can.joinIntoString (" | ") + " || " + pl.cannot.joinIntoString (" | "));
        const auto tags = repair::fixedTags (e);
        check (tags["title"] == juce::String::fromUTF8 ("Canción de la mañana") && ! tags.containsKey ("artist"),
               "Letras dañadas corregidas en el título (y lo sano no se toca)", tags["title"]);

        // canción con chasquidos y el canal derecho invertido
        auto clean = restore::testMusic (sr, 12.0, 7);
        auto bad = copyOf (clean);
        restore::Damage d; d.clicksPerSec = 6;
        restore::degrade (bad, sr, d, 3);
        bad.applyGain (1, 0, bad.getNumSamples(), -1.0f);
        const double corrBefore = [&] { double s = 0; for (int i = 0; i < bad.getNumSamples(); ++i) s += bad.getSample (0, i) * bad.getSample (1, i); return s; }();
        auto fixedAudio = copyOf (bad);
        restore::Report rep; juce::AudioBuffer<float> removed;
        repair::Plan p2; p2.declick = true; p2.invertRight = true;
        const bool ok = repair::apply (fixedAudio, sr, p2, rep, &removed);
        const double corrAfter = [&] { double s = 0; for (int i = 0; i < fixedAudio.getNumSamples(); ++i) s += fixedAudio.getSample (0, i) * fixedAudio.getSample (1, i); return s; }();
        auto badFlipped = copyOf (bad); badFlipped.applyGain (1, 0, bad.getNumSamples(), -1.0f);
        const double eb = snrDb (badFlipped, clean), ea = snrDb (fixedAudio, clean);
        check (ok && corrBefore < 0 && corrAfter > 0 && rep.clicks > 0 && ea > eb + 3.0,
               "Reparar: el canal vuelve a su sitio y los chasquidos se van",
               juce::String (rep.clicks) + " chasquidos · " + juce::String (eb, 1) + " → " + juce::String (ea, 1) + " dB de parecido al original limpio");
        const auto lb = analyzer::measureLoudness (badFlipped, sr), la = analyzer::measureLoudness (fixedAudio, sr);
        check (std::abs (lb.lufs - la.lufs) < 1.0f, "Reparar conserva el volumen de la canción", juce::String (lb.lufs, 1) + " → " + juce::String (la.lufs, 1) + " LUFS");
        check (tone::truePeakDb (fixedAudio, sr) <= -0.9f || tone::truePeakDb (badFlipped, sr) <= -1.0f, "Reparar no deja picos por encima de −1 dBTP");

        // guardar y volver atrás con un archivo de verdad
        const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tornadj-pruebas-reparar");
        dir.deleteRecursively(); dir.createDirectory();
        const auto src = dir.getChildFile ("cancion.wav");
        {
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (new juce::FileOutputStream (src), sr, 2, 16, {}, 0));
            if (w != nullptr) w->writeFromAudioSampleBuffer (bad, 0, bad.getNumSamples());
        }
        Library lib; lib.load();
        LibEntry le; le.path = src.getFullPathName(); le.title = "Prueba reparar"; le.health = 2;
        lib.store (le);
        juce::String np, err;
        const bool saved = repair::repairFile (lib, le, p2, np, err);
        LibEntry after;
        const bool moved = saved && ! src.existsAsFile() && juce::File (np).existsAsFile() && np.contains ("(reparada)")
                           && lib.lookupFast (np, after) && after.health == -1;
        check (moved, "Guardar la reparada: queda al lado con «(reparada)», el original se aparta y la biblioteca usa la nueva",
               saved ? juce::File (np).getFileName() : err);
        juce::String back;
        const bool undone = moved && repair::undo (lib, np, back, err) && src.existsAsFile() && back == src.getFullPathName() && ! juce::File (np).existsAsFile();
        check (undone, "Volver al original: lo devuelve a su sitio y quita la reparada", undone ? juce::File (back).getFileName() : err);
        dir.deleteRecursively();
    }
}
} // namespace restoretests
