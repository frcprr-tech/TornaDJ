#pragma once

#include "Common.h"
#include "Structure.h"
#include <memory>
#include <array>
#include <atomic>
#include <algorithm>

namespace torna
{
/** Un punto de la forma de onda resumida: energía en graves, medios y agudos (0-255) y pico total. */
struct WaveBin
{
    uint8_t low = 0, mid = 0, high = 0, peak = 0;
};

struct TrackAnalysis
{
    double bpm        = 0.0;   // 0 = desconocido
    double firstBeat  = 0.0;   // segundos, primer golpe de la rejilla (módulo un tiempo)
    int    key        = -1;    // 0-11 mayor, 12-23 menor
    float  gainDb     = 0.0f;  // ganancia sugerida para igualar volumen (auto-gain)
    float  energy     = 0.0f;  // 1-10: cuánta «energía» tiene la canción (0 = sin calcular)
    float  lufs       = 0.0f;  // sonoridad integrada EBU R128 (0 = sin medir)
    float  peakDb     = 0.0f;  // pico de muestra (dBFS)
    float  toneLow = 0.0f, toneHigh = 0.0f;   // balance tonal: graves y agudos frente a medios (dB); 0/0 = sin medir
    std::array<float, 10> bands {};           // balance por octavas (31 Hz … 16 kHz), dB relativos a los medios
    bool   hasBands = false;
    float  startSound = -1.0f, endSound = -1.0f;   // primer y último instante con música (s); -1 = sin medir
    std::vector<Section> sections;   // intro, estrofa, coro… (vacío si no hay rejilla)
    /** Rejilla variable: el instante (s) de cada golpe, solo si el tempo cambia (batería en vivo,
        versiones antiguas, ritmos con rubato). Vacío = rejilla fija (bpm + firstBeat). */
    std::vector<double> beats;
    int beatsBar = 0;   // corrección manual de dónde empieza el compás en la rejilla variable
};

/** Cálculos sobre una rejilla variable (sin memoria dinámica: aptos para el hilo de audio). */
namespace beatgrid
{
    /** Número de golpe (con fracción) en el instante t; el golpe i del vector es el número offset + i. */
    inline double indexAt (const std::vector<double>& b, int offset, double t)
    {
        const size_t n = b.size();
        if (n < 2) return 0.0;
        if (t <= b[0]) return offset + (t - b[0]) / (b[1] - b[0]);
        if (t >= b[n - 1]) return offset + (double) (n - 1) + (t - b[n - 1]) / (b[n - 1] - b[n - 2]);
        const size_t i = (size_t) (std::upper_bound (b.begin(), b.end(), t) - b.begin()) - 1;
        return offset + (double) i + (t - b[i]) / (b[i + 1] - b[i]);
    }
    /** Instante del golpe número idx (puede tener fracción). */
    inline double timeOf (const std::vector<double>& b, int offset, double idx)
    {
        const size_t n = b.size();
        if (n < 2) return 0.0;
        const double j = idx - offset;
        if (j <= 0) return b[0] + j * (b[1] - b[0]);
        if (j >= (double) (n - 1)) return b[n - 1] + (j - (double) (n - 1)) * (b[n - 1] - b[n - 2]);
        const size_t i = (size_t) j;
        return b[i] + (j - (double) i) * (b[i + 1] - b[i]);
    }
    /** Duración del golpe que suena en t (segundos). */
    inline double intervalAt (const std::vector<double>& b, double t)
    {
        const size_t n = b.size();
        if (n < 2) return 0.5;
        if (t <= b[0]) return b[1] - b[0];
        if (t >= b[n - 1]) return b[n - 1] - b[n - 2];
        const size_t i = (size_t) (std::upper_bound (b.begin(), b.end(), t) - b.begin()) - 1;
        return b[i + 1] - b[i];
    }
    /** Número del primer golpe del vector según la rejilla fija aproximada (para conservar los compases). */
    inline int offsetFor (const std::vector<double>& b, double bpm, double firstBeat)
    {
        if (b.empty() || bpm <= 0) return 0;
        return (int) std::lround ((b[0] - firstBeat) / (60.0 / bpm));
    }
    juce::String encode (const std::vector<double>& b);
    std::vector<double> decode (const juce::String& s);
}

/**
    Pistas separadas (stems): voz, batería y bajo en 16 bits. El resto ("melodía") se obtiene
    como original - voz - batería - bajo, así que la suma siempre reconstruye la canción exacta.
*/
struct StemSet
{
    enum { Vocals = 0, Drums, Bass, Count };
    std::array<std::array<std::vector<int16_t>, 2>, Count> data;
    juce::String method;   // "DSP" (propio) o "Demucs"

