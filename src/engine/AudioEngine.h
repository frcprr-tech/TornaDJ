#pragma once

#include "Deck.h"
#include "Timecode.h"
#include "TimecodePosition.h"
#include <juce_audio_devices/juce_audio_devices.h>

namespace torna
{
/**
    Cola de comandos hacia el hilo de audio. Varios hilos pueden escribir (interfaz y MIDI) y
    se serializan entre ellos con un spinlock; el hilo de audio lee SIN bloquear nunca.
*/
class CommandQueue
{
public:
    bool push (const Command& c)
    {
        const juce::SpinLock::ScopedLockType sl (producerLock);
        int s1, n1, s2, n2;
        fifo.prepareToWrite (1, s1, n1, s2, n2);
        if (n1 + n2 < 1) return false;
        buffer[(size_t) (n1 > 0 ? s1 : s2)] = c;
        fifo.finishedWrite (1);
        return true;
    }
    template <typename Fn> void drain (Fn&& fn)
    {
        int s1, n1, s2, n2;
        fifo.prepareToRead (fifo.getNumReady(), s1, n1, s2, n2);
        for (int i = 0; i < n1; ++i) fn (buffer[(size_t) (s1 + i)]);
        for (int i = 0; i < n2; ++i) fn (buffer[(size_t) (s2 + i)]);
        fifo.finishedRead (n1 + n2);
    }
private:
    static constexpr int capacity = 2048;
    juce::AbstractFifo fifo { capacity };
    std::array<Command, capacity> buffer {};
    juce::SpinLock producerLock;
};

/**
    Motor de audio: recibe la llamada del dispositivo (hilo de tiempo real), procesa los dos
    platos, el mezclador, los auriculares, el limitador y la grabación.
*/
class AudioEngine : public juce::AudioIODeviceCallback,
                    private juce::Timer
{
public:
    /** Solo para pruebas: hasta ese instante (ms) el motor no atiende órdenes ni suena. */
    /** Llamadas de audio que llegaron tarde (el sistema de sonido tardó en pedir el siguiente trozo: suele oírse
        como un tropiezo aunque la tarjeta no cuente un «xrun»). */
    std::atomic<int> lateCallbacks { 0 };
    std::atomic<float> worstLateMs { 0 }, lastBufferMs { 0 };
    static std::atomic<juce::uint32>& testStallUntil() { static std::atomic<juce::uint32> t { 0 }; return t; }
    AudioEngine();
    ~AudioEngine() override;

    // --- API para la interfaz / MIDI (cualquier hilo salvo el de audio) ---
    void send (CmdType t, int deck, double value = 0.0) { queue.push ({ t, deck, value, nullptr }); }

    /** Carga una pista (solo hilo de mensajes). El motor mantiene viva la pista mientras suene. */
    void loadTrack (int deck, TrackData::Ptr t);
    /** Pista que suena ahora mismo en el plato (solo hilo de mensajes). */
    TrackData::Ptr getTrack (int deck) const { return current[(size_t) deck]; }

    /** Sampler: carga un sonido en un pad (hilo de mensajes). */
    void loadSample (int slot, SampleData::Ptr s);
    SampleData::Ptr getSample (int slot) const { return slotHeld[(size_t) slot]; }
    std::array<std::atomic<bool>, kNumSamplerSlots> samplerPlaying {};

    DeckParams&  params (int deck) { return deckParams[(size_t) deck]; }
    DeckState&   state (int deck)  { return deckStates[(size_t) deck]; }
    GlobalParams& global()         { return globals; }

    std::atomic<float> masterPeakL { 0 }, masterPeakR { 0 }, limiterReduction { 1.0f };
    std::atomic<float> micPeak { 0 }, duckNow { 1.0f };
    std::atomic<double> headEnergy { 0 };     // suma de cuadrados de la salida de auriculares (la interfaz la lee y la pone a 0)
    std::atomic<juce::int64> headSamples { 0 };
    std::atomic<bool> jinglePlaying { false };
    /** Locución o jingle por encima de la música (la música baja mientras suena). */
    void playJingle (SampleData::Ptr s);
    void stopJingle();
    double getSampleRate() const { return sampleRate.load(); }
    int getNumOutputs() const { return numOutputs.load(); }

    // --- grabación de la mezcla ---
    bool startRecording (const juce::File& file);
    void stopRecording();
    bool isRecording() const { return writer.load() != nullptr; }
    double recordingSeconds() const { return recordedSamples.load() / juce::jmax (1.0, sampleRate.load()); }
    juce::File getRecordingFile() const { return recordingFile; }

    // --- salida de la mezcla para emisión en directo (un consumidor, sin bloqueos) ---
    struct MasterTap
    {
        explicit MasterTap (int frames) : fifo (frames), data ((size_t) frames * 2) {}
        juce::AbstractFifo fifo;
        std::vector<float> data;          // intercalado L R
        std::atomic<juce::int64> dropped { 0 };
        void push (const float* l, const float* r, int n) noexcept;
        int pull (float* interleaved, int maxFrames) noexcept;
    };
    void setMasterTap (MasterTap* t);
    /** Segunda toma del master (la emisión en vídeo), independiente de la de Icecast. */
    void setVideoTap (MasterTap* t) { videoTap.store (t, std::memory_order_release); if (t == nullptr) waitForCallbacks(); }
    /** Toma del micrófono (mono en los dos canales) para puntuar el karaoke. */
    void setMicTap (MasterTap* t);    // nullptr para quitarla; espera a que el hilo de audio la suelte
    /** Toma del micrófono para el control por voz: no depende de que el micrófono del animador esté
        encendido y NUNCA se oye por los altavoces. */
    void setVoiceTap (MasterTap* t);
    /** Efecto externo (plugin) de un plato (0-3) o del master (kNumDecks). nullptr lo quita; al quitarlo
        espera a que el hilo de audio lo suelte, así que después se puede destruir. */
    static constexpr int kMasterFxSlot = kNumDecks;
    void setExternalFx (int slot, ExternalFx* fx);
    ExternalFx* getExternalFx (int slot) const { return extFx[(size_t) slot].load(); }

    /** Entrada estéreo cruda (dos canales de la tarjeta) para grabar un disco o un casete. */
    void setInputTap (MasterTap* t, int channelL, int channelR);

    /** Escucha de comparación: suena A (original), B (procesado) o C (lo que se quitó), cambiando al instante y en
        el mismo punto, por los auriculares o por la salida principal. Lo maneja la interfaz con los atómicos. */
    struct Audition
    {
        juce::AudioBuffer<float> a, b, c;      // estéreo
        double rateA = 44100, rateB = 44100, rateC = 44100;
        std::atomic<int> which { 0 };          // 0 A · 1 B · 2 C
        std::atomic<bool> playing { false };
        std::atomic<double> pos { 0 };         // segundos (en el tiempo de A)
        std::atomic<double> seekTo { -1 };
        std::atomic<double> loopStart { -1 }, loopEnd { -1 };
        std::atomic<float> gainA { 1 }, gainB { 1 }, gainC { 1 }, volume { 1 };
        std::atomic<int> route { 0 };          // 0 auriculares · 1 salida principal
        float g[3] { 1, 0, 0 };                // (hilo de audio) mezcla suave al cambiar
        double durA() const { return a.getNumSamples() / rateA; }
    };
    void setAudition (Audition* a);            // nullptr la quita; espera a que el hilo de audio la suelte

    // --- procesado sin dispositivo (pruebas y modo silencioso) ---
    void prepareOffline (double sr, int blockSize);
    void renderOffline (float* const* outs, int numOuts, int numSamples);

    // juce::AudioIODeviceCallback
    void audioDeviceIOCallbackWithContext (const float* const* in, int numIn, float* const* out, int numOut,
                                           int numSamples, const juce::AudioIODeviceCallbackContext&) override;
    void audioDeviceAboutToStart (juce::AudioIODevice* device) override;
    void audioDeviceStopped() override;

private:
    void prepare (double sr);
    void processCommands();
    void handle (const Command& c);
    void doSync (int deck);
    void renderChunk (float* const* out, int numOut, int offset, int n);
    void timerCallback() override;

    std::array<Deck, kNumDecks> decks;
    std::array<DeckParams, kNumDecks> deckParams;
    std::array<DeckState, kNumDecks> deckStates;
    GlobalParams globals;
    CommandQueue queue;
    dsp::Limiter limiter;
    std::array<OnePole, kNumDecks> faderGain, xfGain;
    OnePole masterGain, cueMixS, headGainS;
    tone::GraphicEq masterEq;     // ecualizador de 10 bandas del master
    float masterEqTrim = 1.0f;    // al subir bandas, el volumen general baja la mitad de lo subido (el limitador no aprieta)

    juce::AudioBuffer<float> deckBuf, mixBuf, cueBuf;
    std::atomic<double> sampleRate { 48000.0 };
    double lastCallbackMs = 0;   // solo del hilo de audio
    std::atomic<int> numOutputs { 2 };
    std::atomic<juce::uint64> callbackCount { 0 };
public:
    /** Reloj de audio: segundos realmente procesados (no depende de la interfaz ni de la carga del sistema). */
    double audioClock() const { const double sr = getSampleRate(); return sr > 0 ? (double) samplesRendered.load (std::memory_order_relaxed) / sr : 0.0; }
private:
    std::atomic<juce::int64> samplesRendered { 0 };

    // sampler (hilo de audio)
    std::array<SampleData*, kNumSamplerSlots> slotData {};
    std::array<double, kNumSamplerSlots> slotPos {};
    std::array<bool, kNumSamplerSlots> slotOn {};
    OnePole samplerGain;
    // sampler (hilo de mensajes)
    std::array<SampleData::Ptr, kNumSamplerSlots> slotHeld;
    std::vector<std::pair<SampleData::Ptr, juce::uint64>> retiredSamples;
    SampleData::Ptr jingleHeld;
    SampleData* jingleData = nullptr;
    double jinglePos = 0;
    bool jingleOn = false;
    const float* const* inPtrs = nullptr;
    int inCount = 0;
    float micEnv = 0, micHpState = 0, micHpPrev = 0, duckGain = 1.0f, limitGain = 1.0f;

    // gestión de vida de las pistas (hilo de mensajes)
    juce::ReferenceCountedArray<TrackData> held;
    std::array<TrackData::Ptr, kNumDecks> current;
    std::atomic<int> nextSerial { 1 };

    std::atomic<MasterTap*> tap { nullptr }, micTap { nullptr }, voiceTap { nullptr }, videoTap { nullptr };
    std::array<std::atomic<ExternalFx*>, kNumDecks + 1> extFx {};
public:
    std::array<TimecodeDecoder, kNumDecks> timecode;   // lectores de vinilo de control (la interfaz solo lee su osciloscopio)
    std::array<TimecodePosition, kNumDecks> timecodePos;
    /** Elige el formato del disco para el modo absoluto (prepara su tabla en segundo plano). -1 = ninguno. */
    void useTimecodeFormat (int format);
    int timecodeFormatReady() const { auto* l = tcLut.load(); return l != nullptr ? l->format : -1; }
    std::atomic<const TimecodeLut*> tcLut { nullptr };
    std::vector<std::unique_ptr<TimecodeLut>> tcLuts;   // se conservan: el hilo de audio puede estar usando una
    juce::CriticalSection tcLutLock;
private:
    void waitForCallbacks();
    std::array<float, 4096> micBuf {}, voiceBuf {}, inBufL {}, inBufR {};
    std::atomic<MasterTap*> inputTap { nullptr };
    std::atomic<int> inputTapL { 0 }, inputTapR { 1 };
    std::atomic<Audition*> audition { nullptr };
    // grabación
    juce::TimeSliceThread writerThread { "TornaDJ grabacion" };
    std::atomic<juce::AudioFormatWriter::ThreadedWriter*> writer { nullptr };
    std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> writerOwner;
    std::atomic<juce::int64> recordedSamples { 0 };
    juce::File recordingFile;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AudioEngine)
};
} // namespace torna
