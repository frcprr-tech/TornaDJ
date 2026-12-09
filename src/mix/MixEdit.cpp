// TornaDJ — grabación editable
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "MixEdit.h"

namespace torna::mixedit
{
void SessionLog::begin (const juce::File& wav)
{
    const auto f = fileFor (wav);
    f.deleteFile();
    out = std::make_unique<juce::FileOutputStream> (f);
    if (! out->openedOk()) { out.reset(); return; }
    known.clear();
    *out << "TORNADJ-SESION 1\n";
}

void SessionLog::add (double t, const std::array<DeckSnap, kNumDecks>& d, const juce::StringArray& paths)
{
    if (out == nullptr) return;
    for (int i = 0; i < paths.size(); ++i)
        if (paths[i].isNotEmpty() && ! known.contains (paths[i])) { known.add (paths[i]); *out << "P\t" << known.size() - 1 << "\t" << paths[i] << "\n"; }
    juce::String line;
    line << "S\t" << juce::String (t, 3);
    for (int k = 0; k < kNumDecks; ++k)
    {
        const auto& s = d[(size_t) k];
        const int idx = k < paths.size() && paths[k].isNotEmpty() ? known.indexOf (paths[k]) : -1;
        line << "\t" << idx << "," << juce::String (s.pos, 3) << "," << (s.playing ? 1 : 0) << "," << juce::String (s.tempo, 5)
             << "," << juce::String (s.bpm, 3) << "," << juce::String (s.firstBeat, 4) << "," << juce::String (s.gain, 3);
    }
    *out << line << "\n";
}

void SessionLog::end() { if (out != nullptr) out->flush(); out.reset(); }

bool SessionLog::load (const juce::File& wav, std::vector<Snap>& snaps, juce::StringArray& paths)
{
    const auto f = fileFor (wav);
    if (! f.existsAsFile()) return false;
    juce::FileInputStream in (f);
    if (! in.openedOk() || in.readNextLine() != "TORNADJ-SESION 1") return false;
    while (! in.isExhausted())
    {
        const auto line = in.readNextLine();
        const auto parts = juce::StringArray::fromTokens (line, "\t", "");
        if (parts.size() >= 3 && parts[0] == "P") { const int i = parts[1].getIntValue(); while (paths.size() <= i) paths.add ({}); paths.set (i, parts[2]); }
        else if (parts.size() >= 2 && parts[0] == "S")
        {
            Snap s; s.t = parts[1].getDoubleValue();
            for (int k = 0; k < kNumDecks && k + 2 < parts.size(); ++k)
            {
                const auto v = juce::StringArray::fromTokens (parts[k + 2], ",", "");
                if (v.size() < 7) continue;
                auto& d = s.d[(size_t) k];
                d.path = v[0].getIntValue(); d.pos = v[1].getDoubleValue(); d.playing = v[2].getIntValue() != 0;
                d.tempo = v[3].getDoubleValue(); d.bpm = v[4].getDoubleValue(); d.firstBeat = v[5].getDoubleValue(); d.gain = (float) v[6].getDoubleValue();
            }
            snaps.push_back (s);
        }
    }
    return ! snaps.empty();
}

// ------------------------------------------------------------------------------------------------
void analyse (const std::vector<Snap>& snaps, std::vector<Segment>& segs, std::vector<Transition>& trans)
{
    segs.clear(); trans.clear();
    auto audible = [] (const DeckSnap& d) { return d.playing && d.path >= 0 && d.gain > 0.05f; };
    int cur = -1; double curStart = 0;
    Transition open; bool inMix = false;
    for (const auto& s : snaps)
    {
        // la que más se oye
        int best = -1; float g = 0; int count = 0;
        for (auto& d : s.d) if (audible (d)) { ++count; if (d.gain > g) { g = d.gain; best = d.path; } }
        if (best != cur)
        {
            if (cur >= 0) segs.push_back ({ cur, curStart, s.t });
            cur = best; curStart = s.t;
        }
        // dos canciones distintas sonando a la vez = una mezcla
        std::vector<int> playingPaths;
        for (auto& d : s.d) if (audible (d) && std::find (playingPaths.begin(), playingPaths.end(), d.path) == playingPaths.end()) playingPaths.push_back (d.path);
        if (playingPaths.size() >= 2 && ! inMix) { inMix = true; open = {}; open.start = s.t; open.fromPath = cur; }
        if (playingPaths.size() < 2 && inMix)
        {
            inMix = false; open.end = s.t; open.toPath = best;
            if (open.fromPath >= 0 && open.toPath >= 0 && open.fromPath != open.toPath && open.end - open.start > 0.3)
            { open.index = (int) trans.size(); trans.push_back (open); }
        }
    }
    if (cur >= 0 && ! snaps.empty()) segs.push_back ({ cur, curStart, snaps.back().t });
}

double barTime (const std::vector<Snap>& snaps, int path, double near, bool before)
{
    // el instante del registro más cercano en el que esa canción sonaba, y su rejilla
    const Snap* ref = nullptr; int deck = -1; double bestDist = 1.0e9;
    for (const auto& s : snaps)
        for (int k = 0; k < kNumDecks; ++k)
            if (s.d[(size_t) k].path == path && s.d[(size_t) k].playing && s.d[(size_t) k].bpm > 0 && std::abs (s.t - near) < bestDist)
            { bestDist = std::abs (s.t - near); ref = &s; deck = k; }
    if (ref == nullptr) return -1;
    const auto& d = ref->d[(size_t) deck];
    const double bar = 4.0 * 60.0 / d.bpm;                                  // segundos de canción
    const double posNear = d.pos + (near - ref->t) * d.tempo;              // dónde iba la canción en «near»
    const double k = before ? std::floor ((posNear - d.firstBeat) / bar) : std::ceil ((posNear - d.firstBeat) / bar);
    const double posBar = d.firstBeat + k * bar;
    return ref->t + (posBar - d.pos) / juce::jmax (0.05, d.tempo);
}

// ------------------------------------------------------------------------------------------------
double Project::outputSeconds() const
{
    juce::int64 n = 0; for (auto& p : pieces) n += p.to - p.from;
    return (double) n / sampleRate;
}

double Project::mapTime (double t) const
{
    const auto s = (juce::int64) (t * sampleRate);
    juce::int64 acc = 0;
    for (auto& p : pieces)
    {
        if (s >= p.from && s < p.to) return (double) (acc + s - p.from) / sampleRate;
        acc += p.to - p.from;
    }
    return -1;
}

bool open (const juce::File& wav, Project& p, juce::String& error)
{
    juce::AudioFormatManager fm; fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (wav));
    if (r == nullptr) { error = juce::String::fromUTF8 ("no se puede abrir la grabación"); return false; }
    p.recording = wav; p.sampleRate = r->sampleRate; p.length = r->lengthInSamples;
    p.pieces = { { 0, p.length } };
    p.undo.clear();
    return true;
}

