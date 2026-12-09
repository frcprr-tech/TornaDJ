#pragma once
#include "ToneEq.h"

#include "EngineTypes.h"
#include "dsp/Effects.h"
#include "dsp/TimeStretch.h"
#include "dsp/Source.h"

namespace torna
{
/**
    Plato de reproducción. TODOS sus métodos se llaman exclusivamente desde el hilo de audio
    (el motor le pasa los comandos que llegan por la cola sin bloqueos). Nunca reserva memoria
    ni bloquea fuera de prepare().
*/
class Deck
{
public:
    void prepare (double deviceSampleRate);
    void setTrack (TrackData* t);
    TrackData* getTrack() const { return track; }

    // --- transporte ---
    void play();
    void pause();
    void togglePlay();
    void cueDown();
    void cueUp();
    void seekSeconds (double s);
    void hotcue (int i, bool quantize);
    void hotcueClear (int i);
    void loopAuto (bool quantize);
    void loopIn (bool quantize);
    void loopOut (bool quantize);
    void loopExit();
    void loopResize (int delta);
    // pads de actuación: redoble (roll) y slicer en modo «slip» (al soltar, la canción sigue donde iba),
    // y bucles de tamaño fijo
    void padRoll (double beats);
    void padSlice (int slice);
    void padRelease();
    void padLoop (double beats);
    bool isSlipping() const { return slip.active; }
    void scratchBegin();
    void scratchMove (double seconds);
    void scratchEnd();
    void jog (double ticks);
    void bpmScale (double k);
    void setDownbeat();
    void nudgePhase (double samplesDelta);
    void gridShift (double seconds);
    void setBpm (double v);

    // --- información para sync ---
    bool isPlaying() const { return playing; }
    bool hasBeatgrid() const { return track != nullptr && bpm > 0.0; }
    double getBpm() const { return localBpm(); }
    double getTempo() const { return currentTempo; }
    double beatPhase() const;                 // en tiempos (con parte fraccionaria)
    double beatLengthSamples() const;         // muestras de archivo por tiempo

    /** Renderiza n muestras (post EQ/filtro/efectos, antes del fader). */
    void render (float* L, float* R, int n, DeckParams& p, const GlobalParams& g);

    void publish (DeckState& s);

private:
    void setPosition (double newPos);
    double snap (double pos) const;
    void markCuesChanged() { ++cuesVersion; }
    void generateSource (float* L, float* R, int n, DeckParams& p);

    TrackData* track = nullptr;
    double sr = 48000.0;
    double pos = 0.0;                 // muestras del archivo
    bool playing = false, cuePreview = false;
    double cuePos = 0.0;
    std::array<double, kNumHotcues> hot {};
    dsp::LoopRegion loop;
    struct Slip { bool active = false; double ghost = 0.0, window = -1.0; dsp::LoopRegion saved; int savedIndex = 0; } slip;
    void slipBegin();
    bool loopInSet = false; double loopInPos = 0.0;
    int loopIndex = kDefaultLoopIndex;
    double bpm = 0.0, firstBeat = 0.0; // segundos
    tone::GraphicEq matchEq;   // «Sonido parejo»: 10 bandas hacia la curva del género (cambios suaves)
    bool matchReady = false;
    // rejilla variable (apunta a los golpes de la pista; null = rejilla fija)
    const std::vector<double>* vbeats = nullptr;
    int vOffset = 0;
    double vShift = 0.0;   // corrimiento manual de la rejilla variable (s)
    /** Al editar la rejilla de una pista con tempo variable, se fija primero al tempo del momento. */
    void flattenGrid();
    double localBpm() const;
    double currentTempo = 1.0;
    int cuesVersion = 0;

    // scratch / jog
    bool scratching = false, wasPlayingBeforeScratch = false;
    double scratchTarget = 0.0, scratchVel = 0.0, jogBend = 0.0, vinylVel = 0.0;
    OnePole scratchGain;

    // generación de la señal
    dsp::TimeStretcher stretcher;
    bool usingStretch = false;
    dsp::Source src;
    std::array<float, 4> stemGain { 1, 1, 1, 1 };
    double lastPitchFactor = 1.0;
    dsp::Declicker declickL, declickR;
    OnePole transport;    // envolvente de arranque/parada (evita chasquidos)
    double lastStep = 0.0;

    // cadena de mezcla
    OnePole trimGain, gLow, gMid, gHigh, cutoff;
    dsp::Isolator isoL, isoR;
    dsp::Svf filtL, filtR;
    int filterMode = 0;   // -1 LP, 0 nada, 1 HP
    struct FxChain
    {
        dsp::Echo echo; dsp::Reverb reverb; dsp::Flanger flanger; dsp::BeatGate gate;
        dsp::Phaser phaser; dsp::Bitcrusher crusher; dsp::Repeater repeater; dsp::LfoFilter lfo; dsp::Brake brake;
        dsp::PingPong pingpong; dsp::Chorus chorus; dsp::Distortion dist; dsp::AutoPan autopan; dsp::NoiseRiser noise; dsp::Spinback spin;
        void prepare (double sr)
        {
            echo.prepare (sr); reverb.prepare (sr); flanger.prepare (sr); gate.prepare (sr);
            phaser.prepare (sr); crusher.prepare (sr); repeater.prepare (sr); lfo.prepare (sr); brake.prepare (sr);
            pingpong.prepare (sr); chorus.prepare (sr); dist.prepare (sr); autopan.prepare (sr); noise.prepare (sr); spin.prepare (sr);
        }
        void process (float* L, float* R, int n, dsp::FxContext c, int type, bool on)
        {
            auto run = [&] (auto& fx, FxType t) { c.on = on && type == (int) t; fx.process (L, R, n, c); };
            run (echo, FxType::Echo); run (reverb, FxType::Reverb); run (flanger, FxType::Flanger); run (gate, FxType::Gate);
            run (phaser, FxType::Phaser); run (crusher, FxType::Crusher); run (repeater, FxType::Repeater);
            run (lfo, FxType::LfoFilter); run (brake, FxType::Brake);
            run (pingpong, FxType::PingPong); run (chorus, FxType::Chorus); run (dist, FxType::Distortion);
            run (autopan, FxType::AutoPan); run (noise, FxType::Noise); run (spin, FxType::Spinback);
        }
    };
    FxChain fx1, fx2;
    float peakL = 0, peakR = 0;
};
} // namespace torna
