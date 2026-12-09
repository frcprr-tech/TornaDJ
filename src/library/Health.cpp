// TornaDJ — revisión de la salud de las canciones. AGPLv3.
#include "Health.h"
#include "../engine/Restore.h"
#include "../engine/FFmpeg.h"
#include <juce_dsp/juce_dsp.h>
#include <cmath>
#include <unordered_map>

namespace torna::health
{
namespace
{
juce::String U (const char* s) { return juce::String::fromUTF8 (s); }

double dbOf (double meanSquare) { return 10.0 * std::log10 (meanSquare + 1.0e-12); }

void add (Report& r, Issue::Kind k, int sev, double at, const juce::String& text, bool fix = false)
{
    Issue i; i.kind = k; i.severity = sev; i.at = at; i.text = text; i.fixableOnPlay = fix;
    r.issues.push_back (i);
}
} // namespace

juce::String timeText (double s)
{
    if (s < 0) return {};
    const int t = (int) s;
    return juce::String (t / 60) + ":" + juce::String (t % 60).paddedLeft ('0', 2);
}

juce::String Report::summary() const
{
    if (issues.empty()) return U ("Sana");
    if (level() == 0)
    {
        // sana, con avisos menores (datos incompletos, cosas que se corrigen al sonar)
        juce::StringArray parts;
        for (const auto& i : issues) parts.add (i.text);
        return U ("Sana · ") + parts.joinIntoString (" · ");
    }
    juce::StringArray parts;
    for (const auto& i : issues) parts.add (i.text + (i.at >= 0 ? U (" (") + timeText (i.at) + ")" : juce::String()));
    return parts.joinIntoString (" · ");
}

Report analyse (const juce::AudioBuffer<float>& audio, double sr, const juce::StringArray& decodeErrors, double headerSeconds)
{
    Report r;
    const int n = audio.getNumSamples();
    if (n <= 0 || sr <= 0)
    {
        add (r, Issue::Decode, 2, -1, U ("No se pudo leer el sonido"));
        return r;
    }
    const float* L = audio.getReadPointer (0);
    const float* R = audio.getReadPointer (audio.getNumChannels() > 1 ? 1 : 0);
    const double secs = n / sr;

    // 1) el archivo en sí
    if (! decodeErrors.isEmpty())
        add (r, Issue::Decode, decodeErrors.size() >= 3 ? 2 : 1, -1,
             U ("El archivo tiene ") + juce::String (decodeErrors.size()) + (decodeErrors.size() == 1 ? U (" error al leerlo") : U (" errores al leerlo"))
             + U (" (partes dañadas: suenan cortes o chasquidos)"));
    if (headerSeconds > 0 && secs < headerSeconds - 2.0)
        add (r, Issue::Truncated, 2, secs, U ("Le faltan ") + juce::String ((int) (headerSeconds - secs)) + U (" s: la descarga o la copia quedó incompleta"));
    if (sr < 32000)
        add (r, Issue::LowRate, 1, -1, U ("Calidad de teléfono (") + juce::String ((int) sr) + U (" Hz)"));

    // 2) energía cada 20 ms (los dos canales y su suma)
    const int hop = juce::jmax (1, (int) (sr * 0.02));
    const int frames = n / hop;
    std::vector<float> dbM ((size_t) frames), dbL ((size_t) frames), dbR ((size_t) frames);
    double sumL = 0, sumR = 0, eL = 0, eR = 0, cross = 0;
    for (int f = 0; f < frames; ++f)
    {
        double sm = 0, sl = 0, sR = 0;
        for (int i = f * hop, e = i + hop; i < e; ++i)
        {
            const double l = L[i], rr = R[i];
            sl += l * l; sR += rr * rr; sm += 0.5 * (l * l + rr * rr);   // energía de los dos (un canal invertido no se anula)
            sumL += l; sumR += rr; cross += l * rr;
        }
        eL += sl; eR += sR;
        dbM[(size_t) f] = (float) dbOf (sm / hop); dbL[(size_t) f] = (float) dbOf (sl / hop); dbR[(size_t) f] = (float) dbOf (sR / hop);
    }
    int first = 0, last = frames - 1;
    while (first < frames && dbM[(size_t) first] < -50) ++first;
    while (last > first && dbM[(size_t) last] < -50) --last;
    if (first >= frames) { add (r, Issue::Dropout, 2, -1, U ("No tiene sonido")); return r; }

    // 3) canales: uno mudo, o uno al revés (suena hueco y en mono desaparece la voz)
    {
        const double dL = dbOf (eL / n), dR = dbOf (eR / n);
        if (std::abs (dL - dR) > 30.0 && juce::jmax (dL, dR) > -40.0)
            add (r, Issue::ChannelMute, 2, -1, dL < dR ? U ("No suena el canal izquierdo") : U ("No suena el canal derecho"));
        const double corr = cross / std::sqrt (eL * eR + 1.0e-12);
        if (corr < -0.6 && std::abs (dL - dR) < 6.0)
        {
            add (r, Issue::ChannelInverted, 1, -1, U ("Un canal está invertido (suena hueco); TornaDJ lo corrige al sonar"), true);
            r.invertChannel = true;
        }
        r.dcL = (float) (sumL / n); r.dcR = (float) (sumR / n);
        if (std::abs (r.dcL) > 0.01f || std::abs (r.dcR) > 0.01f)
            add (r, Issue::DcOffset, 1, -1, U ("Desvío de corriente continua; TornaDJ lo corrige al sonar"), true);
    }

    // 4) silencios digitales a mitad de canción (ceros exactos: típicos de un ripeo o una descarga fallida)
    {
        const int from = (int) ((first + 50) * (juce::int64) hop), to = (int) ((juce::int64) juce::jmax (0, last - 50) * hop);
        int found = 0; double firstAt = -1, longest = 0;
        for (int i = from; i < to;)
        {
            if (std::abs (L[i]) > 1.0e-5f || std::abs (R[i]) > 1.0e-5f) { ++i; continue; }
            int e = i;
            while (e < to && std::abs (L[e]) <= 1.0e-5f && std::abs (R[e]) <= 1.0e-5f) ++e;
            const double len = (e - i) / sr;
            if (len >= 0.06)
            {
                // ¿cortado de golpe? lo de antes sonaba fuerte (no es un final de frase que se apaga)
                const int fb = juce::jmax (0, i / hop - 3);
                if (dbM[(size_t) fb] > -35.0f)
                {
                    ++found; longest = juce::jmax (longest, len);
                    if (firstAt < 0) firstAt = i / sr;
                }
            }
            i = e;
        }
        if (found > 0)
            add (r, Issue::Dropout, found >= 2 || longest >= 0.2 ? 2 : 1, firstAt,
                 found == 1 ? U ("Un silencio que no debería estar (") + juce::String (longest, 1) + " s)"
                            : juce::String (found) + U (" silencios que no deberían estar"));
    }

    // 5) bajones bruscos de volumen que vuelven de golpe (no los cortes musicales con fundido)
    {
        // en bloques de 100 ms
        const int k = 5, blocks = frames / k;
        std::vector<float> b ((size_t) blocks);
        for (int q = 0; q < blocks; ++q) { double s = 0; for (int j = 0; j < k; ++j) s += std::pow (10.0, dbM[(size_t) (q * k + j)] / 10.0); b[(size_t) q] = (float) dbOf (s / k); }
        int found = 0; double firstAt = -1;
        for (int q = first / k + 30; q < last / k - 30; ++q)
        {
            if (b[(size_t) q - 1] < -25.0f || b[(size_t) q - 1] - b[(size_t) q] < 24.0f || b[(size_t) q] < -70.0f) continue;   // los ceros ya los vio el punto 4
            int e = q; while (e < blocks && e - q < 25 && b[(size_t) e] < b[(size_t) q - 1] - 18.0f) ++e;
            if (e - q >= 2 && e - q < 25 && b[(size_t) e] > b[(size_t) q - 1] - 6.0f)
            {
                ++found; if (firstAt < 0) firstAt = q * k * hop / sr;
                q = e;
            }
        }
        if (found > 0)
            add (r, Issue::LevelDrop, 1, firstAt, found == 1 ? U ("Un bajón brusco de volumen") : juce::String (found) + U (" bajones bruscos de volumen"));
    }

    // 6) saturación: tramos de muestras pegadas al máximo
    {
        int runs = 0; double firstAt = -1;
        for (const float* ch : { L, R })
            for (int i = 0; i < n;)
            {
                if (std::abs (ch[i]) < 0.995f) { ++i; continue; }
                int e = i; while (e < n && std::abs (ch[e]) >= 0.995f && (ch[e] > 0) == (ch[i] > 0)) ++e;
                if (e - i >= 4) { ++runs; if (firstAt < 0) firstAt = i / sr; }
                i = e + 1;
            }
        const double perMin = runs / juce::jmax (0.5, secs / 60.0);
        if (perMin >= 60.0) add (r, Issue::Clipping, 1, firstAt, U ("Grabada saturada: distorsiona en los golpes fuertes"));
    }

    // 7) chasquidos (CD rayado, vinilo, descarga con errores): saltos aislados mucho mayores que lo normal
    {
        int clicks = 0, lastClick = -1000000; double firstAt = -1;
        std::vector<float> mid ((size_t) n);
        // con un canal invertido, L + R se anula (y los chasquidos con él): se mira L − R
        const float sgn = r.invertChannel ? -1.0f : 1.0f;
        for (int i = 0; i < n; ++i) mid[(size_t) i] = 0.5f * (L[i] + sgn * R[i]);
        double scale = 0;
        const int w = 1024;
        std::vector<float> d2 ((size_t) n, 0.0f);
        for (int i = 2; i < n; ++i) d2[(size_t) i] = std::abs (mid[(size_t) i] - 2.0f * mid[(size_t) i - 1] + mid[(size_t) i - 2]);
        for (int i = 2; i < juce::jmin (n, w + 2); ++i) scale += d2[(size_t) i];
        for (int i = w + 2; i < n - 4; ++i)
        {
            scale += d2[(size_t) i] - d2[(size_t) i - w];
            const double avg = juce::jmax (1.0e-4, scale / w);
            const float v = d2[(size_t) i];
            if (v > 0.15f && v > 14.0 * avg && d2[(size_t) i - 3] < 4.0 * avg && d2[(size_t) i + 4] < 4.0 * avg
                && i - lastClick > (int) (sr * 0.01))   // un chasquido cuenta una vez (la suma móvil no se salta muestras)
            {
                ++clicks; lastClick = i; if (firstAt < 0) firstAt = i / sr;
            }
        }
        double perMin = clicks / juce::jmax (0.5, secs / 60.0);
        // Esta primera cuenta es rápida pero confunde golpes de la música (púas, platillos) con chasquidos. Si da
        // muchos, se confirma con el mismo detector que usa «Restaurar» (modelo AR y «suelo de la música»): así la
        // revisión y la reparación dicen lo mismo, y una canción sana o ya reparada no sale como rayada.
        if (perMin >= 20.0)
        {
            const auto gaps = restore::findClicks (audio, sr, 40.0f, 3.0f, false);
            perMin = (double) gaps.size() / juce::jmax (0.5, secs / 60.0);
            firstAt = gaps.empty() ? -1.0 : gaps.front().first / sr;
        }
        if (perMin >= 20.0)
            add (r, Issue::Clicks, perMin >= 120.0 ? 2 : 1, firstAt,
                 juce::String ((int) perMin) + U (" chasquidos por minuto (rayada o con errores): «Restaurar» los quita"));
    }

    // 8) saltos de CD: el mismo trozo de 1/75 s repetido exacto (solo se nota en WAV/FLAC; tras el MP3 ya no)
    {
        const int blk = juce::jmax (64, (int) std::lround (sr / 75.0));
        int repeats = 0; double firstAt = -1;
        auto hashOf = [&] (int s0)
        {
            juce::uint64 h = 1469598103934665603ULL; double e = 0;
            for (int i = s0; i < s0 + blk; ++i) { juce::uint32 bits; std::memcpy (&bits, &L[i], 4); h = (h ^ bits) * 1099511628211ULL; e += (double) L[i] * L[i]; }
            return std::make_pair (h, e);
        };
        juce::uint64 prev = 0;
        for (int s0 = 0; s0 + blk <= n; s0 += blk)
        {
            const auto [h, e] = hashOf (s0);
            if (h == prev && e > 1.0e-3 * blk * 1.0e-3) { ++repeats; if (firstAt < 0) firstAt = s0 / sr; }
            prev = h;
        }
        if (repeats >= 3) add (r, Issue::Skips, 2, firstAt, U ("Salta como un CD rayado (") + juce::String (repeats) + U (" trozos repetidos)"));
    }

    // 9) agudos cortados en seco: calidad muy comprimida («gangosa»), aunque el archivo diga 320 kbps
    {
        constexpr int order = 13, fftN = 1 << order;
        if (n > fftN * 4)
        {
            juce::dsp::FFT fft (order);
            std::vector<double> acc ((size_t) fftN / 2, 0.0);
            std::vector<float> buf ((size_t) fftN * 2);
            int used = 0;
            for (int w = 0; w < 48; ++w)
            {
                const int s0 = (int) ((juce::int64) (n - fftN) * (w + 1) / 50);
                if (dbM[(size_t) juce::jmin (frames - 1, s0 / hop)] < -30.0f) continue;   // solo partes con música
                for (int i = 0; i < fftN; ++i)
                {
                    const float win = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * i / (fftN - 1));
                    buf[(size_t) i] = 0.5f * (L[s0 + i] + R[s0 + i]) * win;
                }
                std::fill (buf.begin() + fftN, buf.end(), 0.0f);
                fft.performFrequencyOnlyForwardTransform (buf.data());
                for (int b = 0; b < fftN / 2; ++b) acc[(size_t) b] += (double) buf[(size_t) b] * buf[(size_t) b];
                ++used;
            }
            if (used >= 6)
            {
                const double binHz = sr / fftN;
                auto bandDb = [&] (double f0, double f1)
                {
                    double s = 0; int c = 0;
                    for (int b = (int) (f0 / binHz); b <= (int) (f1 / binHz) && b < fftN / 2; ++b) { s += acc[(size_t) b]; ++c; }
                    return dbOf (s / juce::jmax (1, c) / used);
                };
                const double ref = bandDb (2000, 6000);
                // de arriba abajo: el primer tramo de 250 Hz con música es el corte; «en seco» si 1 kHz más
                // arriba ya cayó más de 25 dB (un disco antiguo pierde agudos poco a poco, no así)
                double cutoff = 0;
                for (double f = juce::jmin (21000.0, sr / 2 - 600); f > 4000; f -= 250)
                    if (bandDb (f, f + 250) > ref - 45.0) { cutoff = f + 250; break; }
                r.cutoffHz = cutoff;
                const bool brick = cutoff > 0 && cutoff < sr / 2 - 1500 && bandDb (cutoff - 1500, cutoff - 500) - bandDb (cutoff + 500, cutoff + 1500) > 30.0;
                r.brickwall = brick;
                if (brick && cutoff < 15500)
                    add (r, Issue::LowQuality, cutoff < 11000 ? 2 : 1, -1,
                         U ("Calidad baja: los agudos se cortan en ") + juce::String (cutoff / 1000.0, 1)
                         + (cutoff < 11000 ? U (" kHz (suena gangosa, como un MP3 de 64 kbps)") : U (" kHz (como un MP3 de 128 kbps o menos)")));
            }
        }
    }