void cut (Project& p, double from, double to)
{
    if (to <= from) return;
    p.undo.push_back (p.pieces);
    const auto a = (juce::int64) (from * p.sampleRate), b = (juce::int64) (to * p.sampleRate);
    std::vector<Piece> out;
    for (auto& pc : p.pieces)
    {
        if (pc.to <= a || pc.from >= b) { out.push_back (pc); continue; }
        if (pc.from < a) out.push_back ({ pc.from, a });
        if (pc.to > b) out.push_back ({ b, pc.to });
    }
    p.pieces = out;
}

bool fixTransition (Project& p, const std::vector<Snap>& snaps, const Transition& t, juce::String& error)
{
    // la que sale termina en el último compás antes de que empezara el choque;
    // la que entra empieza en el primer compás después de que terminara
    const double out = barTime (snaps, t.fromPath, t.start, true);
    const double in = barTime (snaps, t.toPath, t.end, false);
    if (out < 0 || in < 0) { error = juce::String::fromUTF8 ("faltan los datos de tempo de alguna de las dos canciones"); return false; }
    if (in <= out) { error = juce::String::fromUTF8 ("la mezcla es demasiado corta para arreglarla"); return false; }
    cut (p, out, in);
    return true;
}

bool render (const Project& p, const juce::File& outFile, bool flac, std::function<void (float)> progress, juce::String& error, double xfSeconds)
{
    juce::AudioFormatManager fm; fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (p.recording));
    if (r == nullptr) { error = juce::String::fromUTF8 ("no se puede abrir la grabación"); return false; }
    outFile.deleteFile();
    std::unique_ptr<juce::OutputStream> os (outFile.createOutputStream());
    juce::WavAudioFormat wav; juce::FlacAudioFormat fl;
    juce::AudioFormat& fmt = flac ? (juce::AudioFormat&) fl : (juce::AudioFormat&) wav;
    const int ch = (int) juce::jmax (1u, r->numChannels);
    std::unique_ptr<juce::AudioFormatWriter> w (os != nullptr ? fmt.createWriterFor (os.get(), r->sampleRate, (unsigned) ch, 24, {}, flac ? 5 : 0) : nullptr);
    if (w == nullptr) { error = juce::String::fromUTF8 ("no se puede escribir ") + outFile.getFileName(); return false; }
    os.release();
    const int xf = juce::jmax (1, (int) (xfSeconds * r->sampleRate));
    const int chunk = 65536;
    juce::AudioBuffer<float> buf (ch, chunk), tail (ch, xf), head (ch, xf);
    juce::int64 done = 0, total = 0; for (auto& pc : p.pieces) total += pc.to - pc.from;
    bool haveTail = false;
    for (size_t i = 0; i < p.pieces.size(); ++i)
    {
        const auto pc = p.pieces[i];
        const bool lastPiece = i + 1 == p.pieces.size();
        juce::int64 pos = pc.from;
        // fundido con el final del trozo anterior (potencia constante)
        if (haveTail)
        {
            r->read (&head, 0, xf, pos, true, true);
            for (int c = 0; c < ch; ++c)
                for (int s = 0; s < xf; ++s)
                {
                    const float x = (float) s / (float) xf;
                    head.setSample (c, s, tail.getSample (c, s) * std::cos (x * kPi * 0.5f) + head.getSample (c, s) * std::sin (x * kPi * 0.5f));
                }
            w->writeFromAudioSampleBuffer (head, 0, xf);
            pos += xf;
        }
        const juce::int64 end = lastPiece ? pc.to : juce::jmax (pos, pc.to - xf);
        while (pos < end)
        {
            const int n = (int) juce::jmin<juce::int64> (chunk, end - pos);
            r->read (&buf, 0, n, pos, true, true);
            w->writeFromAudioSampleBuffer (buf, 0, n);
            pos += n; done += n;
            if (progress) progress ((float) done / (float) juce::jmax<juce::int64> (1, total));
        }
        haveTail = ! lastPiece;
        if (haveTail) r->read (&tail, 0, xf, pc.to - xf, true, true);
    }
    return true;
}
bool readOriginal (const Project& p, double from, double length, juce::AudioBuffer<float>& out, juce::String& error)
{
    juce::AudioFormatManager fm; fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (p.recording));
    if (r == nullptr) { error = juce::String::fromUTF8 ("no se puede abrir la grabación"); return false; }
    const juce::int64 s0 = juce::jlimit<juce::int64> (0, r->lengthInSamples, (juce::int64) (from * r->sampleRate));
    const juce::int64 n = juce::jlimit<juce::int64> (0, r->lengthInSamples - s0, (juce::int64) (length * r->sampleRate));
    if (n <= 0) { error = juce::String::fromUTF8 ("tramo vacío"); return false; }
    out.setSize (2, (int) n);
    r->read (&out, 0, (int) n, s0, true, true);
    if (r->numChannels == 1) out.copyFrom (1, 0, out, 0, 0, (int) n);
    return true;
}

