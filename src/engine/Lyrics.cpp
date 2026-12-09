// TornaDJ — letras sincronizadas
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Lyrics.h"
#include <array>
#include <algorithm>
#include "../net/Http.h"
#include "../library/Library.h"

namespace torna
{
int Lyrics::lineAt (double t) const
{
    int lo = 0, hi = (int) lines.size() - 1, best = -1;
    while (lo <= hi)
    {
        const int mid = (lo + hi) / 2;
        if (lines[(size_t) mid].time <= t) { best = mid; lo = mid + 1; }
        else hi = mid - 1;
    }
    return best;
}

static int syllables (const juce::String& s)
{
    // grupos de vocales ≈ sílabas (bien para español, aceptable para inglés)
    int n = 0; bool inV = false;
    for (auto c : s.toLowerCase())
    {
        const bool v = juce::String (juce::CharPointer_UTF8 ("aeiouyáéíóúü")).containsChar (c);
        if (v && ! inV) ++n;
        inV = v;
    }
    return juce::jmax (1, n);
}

double Lyrics::charsForFraction (const juce::String& text, double frac)
{
    const int n = text.length();
    if (n == 0) return 0.0;
    if (frac <= 0.0) return 0.0;
    if (frac >= 1.0) return n;
    // peso de cada carácter: las vocales que empiezan sílaba pesan 1, el resto de letras un poco, espacios nada
    std::vector<double> w ((size_t) n, 0.0);
    const juce::String vowels (juce::CharPointer_UTF8 ("aeiouyáéíóúü"));
    bool inV = false;
    double total = 0;
    for (int k = 0; k < n; ++k)
    {
        const auto c = juce::CharacterFunctions::toLowerCase (text[k]);
        const bool v = vowels.containsChar (c);
        w[(size_t) k] = v && ! inV ? 1.0 : (juce::CharacterFunctions::isLetterOrDigit (c) ? 0.15 : 0.0);
        inV = v;
        total += w[(size_t) k];
    }
    if (total <= 0) return frac * n;
    const double target = frac * total;
    double acc = 0;
    for (int k = 0; k < n; ++k)
    {
        if (acc + w[(size_t) k] >= target) return k + (w[(size_t) k] > 0 ? (target - acc) / w[(size_t) k] : 0.0);
        acc += w[(size_t) k];
    }
    return n;
}

double Lyrics::sungFraction (int i, double t) const
{
    if (i < 0 || i >= (int) lines.size()) return 0.0;
    const auto& L = lines[(size_t) i];
    const double t0 = L.time;
    const double next = i + 1 < (int) lines.size() ? lines[(size_t) i + 1].time : t0 + 10.0;
    const int len = juce::jmax (1, L.text.length());
    if (t <= t0) return 0.0;
    if (! L.words.empty())
    {
        // por palabras: cada palabra se colorea a su tiempo, y avanza dentro de ella hasta la siguiente
        int k = -1;
        for (int w = 0; w < (int) L.words.size(); ++w) if (L.words[(size_t) w].time <= t) k = w;
        if (k < 0) return 0.0;
        const auto& W = L.words[(size_t) k];
        const int endChar = k + 1 < (int) L.words.size() ? L.words[(size_t) k + 1].charStart : len;
        const double wEnd = k + 1 < (int) L.words.size() ? L.words[(size_t) k + 1].time
                                                          : W.time + juce::jmax (0.25, (endChar - W.charStart) * 0.07);
        const double inWord = juce::jlimit (0.0, 1.0, (t - W.time) / juce::jmax (0.05, wEnd - W.time));
        return juce::jlimit (0.0, 1.0, (W.charStart + inWord * (endChar - W.charStart)) / len);
    }
    if (! L.sung.empty())
    {
        // siguiendo la voz: avanza solo mientras se canta (y se detiene en las pausas)
        const int k = (int) ((t - t0) / 0.02);
        return k >= (int) L.sung.size() ? 1.0 : (double) L.sung[(size_t) k];
    }
    // estimación: la línea se canta a unas 4,5 sílabas por segundo, sin estirarse hasta la siguiente
    const double gap = juce::jmax (0.3, next - t0);
    const double dur = juce::jlimit (0.6, gap * 0.95, syllables (L.text) / 4.5);
    return juce::jlimit (0.0, 1.0, (t - t0) / dur);
}

void Lyrics::analyseVoice (const int16_t* a, const int16_t* b, juce::int64 n, double sr, bool autoSync)
{
    // siempre desde los tiempos del archivo: repetir el análisis (stems rápidos → completos) no acumula
    for (auto& L : lines) { L.time = L.orig; for (auto& w : L.words) w.time = w.orig; L.sung.clear(); }
    autoShift = 0; linesSnapped = 0; voiceReliable = false; voiceAnalysed = false;
    if (a == nullptr || n <= 0 || sr <= 0 || lines.empty()) return;
    voiceAnalysed = true;
    constexpr double hop = 0.02;   // 20 ms
    const int win = juce::jmax (16, (int) (sr * hop));
    const int frames = (int) (n / win);
    if (frames < 50) return;
    // 1) energía de la voz (dB) cada 20 ms
    std::vector<float> db ((size_t) frames);
    for (int k = 0; k < frames; ++k)
    {
        const juce::int64 s0 = (juce::int64) k * win;
        double e = 0;
        for (int q = 0; q < win; ++q) { const double v = (a[s0 + q] + (b != nullptr ? b[s0 + q] : a[s0 + q])) * 0.5; e += v * v; }
        db[(size_t) k] = (float) (10.0 * std::log10 (e / win + 1.0));
    }
    // suavizado corto (60 ms): las consonantes no parten una palabra
    std::vector<float> sm ((size_t) frames);
    for (int k = 0; k < frames; ++k)
    {
        float acc = 0; int c = 0;
        for (int j = juce::jmax (0, k - 1); j <= juce::jmin (frames - 1, k + 1); ++j) { acc += db[(size_t) j]; ++c; }
        sm[(size_t) k] = acc / (float) c;
    }
    // 2) umbral de Otsu sobre el histograma: separa «se canta» de «no se canta» aunque la voz
    //    separada traiga algo de instrumentos (lo que pasaba con la separación rápida: todo parecía voz)
    float lo = 1e9f, hi = -1e9f;
    for (auto v : sm) { lo = juce::jmin (lo, v); hi = juce::jmax (hi, v); }
    if (hi - lo < 6.0f) return;   // casi plano: no hay voz que seguir
    constexpr int bins = 128;
    std::array<double, bins> hist {};
    for (auto v : sm) hist[(size_t) juce::jlimit (0, bins - 1, (int) ((v - lo) / (hi - lo) * (bins - 1)))] += 1.0;
    double total = frames, sumAll = 0, varAll = 0;
    for (int i = 0; i < bins; ++i) sumAll += i * hist[(size_t) i];
    const double meanAll = sumAll / total;
    for (int i = 0; i < bins; ++i) varAll += hist[(size_t) i] * (i - meanAll) * (i - meanAll);
    double wB = 0, sumB = 0, best = -1; int bestT = bins / 2;
    for (int t = 0; t < bins; ++t)
    {
        wB += hist[(size_t) t]; if (wB <= 0) continue;
        const double wF = total - wB; if (wF <= 0) break;
        sumB += t * hist[(size_t) t];
        const double mB = sumB / wB, mF = (sumAll - sumB) / wF;
        const double between = wB * wF * (mB - mF) * (mB - mF) / total;
        if (between > best) { best = between; bestT = t; }
    }
    const double separability = varAll > 0 ? best / varAll : 0.0;   // 0..1: cuánto se distinguen las dos clases
    if (separability < 0.45) return;   // voz y música mezcladas: mejor la estimación por sílabas que un barrido errático
    const float thr = lo + (hi - lo) * (float) bestT / (bins - 1);
    std::vector<uint8_t> on ((size_t) frames);
    for (int k = 0; k < frames; ++k) on[(size_t) k] = sm[(size_t) k] > thr ? 1 : 0;
    // huecos de menos de 140 ms dentro de una frase se rellenan; destellos de menos de 80 ms se quitan
    auto runs = [&] (uint8_t val, int maxLen)
    {
        for (int k = 0; k < frames;)
        {
            if (on[(size_t) k] != val) { ++k; continue; }
            int e = k; while (e < frames && on[(size_t) e] == val) ++e;
            if (e - k < maxLen && k > 0 && e < frames) for (int j = k; j < e; ++j) on[(size_t) j] = (uint8_t) (1 - val);
            k = e;
        }
    };
    runs (0, 7); runs (1, 4);
    voiceReliable = true;
    // comienzos de frase: voz que arranca tras al menos 200 ms de silencio. Pesan más cuanto más
    // largo es el silencio de antes (hasta 1 s): una línea nueva suele empezar tras una pausa larga,
    // y así una respiración en mitad de la frase no se confunde con el comienzo de la línea
    std::vector<int> starts;
    std::vector<float> startWeight;
    for (int k = 10; k < frames; ++k)
        if (on[(size_t) k] && ! on[(size_t) k - 1])
        {
            int q = 0;
            while (q < 50 && k - 1 - q >= 0 && ! on[(size_t) (k - 1 - q)]) ++q;
            if (q >= 10) { starts.push_back (k); startWeight.push_back (q / 50.0f); }
        }
    auto weightAt = [&] (double t) -> float
    {
        const auto it = std::lower_bound (starts.begin(), starts.end(), (int) std::lround (t / hop));
        return it != starts.end() && *it == (int) std::lround (t / hop) ? startWeight[(size_t) (it - starts.begin())] : 1.0f;
    };
    auto nearestStart = [&] (double t, double maxDist) -> double
    {
        double bestD = maxDist + 1, at = -1;
        const int kk = (int) (t / hop);
        auto it = std::lower_bound (starts.begin(), starts.end(), kk);
        for (auto j = (it == starts.begin() ? it : it - 1); j != starts.end() && j <= it + 1; ++j)
        {
            const double d = std::abs (*j * hop - t);
            if (d < bestD) { bestD = d; at = *j * hop; }
        }
        return bestD <= maxDist ? at : -1.0;
    };

    if (autoSync && offsetMs == 0 && ! starts.empty())   // si tú ya la ajustaste a mano ([offset:]), se respeta
    {
        // 3) desfase general: el que hace coincidir más líneas con un comienzo de frase (±4 s)
        auto score = [&] (double d)
        {
            double s = 0;
            for (const auto& L : lines)
            {
                if (L.text.isEmpty()) continue;
                const double near = nearestStart (L.orig + d, 0.25);
                if (near >= 0) s += (1.0 - std::abs (near - (L.orig + d)) / 0.25) * weightAt (near);
            }
            return s;
        };
        const double s0 = score (0.0);
        double bestD = 0, bestS = s0;
        // a igualdad (±3 %), el desfase más pequeño
        for (double d = -4.0; d <= 4.0001; d += 0.02)
        {
            const double v = score (d);
            if (v > bestS * 1.03 + 1e-9 || (v > bestS * 0.97 && std::abs (d) < std::abs (bestD) && v >= s0)) { if (v > bestS) bestS = v; bestD = d; }
        }
        int sung = 0; for (const auto& L : lines) if (L.text.isNotEmpty()) ++sung;
        // solo si mejora con claridad y encaja una buena parte de las líneas
        if (std::abs (bestD) >= 0.06 && bestS > s0 * 1.3 + 0.5 && bestS >= sung * 0.25)
        {
            autoShift = bestD;
            for (auto& L : lines) { L.time = juce::jmax (0.0, L.orig + bestD); for (auto& w : L.words) w.time = juce::jmax (0.0, w.orig + bestD); }
        }
        // 4) cada línea (sin marcas de palabra) se engancha al comienzo real del canto si está a menos de 0,4 s
        for (size_t i = 0; i < lines.size(); ++i)
        {
            auto& L = lines[i];
            if (L.text.isEmpty() || ! L.words.empty()) continue;
            const double near = nearestStart (L.time, 0.4);
            if (near < 0) continue;
            const double t = juce::jmax (0.0, near - 0.04);   // un pelín antes: se ve justo cuando se oye
            const double prev = i > 0 ? lines[i - 1].time + 0.3 : 0.0;
            const double next = i + 1 < lines.size() ? lines[i + 1].time - 0.3 : 1e9;
            if (t > prev && t < next && std::abs (t - L.time) > 0.03) { L.time = t; ++linesSnapped; }
        }
    }
    // 5) barrido: dentro de cada línea solo avanza mientras hay voz
    for (size_t i = 0; i < lines.size(); ++i)
    {
        auto& L = lines[i];
        if (! L.words.empty()) continue;
        const double t1 = i + 1 < lines.size() ? lines[i + 1].time : L.time + 10.0;
        const int k0 = (int) (L.time / hop);
        const int steps = (int) juce::jlimit (1.0, 1000.0, (t1 - L.time) / hop);
        float totalOn = 0;
        for (int k = 0; k < steps && k0 + k < frames; ++k) totalOn += on[(size_t) (k0 + k)];
        if (totalOn < 8) continue;   // no se oye voz en esa línea: estimación por sílabas
        float acc = 0;
        L.sung.resize ((size_t) steps);
        for (int k = 0; k < steps; ++k)
        {
            if (k0 + k < frames) acc += on[(size_t) (k0 + k)];
            L.sung[(size_t) k] = acc / totalOn;
        }
    }
}

bool Lyrics::saveOffset (const juce::String& path, int ms)
{
    const juce::File f (path);
    if (! f.existsAsFile()) return false;
    juce::StringArray out;
    bool done = false;
    for (auto& ln : juce::StringArray::fromLines (f.loadFileAsString()))
    {
        if (ln.trim().startsWithIgnoreCase ("[offset:")) { if (! done) out.add ("[offset:" + juce::String (ms) + "]"); done = true; continue; }
        out.add (ln);
    }
    if (! done) out.insert (0, "[offset:" + juce::String (ms) + "]");
    return f.replaceWithText (out.joinIntoString ("\n"), false, false, "\n");
}

static bool parseStamp (const juce::String& s, double& out)
{
    // mm:ss, mm:ss.xx, mm:ss:xx o h:mm:ss.xx
    const auto parts = juce::StringArray::fromTokens (s.replaceCharacter (',', '.'), ":", "");
    if (parts.size() < 2 || parts.size() > 3) return false;
    for (auto& p : parts) if (p.isEmpty() || ! p.containsOnly ("0123456789.")) return false;
    double v = 0;
    if (parts.size() == 2) v = parts[0].getIntValue() * 60.0 + parts[1].getDoubleValue();
    else if (parts[2].length() <= 3 && ! parts[1].contains ("."))   // mm:ss:xx (centésimas)
        v = parts[0].getIntValue() * 60.0 + parts[1].getIntValue() + parts[2].getIntValue() / std::pow (10.0, parts[2].length());
    else v = parts[0].getIntValue() * 3600.0 + parts[1].getIntValue() * 60.0 + parts[2].getDoubleValue();
    out = v;
    return true;
}

Lyrics::Ptr Lyrics::parse (const juce::String& lrc)
{
    Ptr l = new Lyrics();
    double offset = 0;
    for (auto raw : juce::StringArray::fromLines (lrc))
    {
        auto line = raw.trim();
        std::vector<double> times;
        while (line.startsWithChar ('['))
        {
            const int close = line.indexOfChar (']');
            if (close < 0) break;
            const auto tag = line.substring (1, close);
            double t;
            if (parseStamp (tag, t)) times.push_back (t);
            else if (tag.startsWithIgnoreCase ("offset:")) offset = tag.fromFirstOccurrenceOf (":", false, false).trim().getIntValue() / 1000.0;
            line = line.substring (close + 1).trimStart();
        }
        if (times.empty()) continue;
        // marcas de palabra <mm:ss.xx> del formato LRC extendido: se guardan aparte
        juce::String text;
        std::vector<Word> words;
        for (int i = 0; i < line.length();)
        {
            if (line[i] == '<')
            {
                const int c = line.indexOfChar (i, '>');
                double t;
                if (c > i && parseStamp (line.substring (i + 1, c), t)) { words.push_back ({ t, text.length() }); i = c + 1; continue; }
            }
            text += line[i++];
        }
        const int lead = text.length() - text.trimStart().length();
        text = text.trim();
        for (auto& w : words) w.charStart = juce::jlimit (0, text.length(), w.charStart - lead);
        for (auto t : times)
        {
            Line ln; ln.time = t; ln.text = text;
            if (times.size() == 1) ln.words = words;
            l->lines.push_back (ln);
        }
    }
    // en LRC, offset positivo adelanta la letra
    for (auto& ln : l->lines)
    {
        ln.time = ln.orig = juce::jmax (0.0, ln.time - offset);
        for (auto& w : ln.words) w.time = w.orig = juce::jmax (0.0, w.time - offset);
    }
    l->offsetMs = (int) std::lround (offset * 1000.0);
    std::stable_sort (l->lines.begin(), l->lines.end(), [] (const Line& a, const Line& b) { return a.time < b.time; });
    if (l->lines.empty()) return nullptr;
    return l;
}

juce::File Lyrics::folder() { return Library::dataDirectory().getChildFile ("letras"); }

juce::File Lyrics::cachedFileFor (const juce::File& audio)
{
    const auto key = juce::String::toHexString ((juce::int64) audio.getFullPathName().hashCode64());
    return folder().getChildFile (audio.getFileNameWithoutExtension().retainCharacters (
               "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 -_").substring (0, 60) + "-" + key + ".lrc");
}

bool Lyrics::existsFor (const juce::File& audio)
{
    return audio.withFileExtension ("lrc").existsAsFile() || audio.withFileExtension ("LRC").existsAsFile() || cachedFileFor (audio).existsAsFile();
}

Lyrics::Ptr Lyrics::findFor (const juce::File& audio)
{
    juce::Array<juce::File> candidates { audio.withFileExtension ("lrc"), audio.withFileExtension ("LRC"), cachedFileFor (audio) };
    for (auto& f : candidates)
        if (f.existsAsFile() && f.getSize() < 512 * 1024)
            if (auto l = parse (f.loadFileAsString())) { l->source = f.getFullPathName(); return l; }
    return nullptr;
}

Lyrics::Ptr Lyrics::download (const juce::File& audio, const juce::String& artist, const juce::String& title, double duration,
                              juce::String& error)
{
    if (title.trim().isEmpty()) { error = juce::String::fromUTF8 ("la canción no tiene título (edita sus etiquetas)"); return nullptr; }
    auto query = [&] (const juce::String& endpoint, bool withDuration) -> juce::var
    {
        juce::String url = "https://lrclib.net/api/" + endpoint + "?";
        if (endpoint == "get")
        {
            url << "artist_name=" << net::encode (artist) << "&track_name=" << net::encode (title);
            if (withDuration && duration > 0) url << "&duration=" << juce::String ((int) std::lround (duration));
        }
        else url << "q=" << net::encode ((artist + " " + title).trim());
        const auto res = net::get (url, {}, 12);
        if (res.status == 0) { error = juce::String::fromUTF8 ("sin conexión con LRCLIB") ; return {}; }
        if (res.status == 404) { error = juce::String::fromUTF8 ("LRCLIB no tiene esta canción"); return {}; }
        return res.json();
    };
    juce::String synced;
    auto take = [&] (const juce::var& v) { const auto s = v["syncedLyrics"].toString(); if (s.isNotEmpty() && synced.isEmpty()) synced = s; };
    take (query ("get", true));
    if (synced.isEmpty() && error != juce::String::fromUTF8 ("sin conexión con LRCLIB"))
    {
        const auto list = query ("search", false);
        if (auto* arr = list.getArray())
            for (auto& v : *arr)
            {
                const double d = v["duration"];
                if (duration <= 0 || d <= 0 || std::abs (d - duration) < 4.0) take (v);
            }
    }
    if (synced.isEmpty()) { if (error.isEmpty()) error = juce::String::fromUTF8 ("no hay letra sincronizada para esta canción"); return nullptr; }
    auto l = parse (synced);
    if (l == nullptr) { error = juce::String::fromUTF8 ("la letra descargada no es válida"); return nullptr; }
    folder().createDirectory();
    cachedFileFor (audio).replaceWithText (synced);
    l->source = "LRCLIB";
    error.clear();
    return l;
}
} // namespace torna
