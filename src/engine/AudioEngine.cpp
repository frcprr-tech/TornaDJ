#include <cstring>
#include "AudioEngine.h"

namespace torna
{
AudioEngine::AudioEngine()
{
    for (int d = 0; d < kNumDecks; ++d) deckParams[(size_t) d].xfAssign.store (d % 2 == 0 ? 0 : 2);
    prepare (48000.0);
    startTimerHz (20);
}

AudioEngine::~AudioEngine()
{
    stopTimer();
    stopRecording();
    writerThread.stopThread (2000);
}

void AudioEngine::prepare (double sr)
{
    sampleRate.store (sr);
    for (auto& d : decks) d.prepare (sr);
    for (auto& t : timecode) t.prepare (sr);
    limiter.prepare (sr, -0.3f);
    masterEq.prepare (sr); masterEqTrim = 1.0f;
    for (auto& s : faderGain) { s.setTime (sr, 8.0); s.reset (0.64f); }
    for (auto& s : xfGain)    { s.setTime (sr, 8.0); s.reset (1.0f); }
    masterGain.setTime (sr, 20.0); masterGain.reset (1.0f);
    cueMixS.setTime (sr, 20.0);    cueMixS.reset (0.0f);
    headGainS.setTime (sr, 20.0);  headGainS.reset (0.8f);
    samplerGain.setTime (sr, 20.0); samplerGain.reset (0.8f);
    deckBuf.setSize (kNumDecks * 2, kMaxBlock);
    mixBuf.setSize (2, kMaxBlock);
    cueBuf.setSize (2, kMaxBlock);
}

void AudioEngine::audioDeviceAboutToStart (juce::AudioIODevice* device)
{
    prepare (device->getCurrentSampleRate());
}

void AudioEngine::audioDeviceStopped() { lastCallbackMs = 0; }

void AudioEngine::prepareOffline (double sr, int) { prepare (sr); }

void AudioEngine::renderOffline (float* const* outs, int numOuts, int numSamples)
{
    juce::AudioIODeviceCallbackContext ctx;
    audioDeviceIOCallbackWithContext (nullptr, 0, outs, numOuts, numSamples, ctx);
}

// ------------------------------------------------------------------------------------------------
void AudioEngine::loadTrack (int deck, TrackData::Ptr t)
{
    JUCE_ASSERT_MESSAGE_THREAD
    const int serial = nextSerial++;
    if (t != nullptr)
    {
        t->serial = serial;
        t->deckIndex = deck;
        held.add (t);
    }
    queue.push ({ CmdType::Load, deck, (double) serial, t.get() });
}

void AudioEngine::loadSample (int slot, SampleData::Ptr s)
{
    JUCE_ASSERT_MESSAGE_THREAD
    if (slot < 0 || slot >= kNumSamplerSlots) return;
    retiredSamples.push_back ({ slotHeld[(size_t) slot], callbackCount.load() });
    slotHeld[(size_t) slot] = s;
    Command c; c.type = CmdType::SamplerLoad; c.deck = 0; c.value = slot; c.sample = s.get();
    queue.push (c);
}

void AudioEngine::timerCallback()
{
    // sonidos del sampler sustituidos: se liberan cuando el audio ya ha pasado varios bloques
    const auto now = callbackCount.load();
    retiredSamples.erase (std::remove_if (retiredSamples.begin(), retiredSamples.end(),
                                          [now] (const auto& r) { return now >= r.second + 3; }), retiredSamples.end());

    // Libera las pistas que el hilo de audio ya no usa (confirmado por el número de serie publicado).
    for (int d = 0; d < kNumDecks; ++d)
    {
        const int confirmed = deckStates[(size_t) d].trackSerial.load();
        TrackData::Ptr now;
        for (auto* t : held)
            if (t->deckIndex == d && t->serial == confirmed) now = t;
        current[(size_t) d] = now;
        for (int i = held.size(); --i >= 0;)
            if (held[i]->deckIndex == d && held[i]->serial < confirmed)
                held.remove (i);
    }
}

// ------------------------------------------------------------------------------------------------
void AudioEngine::processCommands()
{
    queue.drain ([this] (const Command& c) { handle (c); });
}

void AudioEngine::handle (const Command& c)
{
    if (c.deck < 0 || c.deck >= kNumDecks) return;
    auto& d = decks[(size_t) c.deck];   // (los comandos del sampler usan deck = 0 y no lo tocan)
    const bool q = globals.quantize.load (std::memory_order_relaxed);
    // una radio en directo solo se puede reproducir o pausar (no hay adónde saltar ni rejilla)
    if (d.getTrack() != nullptr && d.getTrack()->isLive()
        && ! (c.type == CmdType::Load || c.type == CmdType::Play || c.type == CmdType::Pause || c.type == CmdType::TogglePlay
              || c.type == CmdType::SamplerLoad || c.type == CmdType::SamplerTrigger || c.type == CmdType::SamplerStop
              || c.type == CmdType::JinglePlay || c.type == CmdType::JingleStop
              || (c.type == CmdType::Pad && params (c.deck).padMode.load() == PadSamplerMode)))
        return;
    switch (c.type)
    {
        case CmdType::Load:
            d.setTrack (c.track);
            deckStates[(size_t) c.deck].trackSerial.store ((int) c.value);
            break;
        case CmdType::TogglePlay:   d.togglePlay(); break;
        case CmdType::Play:         d.play(); break;
        case CmdType::Pause:        d.pause(); break;
        case CmdType::CueDown:      d.cueDown(); break;
        case CmdType::CueUp:        d.cueUp(); break;
        case CmdType::Seek:         d.seekSeconds (c.value); break;
        case CmdType::Hotcue:       d.hotcue ((int) c.value, q); break;
        case CmdType::HotcueClear:  d.hotcueClear ((int) c.value); break;
        case CmdType::LoopAuto:     d.loopAuto (q); break;
        case CmdType::LoopIn:       d.loopIn (q); break;
        case CmdType::LoopOut:      d.loopOut (q); break;
        case CmdType::LoopExit:     d.loopExit(); break;
        case CmdType::Pad:
        {
            const int i = juce::jlimit (0, 7, (int) c.value);
            switch (params (c.deck).padMode.load())
            {
                case PadRollMode:    d.padRoll (kRollSizes[(size_t) i]); break;
                case PadSlicerMode:  d.padSlice (i); break;
                case PadLoopMode:    d.padLoop (kPadLoopSizes[(size_t) i]); break;
                case PadSamplerMode: if (slotData[(size_t) i] != nullptr) { slotPos[(size_t) i] = 0; slotOn[(size_t) i] = true; } break;
                default:             d.hotcue (i, q); break;
            }
            break;
        }
        case CmdType::PadUp:
            if (d.isSlipping()) d.padRelease();
            break;
        case CmdType::PadRoll:      d.padRoll (c.value); break;
        case CmdType::PadSlice:     d.padSlice ((int) c.value); break;
        case CmdType::PadRelease:   d.padRelease(); break;
        case CmdType::PadLoop:      d.padLoop (c.value); break;
        case CmdType::LoopHalf:     d.loopResize (-1); break;
        case CmdType::LoopDouble:   d.loopResize (1); break;
        case CmdType::Sync:         if (! globals.syncDisabled.load (std::memory_order_relaxed)) doSync (c.deck); break;
        case CmdType::ScratchBegin: d.scratchBegin(); break;
        case CmdType::ScratchMove:  d.scratchMove (c.value); break;
        case CmdType::ScratchEnd:   d.scratchEnd(); break;
        case CmdType::Jog:          d.jog (c.value); break;
        case CmdType::BpmScale:     d.bpmScale (c.value); break;
        case CmdType::SetDownbeat:  d.setDownbeat(); break;
        case CmdType::ResetPitch:   deckParams[(size_t) c.deck].pitch.store (0.0f); break;
        case CmdType::GridShift:    d.gridShift (c.value); break;
        case CmdType::SetBpm:       d.setBpm (c.value); break;
        case CmdType::SamplerLoad:
        {
            const int s = (int) c.value;
            if (s >= 0 && s < kNumSamplerSlots) { slotData[(size_t) s] = c.sample; slotOn[(size_t) s] = false; }
            break;
        }
        case CmdType::SamplerTrigger:
        {
            const int s = (int) c.value;
            if (s >= 0 && s < kNumSamplerSlots && slotData[(size_t) s] != nullptr) { slotPos[(size_t) s] = 0; slotOn[(size_t) s] = true; }
            break;
        }
        case CmdType::JinglePlay:  jingleData = c.sample; jinglePos = 0; jingleOn = c.sample != nullptr; break;
        case CmdType::JingleStop:  jingleOn = false; break;
        case CmdType::SamplerStop:
        {
            const int s = (int) c.value;
            if (s >= 0 && s < kNumSamplerSlots) slotOn[(size_t) s] = false;
            break;
        }
    }
}

void AudioEngine::doSync (int deck)
{
    auto& me = decks[(size_t) deck];
    // plato de referencia: el que más se oye de los que suenan con rejilla (con 2 platos, siempre el otro)
    int best = -1; float bestScore = -1.0f;
    for (int d = 0; d < kNumDecks; ++d)
    {
        if (d == deck || ! decks[(size_t) d].hasBeatgrid()) continue;
        float score = decks[(size_t) d].isPlaying() ? 10.0f : 0.0f;
        score += faderGain[(size_t) d].target * xfGain[(size_t) d].target;
        if (d == (deck ^ 1)) score += 0.5f;   // a igualdad, el plato del otro lado
        if (score > bestScore) { bestScore = score; best = d; }
    }
    if (best < 0 || ! me.hasBeatgrid()) return;
    auto& other = decks[(size_t) best];

    auto& p = deckParams[(size_t) deck];
    const double target = other.getBpm() * other.getTempo();
    double r = target / me.getBpm();
    if (r > 1.5) r *= 0.5; else if (r < 0.67) r *= 2.0;
    const double pitch = (r - 1.0) * 100.0;
    float range = p.pitchRange.load();
    if (std::abs (pitch) > range) range = std::abs (pitch) <= 8 ? 8.0f : (std::abs (pitch) <= 16 ? 16.0f : 50.0f);
    p.pitchRange.store (range);
    p.pitch.store ((float) juce::jlimit (-(double) range, (double) range, pitch));
    p.bend.store (0.0f);

    if (me.isPlaying() && other.isPlaying())
    {
        auto frac = [] (double x) { return x - std::floor (x); };
        double diff = frac (other.beatPhase()) - frac (me.beatPhase());
        if (diff > 0.5) diff -= 1.0;
        if (diff < -0.5) diff += 1.0;
        me.nudgePhase (diff * me.beatLengthSamples());
    }
}

// ------------------------------------------------------------------------------------------------
void AudioEngine::audioDeviceIOCallbackWithContext (const float* const* ins, int numIns, float* const* out, int numOut,
                                                    int numSamples, const juce::AudioIODeviceCallbackContext&)
{
    juce::ScopedNoDenormals noDenormals;
    inPtrs = ins; inCount = numIns;
    {
        // ¿llegó tarde esta llamada? (más de dos búferes y 15 ms desde la anterior)
        const double now = juce::Time::getMillisecondCounterHiRes();
        const double sr = sampleRate.load (std::memory_order_relaxed);
        const double bufMs = sr > 0 ? numSamples * 1000.0 / sr : 0.0;
        if (lastCallbackMs > 0 && bufMs > 0)
        {
            const double gap = now - lastCallbackMs;
            if (gap > 2.0 * bufMs + 15.0 && gap < 5000.0)
            {
                lateCallbacks.fetch_add (1, std::memory_order_relaxed);
                if (gap - bufMs > worstLateMs.load (std::memory_order_relaxed)) worstLateMs.store ((float) (gap - bufMs), std::memory_order_relaxed);
            }
        }
        lastCallbackMs = now;
        lastBufferMs.store ((float) bufMs, std::memory_order_relaxed);
    }
    // pruebas: simula una tarjeta que se queda colgada (como al quitar el HDMI): no se atiende nada
    if (const auto until = testStallUntil().load (std::memory_order_relaxed); until != 0 && juce::Time::getMillisecondCounter() < until)
    {
        for (int c = 0; c < numOut; ++c) if (out[c] != nullptr) juce::FloatVectorOperations::clear (out[c], numSamples);
        return;
    }
    processCommands();
    numOutputs.store (numOut, std::memory_order_relaxed);

    for (int offset = 0; offset < numSamples; offset += kMaxBlock)
        renderChunk (out, numOut, offset, juce::jmin (kMaxBlock, numSamples - offset));

    for (int d = 0; d < kNumDecks; ++d) decks[(size_t) d].publish (deckStates[(size_t) d]);
    samplesRendered.fetch_add (numSamples, std::memory_order_relaxed);
    callbackCount.fetch_add (1, std::memory_order_release);
}

void AudioEngine::renderChunk (float* const* out, int numOut, int offset, int n)
{
    // 0) vinilo de control: la velocidad de cada disco se mide en sus entradas
    for (int d = 0; d < kNumDecks; ++d)
    {
        auto& p = deckParams[(size_t) d];
        if (! p.vinylOn.load (std::memory_order_relaxed)) continue;
        const int pair = juce::jlimit (0, 7, p.vinylInput.load (std::memory_order_relaxed));
        const int li = pair * 2, ri = pair * 2 + 1;
        float sp = 0;
        if (inPtrs != nullptr && ri < inCount && inPtrs[li] != nullptr && inPtrs[ri] != nullptr)
            sp = timecode[(size_t) d].process (inPtrs[li] + offset, inPtrs[ri] + offset, n,
                                               globals.timecodeHz.load (std::memory_order_relaxed), p.vinylInvert.load (std::memory_order_relaxed));
        p.vinylSpeed.store (sp, std::memory_order_relaxed);
        p.vinylQuality.store (timecode[(size_t) d].getQuality(), std::memory_order_relaxed);
        double vp = -1.0;
        if (p.vinylAbsolute.load (std::memory_order_relaxed) && inPtrs != nullptr && ri < inCount && inPtrs[li] != nullptr && inPtrs[ri] != nullptr)
            if (auto* lut = tcLut.load (std::memory_order_acquire))
            {
                const auto& f = timecodeFormats()[(size_t) lut->format];
                const float factor = globals.timecodeHz.load (std::memory_order_relaxed) / (float) f.resolution;
                vp = timecodePos[(size_t) d].process (inPtrs[li] + offset, inPtrs[ri] + offset, n, sampleRate.load(), sp >= 0.0f, lut, factor);
            }
        p.vinylPos.store (vp, std::memory_order_relaxed);
    }

    // 1) cada plato
    for (int d = 0; d < kNumDecks; ++d)
        decks[(size_t) d].render (deckBuf.getWritePointer (d * 2), deckBuf.getWritePointer (d * 2 + 1), n,
                                  deckParams[(size_t) d], globals);

    // efectos externos (plugins) de cada plato, antes del fader
    for (int d = 0; d < kNumDecks; ++d)
        if (auto* fx = extFx[(size_t) d].load (std::memory_order_acquire))
            fx->process (deckBuf.getWritePointer (d * 2), deckBuf.getWritePointer (d * 2 + 1), n);

    // 2) mezclador (4 canales; cada plato va al lado del crossfader que tenga asignado)
    const float x = globals.crossfader.load (std::memory_order_relaxed);
    const float xl = juce::jmin (1.0f, 2.0f * (1.0f - x)), xr = juce::jmin (1.0f, 2.0f * x);
    for (int d = 0; d < kNumDecks; ++d)
    {
        const int a = deckParams[(size_t) d].xfAssign.load (std::memory_order_relaxed);
        xfGain[(size_t) d].target = a == 0 ? xl : (a == 2 ? xr : 1.0f);
        const float v = deckParams[(size_t) d].volume.load (std::memory_order_relaxed);
        faderGain[(size_t) d].target = v * v;
    }
    masterGain.target = globals.master.load (std::memory_order_relaxed);
    cueMixS.target = globals.cueMix.load (std::memory_order_relaxed);
    headGainS.target = globals.headVolume.load (std::memory_order_relaxed);

    float* mL = mixBuf.getWritePointer (0); float* mR = mixBuf.getWritePointer (1);
    float* cL = cueBuf.getWritePointer (0); float* cR = cueBuf.getWritePointer (1);
    std::fill (mL, mL + n, 0.0f); std::fill (mR, mR + n, 0.0f);
    std::fill (cL, cL + n, 0.0f); std::fill (cR, cR + n, 0.0f);
    for (int d = 0; d < kNumDecks; ++d)
    {
        const float* dL = deckBuf.getReadPointer (d * 2); const float* dR = deckBuf.getReadPointer (d * 2 + 1);
        const bool pfl = deckParams[(size_t) d].pfl.load (std::memory_order_relaxed);
        auto& fg = faderGain[(size_t) d]; auto& xg = xfGain[(size_t) d];
        const bool silent = decks[(size_t) d].getTrack() == nullptr;
        if (silent) { for (int i = 0; i < n; ++i) { fg.next(); xg.next(); } continue; }
        for (int i = 0; i < n; ++i)
        {
            const float g = fg.next() * xg.next();
            mL[i] += dL[i] * g; mR[i] += dR[i] * g;
        }
        if (pfl) for (int i = 0; i < n; ++i) { cL[i] += dL[i]; cR[i] += dR[i]; }
    }
    for (int i = 0; i < n; ++i) { const float mg = masterGain.next(); mL[i] *= mg; mR[i] *= mg; }

    // sampler (antes del limitador)
    samplerGain.target = globals.samplerVolume.load (std::memory_order_relaxed);
    for (int s = 0; s < kNumSamplerSlots; ++s)
    {
        auto* sd = slotData[(size_t) s];
        if (! slotOn[(size_t) s] || sd == nullptr) continue;
        const float* l = sd->audio.getReadPointer (0);
        const float* r = sd->audio.getReadPointer (sd->audio.getNumChannels() > 1 ? 1 : 0);
        const int len = sd->audio.getNumSamples();
        const double stp = sd->sampleRate / sampleRate.load (std::memory_order_relaxed);
        double p = slotPos[(size_t) s];
        const float g = samplerGain.value;
        for (int i = 0; i < n; ++i)
        {
            const int i0 = (int) p;
            if (i0 + 1 >= len) { slotOn[(size_t) s] = false; break; }
            const float t = (float) (p - i0);
            mL[i] += (l[i0] + (l[i0 + 1] - l[i0]) * t) * g;
            mR[i] += (r[i0] + (r[i0 + 1] - r[i0]) * t) * g;
            p += stp;
        }
        slotPos[(size_t) s] = p;
    }
    for (int i = 0; i < n; ++i) samplerGain.next();
    for (int s = 0; s < kNumSamplerSlots; ++s) samplerPlaying[(size_t) s].store (slotOn[(size_t) s], std::memory_order_relaxed);

    // ecualizador del master (antes de los efectos externos y del limitador)
    {
        tone::Bands eq {};
        float maxUp = 0.0f;
        if (globals.masterEqOn.load (std::memory_order_relaxed))
            for (int b = 0; b < tone::kBands; ++b)
            {
                eq[(size_t) b] = juce::jlimit (-12.0f, 12.0f, globals.masterEqDb[(size_t) b].load (std::memory_order_relaxed));
                maxUp = std::max (maxUp, eq[(size_t) b]);
            }
        masterEq.setTarget (eq);
        masterEq.process (mL, mR, n);
        const float trimTarget = juce::Decibels::decibelsToGain (-0.5f * maxUp);
        if (std::abs (trimTarget - masterEqTrim) < 1e-4f) masterEqTrim = trimTarget;
        if (masterEqTrim != 1.0f || trimTarget != 1.0f)
        {
            const float step = (trimTarget - masterEqTrim) / (float) juce::jmax (1, n) * juce::jmin (1.0f, (float) n / 4800.0f);
            for (int i = 0; i < n; ++i) { masterEqTrim += step; mL[i] *= masterEqTrim; mR[i] *= masterEqTrim; }
        }
    }

    if (auto* fx = extFx[(size_t) kNumDecks].load (std::memory_order_acquire)) fx->process (mL, mR, n);

    // 3) limitador de master
    limiter.process (mL, mR, n);
    // micrófono del animador, jingles y saludos: van DESPUÉS del limitador, así la música baja de verdad
    // (si el limitador ya estaba apretando, bajar antes de él casi no se notaba) y la voz no la aplasta el limitador
    {
        const bool mic = globals.micOn.load (std::memory_order_relaxed) && inPtrs != nullptr && inCount > 0;
        const float mg = globals.micGain.load (std::memory_order_relaxed);
        const float duckTo = globals.duckLevel.load (std::memory_order_relaxed);
        const float thr = globals.duckThreshold.load (std::memory_order_relaxed);
        const float sr = (float) juce::jmax (8000.0, sampleRate.load (std::memory_order_relaxed));
        const float rel = std::exp (-1.0f / (0.35f * sr));                  // el «hablando» dura 350 ms tras la última palabra
        const float att = 1.0f - std::exp (-1.0f / (0.03f * sr)), relG = 1.0f - std::exp (-1.0f / (0.6f * sr));
        const float hp = std::exp (-2.0f * juce::MathConstants<float>::pi * 100.0f / sr);   // filtro de graves a 100 Hz
        const float jv = globals.jingleVolume.load (std::memory_order_relaxed);
        const float* jl = nullptr; const float* jr = nullptr; int jlen = 0; double jstp = 1;
        if (jingleOn && jingleData != nullptr)
        {
            jl = jingleData->audio.getReadPointer (0);
            jr = jingleData->audio.getReadPointer (jingleData->audio.getNumChannels() > 1 ? 1 : 0);
            jlen = jingleData->audio.getNumSamples();
            jstp = jingleData->sampleRate / sr;
        }
        const float limTarget = juce::jlimit (0.05f, 1.0f, globals.volumeLimit.load (std::memory_order_relaxed));
        float peak = 0;
        for (int i = 0; i < n; ++i)
        {
            float m = 0;
            if (mic)
            {
                const int idx = offset + i;
                float raw = inPtrs[0] != nullptr ? inPtrs[0][idx] : 0.0f;
                if (inCount > 1 && inPtrs[1] != nullptr) raw = 0.5f * (raw + inPtrs[1][idx]);
                const float y = hp * (micHpState + raw - micHpPrev);
                micHpPrev = raw; micHpState = y;
                m = y * mg;
                if (i < (int) micBuf.size()) micBuf[(size_t) i] = m;
                micEnv = std::max (std::abs (m), micEnv * rel);
                peak = std::max (peak, std::abs (m));
            }
            else micEnv *= rel;
            float jlS = 0, jrS = 0;
            if (jlen > 0)
            {
                const int i0 = (int) jinglePos;
                if (i0 + 1 >= jlen) { jingleOn = false; jlen = 0; }
                else
                {
                    const float f = (float) (jinglePos - i0);
                    jlS = (jl[i0] + (jl[i0 + 1] - jl[i0]) * f) * jv;
                    jrS = (jr[i0] + (jr[i0 + 1] - jr[i0]) * f) * jv;
                    jinglePos += jstp;
                }
            }
            const bool talking = (mic && micEnv > thr) || jlen > 0;
            const float target = talking ? duckTo : 1.0f;
            duckGain += (target - duckGain) * (target < duckGain ? att : relG);
            limitGain += (limTarget - limitGain) * relG;
            // la música (ya limitada) baja exactamente lo que dice el control; la voz va encima
            auto safe = [] (float x) { const float ax = std::abs (x); return ax <= 0.9f ? x : std::copysign (0.9f + 0.1f * std::tanh ((ax - 0.9f) * 10.0f), x); };
            mL[i] = safe ((mL[i] * duckGain + m + jlS) * limitGain);
            mR[i] = safe ((mR[i] * duckGain + m + jrS) * limitGain);
        }
        atomicMax (micPeak, peak);
        if (auto* mt = micTap.load (std::memory_order_acquire); mt != nullptr && mic) mt->push (micBuf.data(), micBuf.data(), juce::jmin (n, (int) micBuf.size()));
        if (auto* vt = voiceTap.load (std::memory_order_acquire); vt != nullptr && inPtrs != nullptr && inCount > 0 && inPtrs[0] != nullptr)
        {
            const int m = juce::jmin (n, (int) voiceBuf.size());
            for (int i = 0; i < m; ++i)
            {
                float raw = inPtrs[0][offset + i];
                if (inCount > 1 && inPtrs[1] != nullptr) raw = 0.5f * (raw + inPtrs[1][offset + i]);
                voiceBuf[(size_t) i] = raw;
            }
            vt->push (voiceBuf.data(), voiceBuf.data(), m);
        }
        if (auto* it = inputTap.load (std::memory_order_acquire); it != nullptr && inPtrs != nullptr)
        {
            const int li = inputTapL.load(), ri = inputTapR.load();
            const int m = juce::jmin (n, (int) inBufL.size());
            const float* sl = li >= 0 && li < inCount ? inPtrs[li] : nullptr;
            const float* srr = ri >= 0 && ri < inCount ? inPtrs[ri] : sl;
            for (int i = 0; i < m; ++i) { inBufL[(size_t) i] = sl != nullptr ? sl[offset + i] : 0.0f; inBufR[(size_t) i] = srr != nullptr ? srr[offset + i] : 0.0f; }
            it->push (inBufL.data(), inBufR.data(), m);
        }
        duckNow.store (duckGain, std::memory_order_relaxed);
        jinglePlaying.store (jingleOn, std::memory_order_relaxed);
    }


    float pl = 0, pr = 0;
    for (int i = 0; i < n; ++i) { pl = std::max (pl, std::abs (mL[i])); pr = std::max (pr, std::abs (mR[i])); }
    atomicMax (masterPeakL, pl); atomicMax (masterPeakR, pr);
    {
        const float red = limiter.takeReduction();
        float old = limiterReduction.load (std::memory_order_relaxed);
        while (red < old && ! limiterReduction.compare_exchange_weak (old, red)) {}
    }

    // escucha de comparación (A/B/lo quitado): encima de todo, sin pasar por el limitador de la música
    if (auto* au = audition.load (std::memory_order_acquire); au != nullptr && au->playing.load (std::memory_order_relaxed) && au->a.getNumSamples() > 1)
    {
        const double srd = sampleRate.load();
        double p = au->pos.load (std::memory_order_relaxed);
        if (const double sk = au->seekTo.exchange (-1.0); sk >= 0) p = sk;
        const double dA = au->durA();
        const double ls = au->loopStart.load (std::memory_order_relaxed), le = au->loopEnd.load (std::memory_order_relaxed);
        const int w = au->which.load (std::memory_order_relaxed);
        const float vol = au->volume.load (std::memory_order_relaxed);
        const float ga = au->gainA.load (std::memory_order_relaxed), gb = au->gainB.load (std::memory_order_relaxed), gc = au->gainC.load (std::memory_order_relaxed);
        const bool toMaster = au->route.load (std::memory_order_relaxed) == 1;
        float* oL = toMaster ? mL : cL; float* oR = toMaster ? mR : cR;
        const float step = (float) (1.0 / (0.01 * srd));   // 10 ms para pasar de una a otra (sin clics)
        auto read = [] (const juce::AudioBuffer<float>& b, double rate, double t, int ch)
        {
            const int nb = b.getNumSamples();
            if (nb < 2) return 0.0f;
            const double x = t * rate;
            const int i = (int) x;
            if (i < 0 || i + 1 >= nb) return 0.0f;
            const float* d = b.getReadPointer (juce::jmin (ch, b.getNumChannels() - 1));
            const float f = (float) (x - i);
            return d[i] + (d[i + 1] - d[i]) * f;
        };
        const double durB = au->b.getNumSamples() / au->rateB, durC = au->c.getNumSamples() / au->rateC;
        for (int i = 0; i < n; ++i)
        {
            for (int k = 0; k < 3; ++k) { const float tgt = k == w ? 1.0f : 0.0f; au->g[k] += juce::jlimit (-step, step, tgt - au->g[k]); }
            float l = 0, r = 0;
            if (au->g[0] > 0) { l += au->g[0] * ga * read (au->a, au->rateA, p, 0); r += au->g[0] * ga * read (au->a, au->rateA, p, 1); }
            const double tb = dA > 0 ? p * durB / dA : p;   // B puede durar distinto (velocidad corregida)
            if (au->g[1] > 0) { l += au->g[1] * gb * read (au->b, au->rateB, tb, 0); r += au->g[1] * gb * read (au->b, au->rateB, tb, 1); }
            const double tc = dA > 0 && durC > 0 ? p * durC / dA : p;
            if (au->g[2] > 0) { l += au->g[2] * gc * read (au->c, au->rateC, tc, 0); r += au->g[2] * gc * read (au->c, au->rateC, tc, 1); }
            oL[i] += juce::jlimit (-1.0f, 1.0f, l * vol);
            oR[i] += juce::jlimit (-1.0f, 1.0f, r * vol);
            p += 1.0 / srd;
            if (le > ls && ls >= 0 && p >= le) p = ls;
            if (p >= dA) { p = dA; au->playing.store (false, std::memory_order_relaxed); break; }
        }
        au->pos.store (p, std::memory_order_relaxed);
    }

    // 4) auriculares y salida
    const int mode = globals.headphoneMode.load (std::memory_order_relaxed);
    for (int i = 0; i < n; ++i)
    {
        const float cm = cueMixS.next(), hg = headGainS.next();
        const float hl = (cL[i] * (1.0f - cm) + mL[i] * cm) * hg;
        const float hr = (cR[i] * (1.0f - cm) + mR[i] * cm) * hg;
        cL[i] = juce::jlimit (-1.0f, 1.0f, hl);
        cR[i] = juce::jlimit (-1.0f, 1.0f, hr);
    }
    if (mode != 0)
    {
        // energía que llega a los auriculares (para el cuidado del oído)
        double e = 0;
        for (int i = 0; i < n; ++i) e += 0.5 * ((double) cL[i] * cL[i] + (double) cR[i] * cR[i]);
        double old = headEnergy.load (std::memory_order_relaxed);
        while (! headEnergy.compare_exchange_weak (old, old + e, std::memory_order_relaxed)) {}
        headSamples.fetch_add (n, std::memory_order_relaxed);
    }

    for (int ch = 0; ch < numOut; ++ch)
        if (out[ch] != nullptr) juce::FloatVectorOperations::clear (out[ch] + offset, n);

    if (mode == 2 && numOut >= 2)
    {
        for (int i = 0; i < n; ++i)
        {
            out[0][offset + i] = 0.5f * (cL[i] + cR[i]);
            out[1][offset + i] = 0.5f * (mL[i] + mR[i]);
        }
    }
    else
    {
        if (numOut >= 1 && out[0] != nullptr) juce::FloatVectorOperations::copy (out[0] + offset, mL, n);
        if (numOut >= 2 && out[1] != nullptr) juce::FloatVectorOperations::copy (out[1] + offset, mR, n);
        if (mode == 1 && numOut >= 4 && out[2] != nullptr && out[3] != nullptr)
        {
            juce::FloatVectorOperations::copy (out[2] + offset, cL, n);
            juce::FloatVectorOperations::copy (out[3] + offset, cR, n);
        }
    }

    if (auto* t = tap.load (std::memory_order_acquire)) t->push (mL, mR, n);
    if (auto* t = videoTap.load (std::memory_order_acquire)) t->push (mL, mR, n);

    // 5) grabación (cola sin bloqueos de JUCE; el disco se escribe en otro hilo)
    if (auto* w = writer.load (std::memory_order_acquire))
    {
        const float* ptrs[2] = { mL, mR };
        if (w->write (ptrs, n)) recordedSamples.fetch_add (n, std::memory_order_relaxed);
    }
}

// ------------------------------------------------------------------------------------------------
bool AudioEngine::startRecording (const juce::File& file)
{
    stopRecording();
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
    if (static_cast<juce::FileOutputStream*> (stream.get())->failedToOpen()) return false;

    juce::WavAudioFormat wav;
    auto w = wav.createWriterFor (stream, juce::AudioFormatWriterOptions{}
                                              .withSampleRate (sampleRate.load())
                                              .withNumChannels (2)
                                              .withBitsPerSample (24));
    if (w == nullptr) return false;

    writerThread.startThread();
    writerOwner = std::make_unique<juce::AudioFormatWriter::ThreadedWriter> (w.release(), writerThread, 1 << 16);
    recordedSamples.store (0);
    recordingFile = file;
    writer.store (writerOwner.get(), std::memory_order_release);
    return true;
}

void AudioEngine::playJingle (SampleData::Ptr s)
{
    JUCE_ASSERT_MESSAGE_THREAD
    retiredSamples.push_back ({ jingleHeld, callbackCount.load() });
    jingleHeld = s;
    Command c; c.type = CmdType::JinglePlay; c.deck = 0; c.sample = s.get();
    queue.push (c);
}

void AudioEngine::stopJingle() { send (CmdType::JingleStop, 0); }

void AudioEngine::MasterTap::push (const float* l, const float* r, int n) noexcept
{
    int s1, n1, s2, n2;
    fifo.prepareToWrite (n, s1, n1, s2, n2);
    if (n1 + n2 < n) dropped.fetch_add (n - n1 - n2, std::memory_order_relaxed);
    int k = 0;
    for (int i = 0; i < n1; ++i, ++k) { data[(size_t) (s1 + i) * 2] = l[k]; data[(size_t) (s1 + i) * 2 + 1] = r[k]; }
    for (int i = 0; i < n2; ++i, ++k) { data[(size_t) (s2 + i) * 2] = l[k]; data[(size_t) (s2 + i) * 2 + 1] = r[k]; }
    fifo.finishedWrite (n1 + n2);
}

int AudioEngine::MasterTap::pull (float* out, int maxFrames) noexcept
{
    int s1, n1, s2, n2;
    fifo.prepareToRead (maxFrames, s1, n1, s2, n2);
    std::memcpy (out, data.data() + (size_t) s1 * 2, (size_t) n1 * 2 * sizeof (float));
    if (n2 > 0) std::memcpy (out + (size_t) n1 * 2, data.data() + (size_t) s2 * 2, (size_t) n2 * 2 * sizeof (float));
    fifo.finishedRead (n1 + n2);
    return n1 + n2;
}

void AudioEngine::setMasterTap (MasterTap* t)
{
    tap.store (t, std::memory_order_release);
    if (t != nullptr) return;
    const auto start = callbackCount.load();
    const auto t0 = juce::Time::getMillisecondCounter();
    while (callbackCount.load() < start + 2 && juce::Time::getMillisecondCounter() - t0 < 300)
        juce::Thread::sleep (1);
}

void AudioEngine::waitForCallbacks()
{
    const auto start = callbackCount.load();
    const auto t0 = juce::Time::getMillisecondCounter();
    while (callbackCount.load() < start + 2 && juce::Time::getMillisecondCounter() - t0 < 300) juce::Thread::sleep (1);
}

void AudioEngine::setMicTap (MasterTap* t)
{
    micTap.store (t, std::memory_order_release);
    if (t == nullptr) waitForCallbacks();
}

void AudioEngine::setInputTap (MasterTap* t, int l, int r)
{
    inputTapL.store (l); inputTapR.store (r);
    inputTap.store (t, std::memory_order_release);
    if (t == nullptr) waitForCallbacks();
}

void AudioEngine::setAudition (Audition* a)
{
    audition.store (a, std::memory_order_release);
    if (a == nullptr) waitForCallbacks();
}

void AudioEngine::setVoiceTap (MasterTap* t)
{
    voiceTap.store (t, std::memory_order_release);
    if (t == nullptr) waitForCallbacks();
}

void AudioEngine::setExternalFx (int slot, ExternalFx* fx)
{
    if (slot < 0 || slot > kNumDecks) return;
    auto* old = extFx[(size_t) slot].exchange (fx, std::memory_order_acq_rel);
    if (old != nullptr && old != fx) waitForCallbacks();
}

void AudioEngine::stopRecording()
{
    if (writer.exchange (nullptr) == nullptr) return;
    // espera a que el hilo de audio termine cualquier bloque que estuviera usando el escritor
    const auto start = callbackCount.load();
    const auto t0 = juce::Time::getMillisecondCounter();
    while (callbackCount.load() < start + 2 && juce::Time::getMillisecondCounter() - t0 < 300)
        juce::Thread::sleep (1);
    writerOwner.reset();   // vacía la cola y cierra el archivo
}
} // namespace torna

namespace torna
{
void AudioEngine::useTimecodeFormat (int format)
{
    if (format < 0) { tcLut.store (nullptr); return; }
    {
        const juce::ScopedLock sl (tcLutLock);
        for (auto& l : tcLuts) if (l->format == format) { tcLut.store (l.get(), std::memory_order_release); return; }
    }
    tcLut.store (nullptr);
    juce::Thread::launch ([this, format]
    {
        auto lut = TimecodeLut::build (format);
        if (lut == nullptr) return;
        const juce::ScopedLock sl (tcLutLock);
        tcLut.store (lut.get(), std::memory_order_release);
        tcLuts.push_back (std::move (lut));
    });
}
}