    // 10) final de golpe a mitad de nota (descarga cortada aunque la cabecera no lo diga)
    {
        const int endF = frames - 1;
        if (endF > 10 && last >= endF - 1 && dbM[(size_t) endF] > -14.0f && dbM[(size_t) endF - 5] > -14.0f)
            add (r, Issue::Truncated, 1, secs, U ("Termina de golpe, sonando fuerte (¿descarga cortada?)"));
    }
    return r;
}

void checkLossless (Report& r, const juce::File& f)
{
    if (! f.hasFileExtension ("flac;wav;wave;aif;aiff;ape;wv")) return;
    if (! r.brickwall || r.cutoffHz <= 0 || r.cutoffHz > 20600) return;
    for (const auto& i : r.issues) if (i.kind == Issue::LowQuality) return;   // ya avisado como calidad baja
    add (r, Issue::FakeLossless, 1, -1,
         U ("Falso sin pérdida: dice ser ") + f.getFileExtension().substring (1).toUpperCase() + U (", pero los agudos se cortan en seco en ")
         + juce::String (r.cutoffHz / 1000.0, 1) + U (" kHz: viene de un MP3. Suena como el MP3 original y ocupa mucho más; si tienes otra copia, mejor esa."));
}

bool looksMojibake (const juce::String& s)
{
    // «Ã» o «Â» seguidos de otro carácter de la tabla latina: así quedan las tildes y la ñ mal convertidas
    for (int i = 0; i + 1 < s.length(); ++i)
    {
        const auto c = s[i], d = s[i + 1];
        if ((c == 0xC3 || c == 0xC2) && d >= 0x80 && d <= 0xFF) return true;
    }
    return false;
}