    // --- stems por trozos (Demucs empezando por donde suena) ---
    /** Donde un trozo aún no está listo se usa este otro juego (la separación propia). */
    const StemSet* fallback = nullptr;
    static constexpr int kBlockShift = 16;              // trozos de 65536 muestras (≈ 1,5 s)
    std::unique_ptr<std::atomic<bool>[]> ready;
    size_t numBlocks = 0;
    void makeProgressive (int64_t numSamples)
    {
        numBlocks = (size_t) (numSamples >> kBlockShift) + 1;
        ready.reset (new std::atomic<bool>[numBlocks]);
        for (size_t i = 0; i < numBlocks; ++i) ready[i].store (false);
    }
    bool readyAt (int64_t i) const
    {
        if (ready == nullptr) return true;
        const auto b = (size_t) (juce::jmax<int64_t> (0, i) >> kBlockShift);
        return b < numBlocks && ready[b].load (std::memory_order_acquire);
    }
    float readyFraction() const
    {
        if (ready == nullptr) return 1.0f;
        size_t k = 0; for (size_t i = 0; i < numBlocks; ++i) k += ready[i].load() ? 1 : 0;
        return (float) k / (float) juce::jmax<size_t> (1, numBlocks);
    }
};

/**
    Audio en directo (radio por Internet): un hilo productor (ffmpeg) escribe y el plato lee sin bloqueos.
    Ya viene a la frecuencia del dispositivo.
*/
class LiveStream
{
public:
    explicit LiveStream (int capacityFrames) : fifo (capacityFrames), data ((size_t) capacityFrames * 2) {}
    /** Productor: devuelve los cuadros que cupieron. */
    int push (const float* interleaved, int frames) noexcept
    {
        int s1, n1, s2, n2;
        fifo.prepareToWrite (frames, s1, n1, s2, n2);
        if (n1 > 0) std::copy (interleaved, interleaved + n1 * 2, data.begin() + s1 * 2);
        if (n2 > 0) std::copy (interleaved + n1 * 2, interleaved + (n1 + n2) * 2, data.begin() + s2 * 2);
        fifo.finishedWrite (n1 + n2);
        return n1 + n2;
    }
    /** Consumidor (hilo de audio). */
    int pull (float* L, float* R, int n) noexcept
    {
        int s1, n1, s2, n2;
        fifo.prepareToRead (n, s1, n1, s2, n2);
        for (int i = 0; i < n1; ++i) { L[i] = data[(size_t) (s1 + i) * 2]; R[i] = data[(size_t) (s1 + i) * 2 + 1]; }
        for (int i = 0; i < n2; ++i) { L[n1 + i] = data[(size_t) (s2 + i) * 2]; R[n1 + i] = data[(size_t) (s2 + i) * 2 + 1]; }
        fifo.finishedRead (n1 + n2);
        return n1 + n2;
    }
    void skip (int n) noexcept { int s1, n1, s2, n2; fifo.prepareToRead (n, s1, n1, s2, n2); fifo.finishedRead (n1 + n2); }
    int available() const noexcept { return fifo.getNumReady(); }
    int capacity() const noexcept { return fifo.getTotalSize() - 1; }

    std::atomic<bool> buffering { true };      // esperando a tener colchón (al empezar o tras un corte)
    std::atomic<int> underruns { 0 };
    std::atomic<bool> producerAlive { false };
    int prebufferFrames = 48000;
private:
    juce::AbstractFifo fifo;
    std::vector<float> data;
};

/** Puntos que el usuario guarda en una canción (se recuerdan entre sesiones). */
struct TrackCues
{
    double cue = 0.0;
    std::array<double, kNumHotcues> hotcues { -1, -1, -1, -1, -1, -1, -1, -1 };
};

/**
    Canción decodificada en memoria. Es inmutable una vez creada: el hilo de audio y la interfaz
    la leen a la vez sin bloqueos. Su vida la controla el hilo de mensajes (recuento de referencias).
*/
class TrackData : public juce::ReferenceCountedObject
{
public:
    using Ptr = juce::ReferenceCountedObjectPtr<TrackData>;