double mapTimeNear (const Project& p, double t, bool forward)
{
    const double m = p.mapTime (t);
    if (m >= 0) return m;
    const auto s = (juce::int64) (t * p.sampleRate);
    juce::int64 acc = 0;
    double best = -1;
    for (auto& pc : p.pieces)
    {
        if (forward && pc.from >= s) return (double) acc / p.sampleRate;
        if (! forward && pc.to <= s) best = (double) (acc + (pc.to - pc.from)) / p.sampleRate;
        acc += pc.to - pc.from;
    }
    return forward ? (double) acc / p.sampleRate : juce::jmax (0.0, best);
}

bool renderSection (const Project& p, double outStart, double outLength, juce::AudioBuffer<float>& out, juce::String& error, double xfSeconds)
{
    juce::AudioFormatManager fm; fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (p.recording));
    if (r == nullptr) { error = juce::String::fromUTF8 ("no se puede abrir la grabación"); return false; }
    // los trozos que caen dentro de la ventana pedida (en muestras del resultado)
    const juce::int64 S = (juce::int64) (juce::jmax (0.0, outStart) * r->sampleRate), E = S + (juce::int64) (outLength * r->sampleRate);
    std::vector<Piece> sub;
    juce::int64 acc = 0;
    for (auto& pc : p.pieces)
    {
        const juce::int64 len = pc.to - pc.from;
        const juce::int64 a = juce::jmax (S, acc), b = juce::jmin (E, acc + len);
        if (b > a) sub.push_back ({ pc.from + (a - acc), pc.from + (b - acc) });
        acc += len;
    }
    juce::int64 total = 0; for (auto& pc : sub) total += pc.to - pc.from;
    if (total <= 0) { error = juce::String::fromUTF8 ("en ese punto no queda nada (se quitó)"); return false; }
    const int xf = juce::jmax (1, (int) (xfSeconds * r->sampleRate));
    out.setSize (2, (int) total);
    out.clear();
    juce::AudioBuffer<float> tmp (2, 65536), tail (2, xf), head (2, xf);
    int w = 0;
    bool haveTail = false;
    for (size_t i = 0; i < sub.size(); ++i)
    {
        const auto pc = sub[i];
        const bool lastPiece = i + 1 == sub.size();
        juce::int64 pos = pc.from;
        if (haveTail && pc.to - pc.from > xf)
        {
            r->read (&head, 0, xf, pos, true, true);
            for (int c = 0; c < 2; ++c)
                for (int s = 0; s < xf; ++s)
                {
                    const float x = (float) s / (float) xf;
                    head.setSample (c, s, tail.getSample (c, s) * std::cos (x * kPi * 0.5f) + head.getSample (c, s) * std::sin (x * kPi * 0.5f));
                }
            const int n = juce::jmin (xf, out.getNumSamples() - w);
            for (int c = 0; c < 2; ++c) out.copyFrom (c, w, head, c, 0, n);
            w += n; pos += xf;
        }
        const juce::int64 end = lastPiece ? pc.to : juce::jmax (pos, pc.to - xf);
        while (pos < end && w < out.getNumSamples())
        {
            const int n = (int) juce::jmin<juce::int64> (juce::jmin<juce::int64> (65536, end - pos), (juce::int64) (out.getNumSamples() - w));
            r->read (&tmp, 0, n, pos, true, true);
            for (int c = 0; c < 2; ++c) out.copyFrom (c, w, tmp, c, 0, n);
            pos += n; w += n;
        }
        haveTail = ! lastPiece && pc.to - pc.from > xf;
        if (haveTail) r->read (&tail, 0, xf, pc.to - xf, true, true);
    }
    if (r->numChannels == 1) out.copyFrom (1, 0, out, 0, 0, out.getNumSamples());
    out.setSize (2, juce::jmax (1, w), true);
    return true;
}
} // namespace torna::mixedit