juce::String fixMojibake (const juce::String& s)
{
    if (! looksMojibake (s)) return s;
    // de vuelta a los bytes originales (Latin-1 / Windows-1252) y leídos como UTF-8
    static const juce::juce_wchar cp1252[32] = { 0x20AC, 0, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0, 0x017D, 0,
                                                0, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0, 0x017E, 0x0178 };
    juce::MemoryOutputStream bytes;
    for (auto c : s)
    {
        if (c < 0x100) { bytes.writeByte ((char) (unsigned char) c); continue; }
        int b = -1;
        for (int k = 0; k < 32; ++k) if (cp1252[k] == c) b = 0x80 + k;
        if (b < 0) return s;   // no era una conversión simple: mejor no tocar
        bytes.writeByte ((char) (unsigned char) b);
    }
    const auto& mb = bytes.getMemoryBlock();
    if (! juce::CharPointer_UTF8::isValidString ((const char*) mb.getData(), (int) mb.getSize())) return s;
    const auto fixed = juce::String::fromUTF8 ((const char*) mb.getData(), (int) mb.getSize());
    return fixed.isEmpty() || looksMojibake (fixed) ? s : fixed;
}

juce::String fileChecksum (const juce::File& f)
{
    // FNV-1a de 64 bits sobre todo el contenido (rápido; para notar cambios, no para seguridad)
    juce::FileInputStream in (f);
    if (! in.openedOk()) return {};
    juce::uint64 h = 1469598103934665603ULL;
    juce::HeapBlock<juce::uint8> buf (1 << 20);
    for (;;)
    {
        const int got = in.read (buf.getData(), 1 << 20);
        if (got <= 0) break;
        for (int i = 0; i < got; ++i) { h ^= buf[i]; h *= 1099511628211ULL; }
    }
    return juce::String::toHexString ((juce::int64) h) + ":" + juce::String (f.getSize());
}

