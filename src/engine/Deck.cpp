#include "Deck.h"

namespace torna
{
void Deck::prepare (double deviceSampleRate)
{
    sr = deviceSampleRate;
    stretcher.prepare (sr);
    declickL.prepare (sr); declickR.prepare (sr);
    matchReady = false;
    transport.setTime (sr, 3.0); transport.reset (0.0f);
    scratchGain.setTime (sr, 6.0); scratchGain.reset (0.0f);
    for (auto* s : { &trimGain, &gLow, &gMid, &gHigh }) { s->setTime (sr, 15.0); s->reset (1.0f); }
    cutoff.setTime (sr, 25.0); cutoff.reset (0.0f);
    isoL.prepare ((float) sr); isoR.prepare ((float) sr);
    filtL.reset(); filtR.reset();
    fx1.prepare (sr); fx2.prepare (sr);
    usingStretch = false;
}

void Deck::setTrack (TrackData* t)
{
    track = t;
    playing = cuePreview = scratching = false;
    loop = {}; loopInSet = false; slip = {};
    pos = 0; usingStretch = false;
    transport.reset (0.0f);
    hot.fill (-1.0);
    bpm = firstBeat = 0; cuePos = 0; vbeats = nullptr; vShift = 0;
    if (track != nullptr)
    {
        const double fs = track->sampleRate;
        bpm = track->analysis.bpm;
        firstBeat = track->analysis.firstBeat;
        vbeats = track->analysis.beats.size() >= 2 && bpm > 0 ? &track->analysis.beats : nullptr;
        vOffset = vbeats != nullptr ? beatgrid::offsetFor (*vbeats, bpm, firstBeat) + track->analysis.beatsBar : 0;
        vShift = 0.0;
        cuePos = juce::jlimit (0.0, (double) track->numSamples, track->cues.cue * fs);
        for (int i = 0; i < kNumHotcues; ++i)
            hot[(size_t) i] = track->cues.hotcues[(size_t) i] >= 0 ? track->cues.hotcues[(size_t) i] * fs : -1.0;
        pos = cuePos;
    }
    declickL.trigger(); declickR.trigger();
}

// ------------------------------------------------------------------------------------------------
double Deck::beatLengthSamples() const
{
    const double fs = track != nullptr ? (track->isLive() ? sr : track->sampleRate) : 44100.0;
    if (vbeats != nullptr) return beatgrid::intervalAt (*vbeats, pos / fs - vShift) * fs;
    return 60.0 / (bpm > 0 ? bpm : 120.0) * fs;
}

double Deck::localBpm() const
{
    if (vbeats != nullptr && track != nullptr) return 60.0 / beatgrid::intervalAt (*vbeats, pos / track->sampleRate - vShift);
    return bpm;
}

double Deck::beatPhase() const
{
    if (track == nullptr || bpm <= 0) return 0.0;
    if (vbeats != nullptr) return beatgrid::indexAt (*vbeats, vOffset, pos / track->sampleRate - vShift);
    return (pos / track->sampleRate - firstBeat) / (60.0 / bpm);
}

void Deck::flattenGrid()
{
    if (vbeats == nullptr || track == nullptr) return;
    const double lb = localBpm(), idx = beatPhase();
    bpm = lb;
    const double b = 60.0 / bpm;
    firstBeat = std::fmod (pos / track->sampleRate - idx * b, b);
    if (firstBeat < 0) firstBeat += b;
    vbeats = nullptr; vShift = 0;
}

double Deck::snap (double p) const
{
    if (track == nullptr || bpm <= 0) return p;
    if (vbeats != nullptr)
    {
        const double fs = track->sampleRate;
        const double idx = std::round (beatgrid::indexAt (*vbeats, vOffset, p / fs - vShift));
        return juce::jlimit (0.0, (double) track->numSamples, (beatgrid::timeOf (*vbeats, vOffset, idx) + vShift) * fs);
    }
    const double b = beatLengthSamples(), f = firstBeat * track->sampleRate;
    double r = f + std::round ((p - f) / b) * b;
    if (r < 0) r += b;
    return juce::jmin (r, (double) track->numSamples);
}

void Deck::setPosition (double newPos)
{
    if (track == nullptr) return;
    newPos = juce::jlimit (0.0, (double) track->numSamples, newPos);
    if (loop.active && (newPos < loop.start - 1.0 || newPos >= loop.end)) loop.active = false;
    pos = newPos;
    scratchTarget = pos;
    if (usingStretch) stretcher.reset (pos);
    else { declickL.trigger(); declickR.trigger(); }
}

// ------------------------------------------------------------------------------------------------
void Deck::play()
{
    if (track == nullptr) return;
    if (pos >= (double) track->numSamples - 1.0) setPosition (0.0);
    playing = true; cuePreview = false;
}

void Deck::pause() { playing = false; cuePreview = false; }

void Deck::togglePlay()
{
    if (cuePreview) { cuePreview = false; return; }   // soltar CUE después de pulsar play: sigue sonando
    if (playing) pause(); else play();
}

void Deck::cueDown()
{
    if (track == nullptr || cuePreview) return;
    if (playing) { pause(); setPosition (cuePos); return; }
    if (std::abs (pos - cuePos) < 0.01 * track->sampleRate)
    {
        playing = true; cuePreview = true;   // vista previa mientras se mantiene pulsado
    }
    else
    {
        cuePos = pos; markCuesChanged();
    }
}

void Deck::cueUp()
{
    if (! cuePreview) return;
    cuePreview = false; playing = false;
    setPosition (cuePos);
}

void Deck::seekSeconds (double s)
{
    if (track == nullptr) return;
    setPosition (s * track->sampleRate);
}

void Deck::hotcue (int i, bool quantize)
{
    if (track == nullptr || i < 0 || i >= kNumHotcues) return;
    auto& h = hot[(size_t) i];
    if (h < 0) { h = quantize ? snap (pos) : pos; markCuesChanged(); return; }
    setPosition (h);
    if (! playing) play();
}

void Deck::hotcueClear (int i)
{
    if (i < 0 || i >= kNumHotcues) return;
    hot[(size_t) i] = -1.0; markCuesChanged();
}

void Deck::loopAuto (bool quantize)
{
    if (track == nullptr) return;
    if (loop.active) { loopExit(); return; }
    const double beat = beatLengthSamples();
    const double start = (quantize && bpm > 0) ? snap (pos) : pos;
    const double end = juce::jmin (start + kLoopSizes[(size_t) loopIndex] * beat, (double) track->numSamples);
    if (end - start < 16) return;
    loop = { true, start, end };
    if (pos >= end) setPosition (start);
}

void Deck::loopIn (bool quantize)
{
    if (track == nullptr) return;
    if (loop.active) loopExit();
    loopInPos = (quantize && bpm > 0) ? snap (pos) : pos;
    loopInSet = true;
}

void Deck::loopOut (bool quantize)
{
    if (track == nullptr) return;
    if (loop.active) { loopExit(); return; }
    if (! loopInSet) return;
    double e = (quantize && bpm > 0) ? snap (pos) : pos;
    if (e <= loopInPos + 0.02 * track->sampleRate)
    {
        if (! quantize) return;
        e = loopInPos + beatLengthSamples();
    }
    loop = { true, loopInPos, juce::jmin (e, (double) track->numSamples) };
    setPosition (loopInPos);
}

void Deck::loopExit() { loop.active = false; }

void Deck::slipBegin()
{
    if (slip.active) return;
    if (usingStretch) { pos = stretcher.position(); usingStretch = false; declickL.trigger(); declickR.trigger(); }
    slip.active = true; slip.ghost = pos; slip.saved = loop; slip.window = -1.0;
    loop.active = false;
}

void Deck::padRoll (double beats)
{
    if (track == nullptr || beats <= 0) return;
    if (! playing) play();
    slipBegin();
    const double beat = beatLengthSamples();
    // el redoble arranca en la división de la rejilla en que está la canción (si no hay rejilla, aquí mismo)
    const double off = hasBeatgrid() ? std::fmod (juce::jmax (0.0, beatPhase()), beats) * beat : 0.0;
    const double start = juce::jmax (0.0, pos - off);
    const double end = juce::jmin (start + beats * beat, (double) track->numSamples);
    if (end - start < 16) return;
    loop = { true, start, end };
    if (pos < start || pos >= end) setPosition (start);
}

void Deck::padSlice (int slice)
{
    if (track == nullptr || slice < 0 || slice >= 8) return;
    if (! playing) play();
    const bool fresh = ! slip.active;
    slipBegin();
    const double beat = beatLengthSamples();
    if (fresh || slip.window < 0)
    {
        // la ventana del slicer son los 8 tiempos (2 compases) en los que está la canción
        const double off = hasBeatgrid() ? std::fmod (juce::jmax (0.0, beatPhase()), 8.0) * beat : 0.0;
        slip.window = juce::jmax (0.0, slip.ghost - off);
    }
    while (slip.ghost >= slip.window + 8.0 * beat) slip.window += 8.0 * beat;   // la canción ya pasó a los 2 compases siguientes
    const double start = slip.window + slice * beat;
    const double end = juce::jmin (start + beat, (double) track->numSamples);
    if (end - start < 16) return;
    loop = { false, 0, 0 };
    setPosition (start);
    loop = { true, start, end };
    declickL.trigger(); declickR.trigger();
}

void Deck::padRelease()
{
    if (! slip.active || track == nullptr) return;
    slip.active = false;
    loop = { false, 0, 0 };
    setPosition (juce::jlimit (0.0, (double) track->numSamples, slip.ghost));
    loop = slip.saved;
    if (loop.active && (pos < loop.start || pos >= loop.end)) loop.active = false;
    declickL.trigger(); declickR.trigger();
}

void Deck::padLoop (double beats)
{
    if (track == nullptr || beats <= 0) return;
    if (slip.active) padRelease();
    int idx = 0;
    for (int i = 0; i < (int) kLoopSizes.size(); ++i) if (std::abs (kLoopSizes[(size_t) i] - beats) < 1e-6) idx = i;
    if (loop.active && loopIndex == idx) { loopExit(); return; }   // el mismo pad otra vez: sale del bucle
    loopIndex = idx;
    if (loop.active) { loopResize (0); return; }
    loopAuto (true);
}

void Deck::loopResize (int delta)
{
    loopIndex = juce::jlimit (0, (int) kLoopSizes.size() - 1, loopIndex + delta);
    if (! loop.active || track == nullptr) return;
    const double newEnd = juce::jmin (loop.start + kLoopSizes[(size_t) loopIndex] * beatLengthSamples(), (double) track->numSamples);
    loop.end = newEnd;
    if (pos >= newEnd) setPosition (loop.start + std::fmod (pos - loop.start, newEnd - loop.start));
}

void Deck::scratchBegin()
{
    if (track == nullptr) return;
    if (usingStretch) { pos = stretcher.position(); usingStretch = false; declickL.trigger(); declickR.trigger(); }
    wasPlayingBeforeScratch = playing || cuePreview;
    scratching = true; cuePreview = false;
    scratchTarget = pos;
    scratchVel = playing ? currentTempo * lastStep : 0.0;
}

void Deck::scratchMove (double seconds)
{
    if (track == nullptr || ! scratching) return;
    scratchTarget = juce::jlimit (0.0, (double) track->numSamples, scratchTarget + seconds * track->sampleRate);
}

void Deck::scratchEnd()
{
    if (! scratching) return;
    scratching = false;
    playing = wasPlayingBeforeScratch;
}

void Deck::jog (double ticks)
{
    if (track == nullptr) return;
    if (scratching) { scratchMove (ticks * 0.01); return; }
    if (playing) jogBend = juce::jlimit (-0.3, 0.3, jogBend + ticks * 0.004);
    else setPosition (pos + ticks * 0.01 * track->sampleRate);
}

void Deck::bpmScale (double k)
{
    if (bpm <= 0) return;
    flattenGrid();
    bpm *= k;
    const double b = 60.0 / bpm;
    firstBeat = std::fmod (firstBeat, b);
    if (firstBeat < 0) firstBeat += b;
    markCuesChanged();
}

void Deck::setDownbeat()
{
    if (track == nullptr || bpm <= 0) return;
    if (vbeats != nullptr)
    {
        // el golpe más cercano pasa a estar justo aquí (y a ser el primero de un compás)
        const double t = pos / track->sampleRate;
        const double idx = std::round (beatgrid::indexAt (*vbeats, vOffset, t - vShift));
        vShift = t - beatgrid::timeOf (*vbeats, vOffset, idx);
        vOffset -= (int) (((long long) idx % 4 + 4) % 4);
        markCuesChanged();
        return;
    }
    const double b = 60.0 / bpm;
    firstBeat = std::fmod (pos / track->sampleRate, b);
    markCuesChanged();
}

void Deck::nudgePhase (double samplesDelta) { setPosition (pos + samplesDelta); }

void Deck::gridShift (double seconds)
{
    if (bpm <= 0) return;
    if (vbeats != nullptr) { vShift += seconds; markCuesChanged(); return; }
    const double b = 60.0 / bpm;
    firstBeat = std::fmod (firstBeat + seconds, b);
    if (firstBeat < 0) firstBeat += b;
    markCuesChanged();
}

void Deck::setBpm (double v)
{
    if (v < 30.0 || v > 300.0) return;
    flattenGrid();
    bpm = v;
    const double b = 60.0 / bpm;
    firstBeat = std::fmod (firstBeat, b);
    markCuesChanged();
}

// ------------------------------------------------------------------------------------------------
void Deck::generateSource (float* L, float* R, int n, DeckParams& p)
{
    if (auto* ls = track->live.get())
    {
        // radio en directo: sin velocidad, sin rejilla; con pausa la radio sigue «en el aire» (se descarta lo que llega)
        currentTempo = 1.0; lastStep = 1.0;
        transport.target = playing ? 1.0f : 0.0f;
        const int avail = ls->available();
        if (! playing && transport.value < 1.0e-4f)
        {
            transport.value = 0.0f;
            if (avail > ls->prebufferFrames) ls->skip (avail - ls->prebufferFrames);
            std::fill (L, L + n, 0.0f); std::fill (R, R + n, 0.0f);
            return;
        }
        if (ls->buffering.load (std::memory_order_relaxed))
        {
            if (avail >= ls->prebufferFrames) ls->buffering.store (false, std::memory_order_relaxed);
            else { std::fill (L, L + n, 0.0f); std::fill (R, R + n, 0.0f); return; }
        }
        const int got = ls->pull (L, R, n);
        if (got < n)
        {
            std::fill (L + got, L + n, 0.0f); std::fill (R + got, R + n, 0.0f);
            ls->buffering.store (true, std::memory_order_relaxed);
            ls->underruns.fetch_add (1, std::memory_order_relaxed);
        }
        for (int i = 0; i < n; ++i) { const float g = transport.next(); L[i] *= g; R[i] *= g; }
        if (playing) pos += n;
        return;
    }
    const int64_t ns = track->numSamples;
    const double step = track->sampleRate / sr;
    lastStep = step;

    // stems: ganancias suavizadas por bloque (≈10 ms)
    const float k = (float) juce::jmin (1.0, n / (0.010 * sr));
    const auto* stems = track->stems.load (std::memory_order_acquire);
    for (size_t i = 0; i < 4; ++i)
    {
        float want = juce::jlimit (0.0f, 1.0f, p.stem[i].load (std::memory_order_relaxed));
        // karaoke: con la separación rápida (sin IA) quitar la voz se lleva también pianos, guitarras y
        // melodías del centro; así que solo se quita donde Demucs ya terminó (el resto suena entero)
        if (i == 0 && want < 1.0f && p.vocalsHqOnly.load (std::memory_order_relaxed))
            if (stems == nullptr || stems->method != "Demucs" || ! stems->readyAt ((int64_t) pos)) want = 1.0f;
        stemGain[i] += (want - stemGain[i]) * k;
    }
    src.set (*track, stems, stemGain[0], stemGain[1], stemGain[2], stemGain[3]);

    jogBend *= std::pow (0.5, n / (0.08 * sr));
    if (std::abs (jogBend) < 1.0e-5) jogBend = 0;
    const double tempo = (1.0 + p.pitch.load (std::memory_order_relaxed) / 100.0)
                         * (1.0 + p.bend.load (std::memory_order_relaxed) + jogBend);
    currentTempo = tempo;
    const float shift = p.keyShift.load (std::memory_order_relaxed);
    const bool keylock = p.keylock.load (std::memory_order_relaxed);

    // vinilo de control: el disco manda (velocidad y sentido, también hacia atrás para el scratch)
    if (p.vinylOn.load (std::memory_order_relaxed))
    {
        if (usingStretch) { pos = stretcher.position(); usingStretch = false; declickL.trigger(); declickR.trigger(); }
        double target = (double) p.vinylSpeed.load (std::memory_order_relaxed) * step;
        // modo absoluto: si la aguja cayó en otro sitio, salta allí; si no, corrige la deriva poco a poco
        const double vp = p.vinylPos.load (std::memory_order_relaxed);
        if (p.vinylAbsolute.load (std::memory_order_relaxed) && vp >= 0.0)
        {
            const double want = vp * track->sampleRate, err = want - pos;
            if (want >= (double) ns) { pos = (double) (ns - 1); target = 0; }
            else if (std::abs (err) > 0.15 * track->sampleRate) { pos = want; declickL.trigger(); declickR.trigger(); }
            else target += juce::jlimit (-0.05 * step, 0.05 * step, err * 0.0002);
        }
        currentTempo = std::abs (target / step);
        const double a = 1.0 - std::exp (-1.0 / (0.002 * sr));        // la velocidad sigue al disco en ~2 ms
        for (int i = 0; i < n; ++i)
        {
            vinylVel += (target - vinylVel) * a;
            pos = juce::jlimit (0.0, (double) (ns - 1), pos + vinylVel);
            scratchGain.target = (float) juce::jmin (1.0, std::abs (vinylVel) / (0.03 * step));
            const float g = scratchGain.next();
            L[i] = src.read (0, pos) * g;
            R[i] = src.read (1, pos) * g;
        }
        playing = std::abs (vinylVel) > 0.03 * step;
        transport.value = transport.target = playing ? 1.0f : 0.0f;
        return;
    }
    vinylVel = 0;

    transport.target = (playing || scratching) ? 1.0f : 0.0f;
    if (transport.target < 0.5f && transport.value < 1.0e-4f)
    {
        transport.value = 0.0f;
        std::fill (L, L + n, 0.0f); std::fill (R, R + n, 0.0f);
        if (usingStretch) { pos = stretcher.position(); usingStretch = false; }
        return;
    }

    if (scratching)
    {
        if (usingStretch) { pos = stretcher.position(); usingStretch = false; declickL.trigger(); declickR.trigger(); }
        const double a = 1.0 - std::exp (-1.0 / (0.004 * sr));
        const double tc = 0.012 * sr;
        const double vmax = 12.0 * step;
        for (int i = 0; i < n; ++i)
        {
            const double desired = (scratchTarget - pos) / tc;
            scratchVel += (desired - scratchVel) * a;
            scratchVel = juce::jlimit (-vmax, vmax, scratchVel);
            pos = juce::jlimit (0.0, (double) (ns - 1), pos + scratchVel);
            scratchGain.target = (float) juce::jmin (1.0, std::abs (scratchVel) / (0.06 * step));
            const float g = scratchGain.next() * transport.next();
            L[i] = declickL.process (src.read (0, pos)) * g;
            R[i] = declickR.process (src.read (1, pos)) * g;
        }
        return;
    }


    // key lock y/o cambio de tono → estirador WSOLA; si no, lectura directa (vinilo).
    // Con key lock y un tempo casi original (±0,2 % = 3,5 cents, inaudible) se lee directo: el estirador
    // solo trabaja cuando hace falta, así la canción suena exactamente como el archivo.
    const bool needStretch = std::abs (shift) > 0.01f || (keylock && std::abs (tempo - 1.0) > 0.002);
    if (needStretch)
    {
        const double pitchFactor = (keylock ? 1.0 : tempo) * std::exp2 (shift / 12.0);
        if (! usingStretch) { stretcher.reset (pos); usingStretch = true; }
        bool end = false;
        stretcher.process (src, L, R, n, step, tempo, pitchFactor, loop, end);
        pos = stretcher.position();
        if (end || pos >= (double) ns) { playing = false; cuePreview = false; pos = (double) ns; }
        for (int i = 0; i < n; ++i)
        {
            const float g = transport.next();
            L[i] *= g; R[i] *= g;
        }
        return;
    }

    if (usingStretch) { pos = stretcher.position(); usingStretch = false; declickL.trigger(); declickR.trigger(); }

    const double inc = tempo * step;
    for (int i = 0; i < n; ++i)
    {
        const float g = transport.next();
        L[i] = declickL.process (src.read (0, pos)) * g;
        R[i] = declickR.process (src.read (1, pos)) * g;
        const double prev = pos;
        pos += inc;
        if (loop.active && pos >= loop.end && prev < loop.end && loop.end > loop.start)
        {
            pos = loop.start + std::fmod (pos - loop.start, loop.end - loop.start);
            declickL.trigger(); declickR.trigger();
        }
        if (pos >= (double) ns) { pos = (double) ns; playing = false; cuePreview = false; transport.target = 0.0f; }
    }
}

void Deck::render (float* L, float* R, int n, DeckParams& p, const GlobalParams& g)
{
    if (track == nullptr)
    {
        std::fill (L, L + n, 0.0f); std::fill (R, R + n, 0.0f);
        currentTempo = 1.0 + p.pitch.load (std::memory_order_relaxed) / 100.0;
        return;
    }

    const double phase0 = beatPhase();
    generateSource (L, R, n, p);
    if (slip.active && playing && ! scratching) slip.ghost += currentTempo * lastStep * n;   // por dónde iría la canción

    // --- ganancia, EQ isolator y filtro ---
    const float autoDb = g.autoGain.load (std::memory_order_relaxed) ? track->analysis.gainDb : 0.0f;
    trimGain.target = dbToGain (p.gain.load (std::memory_order_relaxed) * 12.0f + autoDb);
    auto eqGain = [] (float u) { return u < 0 ? (1.0f + u) * (1.0f + u) : dbToGain (6.0f * u); };
    gLow.target  = eqGain (p.eqLow.load (std::memory_order_relaxed));
    gMid.target  = eqGain (p.eqMid.load (std::memory_order_relaxed));
    gHigh.target = eqGain (p.eqHigh.load (std::memory_order_relaxed));
    cutoff.target = p.filter.load (std::memory_order_relaxed);
    const float fsr = (float) sr;
    if (! matchReady) { matchEq.prepare (sr); matchReady = true; }
    {
        const bool tm = g.toneMatch.load (std::memory_order_relaxed);
        tone::Bands b {};
        if (tm) for (int k = 0; k < tone::kBands; ++k) b[(size_t) k] = p.matchBandDb[(size_t) k].load (std::memory_order_relaxed);
        matchEq.setTarget (b);
    }
    juce::ignoreUnused (fsr);

    matchEq.process (L, R, n);   // «Sonido parejo» (no hace nada si está plano)
    for (int i = 0; i < n; ++i)
    {
        if ((i & 15) == 0)
        {
            const float u = cutoff.value;
            filterMode = u < -0.015f ? -1 : (u > 0.015f ? 1 : 0);
            const float q = 0.707f + 0.55f * std::abs (u);
            if (filterMode < 0)      { const float fc = 20000.0f * std::exp2 (u * 10.0f); filtL.set (fc, q, fsr); filtR.set (fc, q, fsr); }
            else if (filterMode > 0) { const float fc = 20.0f * std::exp2 (u * 10.0f);    filtL.set (fc, q, fsr); filtR.set (fc, q, fsr); }
        }
        for (int k = 0; k < ((i & 15) == 0 ? 16 : 0); ++k) cutoff.next();

        const float t = trimGain.next(), gl = gLow.next(), gm = gMid.next(), gh = gHigh.next();
        const float xl = L[i], xr = R[i];
        float l = isoL.process (xl * t, gl, gm, gh);
        float r = isoR.process (xr * t, gl, gm, gh);
        if (filterMode < 0)      { l = filtL.lowpass (l);  r = filtR.lowpass (r); }
        else if (filterMode > 0) { l = filtL.highpass (l); r = filtR.highpass (r); }
        else                     { filtL.lowpass (l); filtR.lowpass (r); }   // mantiene el estado coherente
        L[i] = l; R[i] = r;
    }

    // --- efectos ---
    dsp::FxContext c;
    const int type = p.fxType.load (std::memory_order_relaxed);
    const bool on = p.fxOn.load (std::memory_order_relaxed);
    c.mix = p.fxMix.load (std::memory_order_relaxed);
    c.param = p.fxParam.load (std::memory_order_relaxed);
    c.beatSeconds = 60.0 / ((bpm > 0 ? localBpm() : 120.0) * juce::jmax (0.05, currentTempo));
    c.beatPhase = phase0;
    c.beatPhaseInc = currentTempo * lastStep / beatLengthSamples();
    fx1.process (L, R, n, c, type, on);
    dsp::FxContext c2 = c;
    c2.mix = p.fx2Mix.load (std::memory_order_relaxed);
    c2.param = p.fx2Param.load (std::memory_order_relaxed);
    fx2.process (L, R, n, c2, p.fx2Type.load (std::memory_order_relaxed), p.fx2On.load (std::memory_order_relaxed));

    for (int i = 0; i < n; ++i)
    {
        peakL = std::max (peakL, std::abs (L[i]));
        peakR = std::max (peakR, std::abs (R[i]));
    }
}

void Deck::publish (DeckState& s)
{
    const double fs = track != nullptr ? track->sampleRate : 44100.0;
    s.position.store (track != nullptr ? pos / fs : 0.0, std::memory_order_relaxed);
    s.duration.store (track != nullptr ? track->durationSeconds() : 0.0, std::memory_order_relaxed);
    s.playing.store (playing || cuePreview || scratching, std::memory_order_relaxed);
    s.loopActive.store (loop.active, std::memory_order_relaxed);
    s.slipping.store (slip.active, std::memory_order_relaxed);
    s.loopStart.store (loop.start / fs, std::memory_order_relaxed);
    s.loopEnd.store (loop.end / fs, std::memory_order_relaxed);
    s.loopInSet.store (loopInSet, std::memory_order_relaxed);
    s.loopIn.store (loopInPos / fs, std::memory_order_relaxed);
    s.loopIndex.store (loopIndex, std::memory_order_relaxed);
    s.cue.store (cuePos / fs, std::memory_order_relaxed);
    for (int i = 0; i < kNumHotcues; ++i)
        s.hotcues[(size_t) i].store (hot[(size_t) i] >= 0 ? hot[(size_t) i] / fs : -1.0, std::memory_order_relaxed);
    if (vbeats != nullptr)
    {
        // con tempo variable se publica el tempo y la fase del momento: quien calcule con bpm + firstBeat acierta aquí
        const double lb = localBpm(), b = 60.0 / lb, idx = beatPhase();
        s.bpm.store (lb, std::memory_order_relaxed);
        s.firstBeat.store (pos / fs - idx * b, std::memory_order_relaxed);
        s.gridVariable.store (true, std::memory_order_relaxed);
        s.gridShift.store (vShift, std::memory_order_relaxed);
        s.gridBar.store (vOffset - beatgrid::offsetFor (*vbeats, track->analysis.bpm, track->analysis.firstBeat), std::memory_order_relaxed);
    }
    else
    {
        s.bpm.store (bpm, std::memory_order_relaxed);
        s.firstBeat.store (firstBeat, std::memory_order_relaxed);
        s.gridVariable.store (false, std::memory_order_relaxed);
    }
    s.tempo.store (currentTempo, std::memory_order_relaxed);
    s.atCue.store (track != nullptr && ! playing && std::abs (pos - cuePos) < 0.01 * fs, std::memory_order_relaxed);
    s.cuesVersion.store (cuesVersion, std::memory_order_relaxed);
    s.stemsActive.store (src.useStems, std::memory_order_relaxed);
    atomicMax (s.peakL, peakL); atomicMax (s.peakR, peakR);
    peakL = peakR = 0;
}
} // namespace torna
