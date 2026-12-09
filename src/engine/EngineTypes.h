#pragma once
#include <array>

#include "TrackData.h"

namespace torna
{
enum class FxType : int { Echo = 0, Reverb, Flanger, Gate, Phaser, Crusher, Repeater, LfoFilter, Brake, PingPong, Chorus, Distortion, AutoPan, Noise, Spinback, Count };

/**
    Parámetros continuos de un plato. Los escribe la interfaz o la controladora MIDI
    (cualquier hilo) y los lee el hilo de audio una vez por bloque. Todos son atómicos:
    no hay bloqueos entre hilos.
*/
struct DeckParams
{
    std::atomic<float> volume { 0.8f };     // fader de canal 0-1
    std::atomic<float> gain   { 0.0f };     // -1..1  (±12 dB)
    std::atomic<float> eqHigh { 0.0f }, eqMid { 0.0f }, eqLow { 0.0f };   // -1 (kill) .. 1 (+6 dB)
    std::atomic<float> filter { 0.0f };     // -1 paso bajo .. 0 nada .. 1 paso alto
    std::atomic<float> pitch  { 0.0f };     // %
    std::atomic<int>   padMode { 0 };       // 0 hot cues · 1 redoble · 2 slicer · 3 bucles · 4 sampler
    std::atomic<float> pitchRange { 8.0f }; // ±%
    std::atomic<float> bend   { 0.0f };     // empujón temporal (fracción)
    std::atomic<bool>  keylock { true };
    std::atomic<bool>  pfl     { false };   // escucha por auriculares
    std::atomic<int>   fxType  { 0 };
    std::atomic<bool>  fxOn    { false };
    std::atomic<float> fxMix   { 0.5f };
    std::atomic<float> fxParam { 0.5f };
    // segunda ranura de efecto
    std::atomic<int>   fx2Type { 4 };
    std::atomic<bool>  fx2On { false };
    std::atomic<float> fx2Mix { 0.5f }, fx2Param { 0.5f };
    std::atomic<float> keyShift { 0.0f };    // semitonos (-6..+6)
    std::array<std::atomic<float>, 4> stem { 1.0f, 1.0f, 1.0f, 1.0f };   // voz, batería, bajo, melodía
    std::atomic<int>   xfAssign { 0 };       // lado del crossfader: 0 izquierda, 1 sin crossfader, 2 derecha
    // vinilo de control (DVS, modo relativo)
    std::atomic<bool>  vinylOn { false };
    std::atomic<int>   vinylInput { 0 };     // par de entradas: 0 = 1-2, 1 = 3-4, 2 = 5-6, 3 = 7-8
    std::atomic<bool>  vinylInvert { false };
    std::atomic<float> vinylSpeed { 0.0f };  // lo publica el motor (velocidad medida del disco)
    std::atomic<float> vinylQuality { 0.0f };
    std::atomic<bool>  vinylAbsolute { false };
    std::atomic<bool>  vocalsHqOnly { false };
    std::atomic<float> matchLowDb { 0.0f }, matchHighDb { 0.0f };   // (ya no se usan: ver matchBandDb)
    std::array<std::atomic<float>, 10> matchBandDb {};   // «Sonido parejo»: ecualizador de 10 bandas hacia la curva del género   // «Sonido parejo»: corrección tonal de esta canción    // karaoke: la voz solo se quita donde hay stems de IA (Demucs)   // modo absoluto: la posición del disco manda (dejar caer la aguja)
    std::atomic<double> vinylPos { -1.0 };        // lo publica el motor: segundos del disco, -1 si no se lee
};

/**
    Efecto externo (plugin LV2, VST3 o LADSPA) colgado de un plato o del master. Lo crea la interfaz;
    el hilo de audio solo llama a process(). */
struct ExternalFx
{
    virtual ~ExternalFx() = default;
    virtual void process (float* L, float* R, int n) noexcept = 0;
};

constexpr int kNumSamplerSlots = 8;
enum PadMode { PadCues = 0, PadRollMode, PadSlicerMode, PadLoopMode, PadSamplerMode, kNumPadModes };
constexpr std::array<double, 8> kRollSizes { 0.0625, 0.125, 0.25, 0.5, 1.0, 2.0, 4.0, 8.0 };
constexpr std::array<double, 8> kPadLoopSizes { 0.125, 0.25, 0.5, 1.0, 2.0, 4.0, 8.0, 16.0 };

/** Sonido del sampler (inmutable, con recuento de referencias). */
class SampleData : public juce::ReferenceCountedObject
{
public:
    using Ptr = juce::ReferenceCountedObjectPtr<SampleData>;
    juce::String name;
    juce::AudioBuffer<float> audio;   // estéreo
    double sampleRate = 48000.0;
};

struct GlobalParams
{
    std::atomic<float> crossfader { 0.5f };
    std::atomic<float> master     { 1.0f };   // 0..1.5
    std::atomic<float> cueMix     { 0.0f };   // 0 = solo cue, 1 = solo master
    std::atomic<float> headVolume { 0.8f };
    std::atomic<int>   headphoneMode { 0 };   // 0 apagado, 1 canales 3-4, 2 dividido (izq. auriculares / der. master)
    std::atomic<bool>  quantize { true };
    std::atomic<bool>  autoGain { true };
    std::atomic<bool>  toneMatch { true };   // «Sonido parejo»: corrige graves y agudos hacia el promedio de la colección
    std::atomic<float> samplerVolume { 0.8f };
    // micrófono del animador y locuciones
    std::atomic<bool>  micOn { false };
    std::atomic<float> micGain { 1.0f };          // 0..3
    std::atomic<float> duckLevel { 0.3f };        // la música baja a esto mientras hablas (0..1)
    std::atomic<float> duckThreshold { 0.03f };   // nivel del micrófono que se considera «hablando»
    std::atomic<float> jingleVolume { 1.0f };
    std::atomic<bool>  syncDisabled { false };   // escuela DJ: practicar sin SYNC
    // vinilo de control: frecuencia del tono del timecode × revoluciones (1000 Hz Serato a 33⅓)
    std::atomic<float> timecodeHz { 1000.0f };
    // límite de volumen (por horario o manual): 1 = sin límite
    std::atomic<float> volumeLimit { 1.0f };
    // ecualizador del master (10 bandas, dB, ±12): cambia todo lo que sale por el master, nunca los archivos
    std::atomic<bool>  masterEqOn { false };
    std::array<std::atomic<float>, 10> masterEqDb {};
};

/** Estado que el hilo de audio publica para la interfaz (solo lectura desde fuera). */
struct DeckState
{
    std::atomic<double> position { 0.0 };    // segundos
    std::atomic<double> duration { 0.0 };
    std::atomic<bool>   playing  { false };
    std::atomic<bool>   loopActive { false };
    std::atomic<bool>   slipping { false };   // un pad de redoble/slicer está apretado
    std::atomic<double> loopStart { 0.0 }, loopEnd { 0.0 };
    std::atomic<bool>   loopInSet { false };
    std::atomic<double> loopIn { 0.0 };
    std::atomic<int>    loopIndex { kDefaultLoopIndex };
    std::atomic<double> cue { 0.0 };
    std::array<std::atomic<double>, kNumHotcues> hotcues;
    std::atomic<double> bpm { 0.0 };         // BPM original de la canción (corregible con ½ / ×2)
    std::atomic<double> firstBeat { 0.0 };   // con rejilla variable: el equivalente local (bpm y fase del momento)
    std::atomic<bool>   gridVariable { false };
    std::atomic<double> gridShift { 0.0 };   // corrimiento manual de la rejilla variable (s)
    std::atomic<int>    gridBar { 0 };
    std::atomic<double> tempo { 1.0 };       // factor de velocidad efectivo
    std::atomic<int>    trackSerial { 0 };
    std::atomic<float>  peakL { 0 }, peakR { 0 };
    std::atomic<bool>   atCue { false };
    std::atomic<int>    cuesVersion { 0 };
    std::atomic<bool>   stemsActive { false };   // alguna banda de stems silenciada   // cambia cuando el usuario modifica cue/hot cues

    DeckState() { for (auto& h : hotcues) h.store (-1.0); }
};

enum class CmdType : uint8_t
{
    Load, TogglePlay, Play, Pause, CueDown, CueUp, Seek, Hotcue, HotcueClear,
    LoopAuto, LoopIn, LoopOut, LoopExit, LoopHalf, LoopDouble,
    Sync, ScratchBegin, ScratchMove, ScratchEnd, Jog, BpmScale, SetDownbeat, ResetPitch,
    GridShift, SetBpm, SamplerLoad, SamplerTrigger, SamplerStop, JinglePlay, JingleStop,
    PadRoll, PadSlice, PadRelease, PadLoop, Pad, PadUp
};

struct Command
{
    CmdType type = CmdType::Play;
    int deck = 0;
    double value = 0.0;
    TrackData* track = nullptr;
    SampleData* sample = nullptr;
};
} // namespace torna