void checkMetadata (Report& r, const juce::String& title, const juce::String& artist, const juce::String& genre, bool hasCover, const juce::String& fileName)
{
    for (const auto& t : { title, artist, genre, fileName })
        if (looksMojibake (t))
        {
            add (r, Issue::Mojibake, 0, -1, U ("Letras dañadas en los datos: «") + t + U ("» debería ser «") + fixMojibake (t)
                                            + U ("». Se arregla con Herramientas › Reparar letras dañadas en las etiquetas."));
            break;
        }
    juce::StringArray miss;
    const auto t = title.trim().toLowerCase();
    if (t.isEmpty() || t.startsWith ("track") || t.startsWith ("pista") || t.startsWith ("audio") || t.containsOnly ("0123456789 -_.")) miss.add (U ("título"));
    const auto a = artist.trim().toLowerCase();
    if (a.isEmpty() || a.contains ("desconocido") || a.contains ("unknown") || a == "various artists") miss.add (U ("artista"));
    if (genre.trim().isEmpty()) miss.add (U ("género"));
    if (! hasCover) miss.add (U ("portada"));
    if (fileName.containsChar ((juce::juce_wchar) 0xFFFD) || title.containsChar ((juce::juce_wchar) 0xFFFD) || artist.containsChar ((juce::juce_wchar) 0xFFFD))
        miss.add (U ("letras raras en el nombre"));
    if (! miss.isEmpty()) add (r, Issue::Metadata, 0, -1, U ("Datos incompletos: falta ") + miss.joinIntoString (", ") + U (" (usa «Identificar»)"));
}