    juce::File file;
    juce::String title, artist;
    juce::AudioBuffer<float> audio;          // siempre 2 canales
    double sampleRate = 44100.0;
    int64_t numSamples = 0;

    std::vector<WaveBin> wave;
    double wavePerSecond = 150.0;

    TrackAnalysis analysis;
    TrackCues cues;
    int serial = 0;
    int deckIndex = -1;

    /** Stems: se publican una vez listos (el hilo de audio los lee sin bloqueos). Pueden sustituirse por
        otros de mayor calidad: los anteriores siguen vivos hasta que se destruye la pista. */
    std::atomic<const StemSet*> stems { nullptr };
    void publishStems (std::unique_ptr<StemSet> s)   // solo hilo de mensajes
    {
        stemStore.push_back (std::move (s));
        stems.store (stemStore.back().get(), std::memory_order_release);
    }
    std::vector<std::unique_ptr<StemSet>> stemStore;

    /** Radio en directo: si existe, el plato reproduce este flujo en lugar de «audio». */
    std::shared_ptr<LiveStream> live;
    bool isLive() const { return live != nullptr; }

    double durationSeconds() const { return sampleRate > 0 ? (double) numSamples / sampleRate : 0.0; }

    // ---- audio compacto: 16 bits en memoria (la mitad de RAM que en coma flotante) ----
    /** Tras cargar y analizar, el audio puede guardarse en 16 bits: `audio` queda vacío y se lee con sample()/readFloat().
        La ganancia por pista evita recortar los picos de MP3 que pasan de 0 dBFS; con un ruido de cuantización
        a −96 dB (con dither), por debajo de lo que reproduce una tarjeta de sonido de DJ. */
    std::vector<int16_t> pcm16[2];
    /** Cuánto tardó la carga y en qué se fue el tiempo (para rendimiento.log). */
    juce::String loadTiming;
    bool healthFixed = false;   // se le aplicaron los arreglos de salud al cargar
    float pcmGain = 1.0f / 32767.0f;
    bool isCompact() const { return ! pcm16[0].empty(); }
    /** Ajuste global (Ajustes › Sonido): compactar las pistas al cargarlas. */
    static std::atomic<bool>& compactInMemory() { static std::atomic<bool> on { true }; return on; }

    inline float sample (int c, int64_t i) const
    {
        if (i < 0 || i >= numSamples) return 0.0f;
        if (isCompact()) return pcm16[c][(size_t) i] * pcmGain;
        return audio.getReadPointer (c)[i];
    }
    void readFloat (int c, int64_t start, int count, float* dest) const
    {
        for (int k = 0; k < count; ++k) dest[k] = sample (c, start + k);
    }
    /** Copia en coma flotante (para procesos que la necesitan entera; ocupa la memoria de siempre mientras dure). */
    juce::AudioBuffer<float> toFloat() const
    {
        if (! isCompact()) return audio;
        juce::AudioBuffer<float> b (2, (int) numSamples);
        for (int c = 0; c < 2; ++c) readFloat (c, 0, (int) numSamples, b.getWritePointer (c));
        return b;
    }
    /** Pasa `audio` a 16 bits (solo antes de publicar la pista: es inmutable después). */
    void makeCompact()
    {
        if (isCompact() || audio.getNumChannels() < 2 || numSamples <= 0) return;
        float peak = 1.0f;
        for (int c = 0; c < 2; ++c) peak = std::max (peak, audio.getMagnitude (c, 0, (int) numSamples));
        pcmGain = peak / 32767.0f;
        const float inv = 1.0f / pcmGain;
        juce::uint32 seed = 0x1234567u;
        for (int c = 0; c < 2; ++c)
        {
            pcm16[c].resize ((size_t) numSamples);
            const float* x = audio.getReadPointer (c);
            for (int64_t i = 0; i < numSamples; ++i)
            {
                // dither triangular de ±1 bit: los finales que se desvanecen no se vuelven ásperos
                seed = seed * 1664525u + 1013904223u; const float r1 = (float) (seed >> 8) * (1.0f / 16777216.0f);
                seed = seed * 1664525u + 1013904223u; const float r2 = (float) (seed >> 8) * (1.0f / 16777216.0f);
                const float v = x[i] * inv + (r1 - r2);
                pcm16[c][(size_t) i] = (int16_t) juce::jlimit (-32767, 32767, (int) std::lround (v));
            }
        }
        audio.setSize (0, 0);
    }
};
} // namespace torna