juce::StringArray ffmpegErrors (const juce::File& file, int maxLines)
{
    juce::StringArray out;
    const auto exe = ffmpeg::tool ("ffmpeg");
    if (! exe.existsAsFile()) return out;
    juce::ChildProcess p;
    if (! p.start ({ exe.getFullPathName(), "-nostdin", "-v", "error", "-threads", "1", "-i", file.getFullPathName(), "-map", "0:a:0?", "-f", "null", "-" },
                   juce::ChildProcess::wantStdErr | juce::ChildProcess::wantStdOut))
        return out;
    const auto text = p.readAllProcessOutput();
    p.waitForProcessToFinish (120000);
    for (auto& l : juce::StringArray::fromLines (text))
        if (l.trim().isNotEmpty() && out.size() < maxLines) out.add (l.trim());
    return out;
}

void checkVideo (Report& r, const juce::File& file)
{
    const auto exe = ffmpeg::tool ("ffprobe");
    if (! exe.existsAsFile()) return;
    juce::ChildProcess p;
    if (! p.start ({ exe.getFullPathName(), "-v", "error", "-select_streams", "v:0", "-show_entries", "stream=width,height,codec_name,avg_frame_rate",
                     "-of", "csv=p=0", file.getFullPathName() }))
        return;
    const auto line = p.readAllProcessOutput().trim();
    p.waitForProcessToFinish (20000);
    juce::StringArray f; f.addTokens (line, ",", {});
    if (f.size() < 3) return;
    const int w = f[1].getIntValue(), h = f[2].getIntValue();
    if (h > 0 && h < 360)
        add (r, Issue::VideoLowRes, 1, -1, U ("Vídeo de poca resolución (") + juce::String (w) + "×" + juce::String (h) + U (": se verá borroso en un proyector)"));
    if (h > 900)
        add (r, Issue::VideoHeavy, 1, -1, U ("Vídeo ") + juce::String (h) + U ("p: pesado sin tarjeta gráfica; conviene prepararlo a 720p"));
}

juce::String encode (const Report& r)
{
    juce::Array<juce::var> arr;
    for (const auto& i : r.issues)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("k", (int) i.kind); o->setProperty ("s", i.severity); o->setProperty ("a", i.at); o->setProperty ("t", i.text);
        if (i.fixableOnPlay) o->setProperty ("f", true);
        arr.add (juce::var (o));
    }
    auto* root = new juce::DynamicObject();
    root->setProperty ("i", arr);
    if (r.invertChannel) root->setProperty ("inv", true);
    if (r.dcL != 0 || r.dcR != 0) { root->setProperty ("dl", r.dcL); root->setProperty ("dr", r.dcR); }
    if (r.cutoffHz > 0) root->setProperty ("c", r.cutoffHz);
    return juce::JSON::toString (juce::var (root), true);
}

Report decode (const juce::String& s)
{
    Report r;
    const auto v = juce::JSON::parse (s);
    if (auto* arr = v["i"].getArray())
        for (const auto& o : *arr)
        {
            Issue i; i.kind = (Issue::Kind) (int) o["k"]; i.severity = (int) o["s"]; i.at = (double) o["a"]; i.text = o["t"].toString();
            i.fixableOnPlay = (bool) o["f"];
            r.issues.push_back (i);
        }
    r.invertChannel = (bool) v["inv"];
    r.dcL = (float) (double) v["dl"]; r.dcR = (float) (double) v["dr"];
    r.cutoffHz = (double) v["c"];
    return r;
}
} // namespace torna::health
