#include "StemSeparator.h"
#include <thread>
#include <algorithm>
#include <map>
#include <chrono>
#include "dsp/Filters.h"
#include <juce_dsp/juce_dsp.h>
#include <juce_events/juce_events.h>
#include "Components.h"

namespace torna::stems
{
namespace
{
inline float smoothStep (float x, float a, float b)   // 0 en a, 1 en b
{
    const float t = juce::jlimit (0.0f, 1.0f, (x - a) / (b - a));
    return t * t * (3.0f - 2.0f * t);
}
inline int16_t toI16 (float v) { return (int16_t) juce::jlimit (-32767, 32767, (int) std::lround (v * 32767.0f)); }
}

std::unique_ptr<StemSet> separateDsp (const TrackData& track, const std::atomic<bool>& cancel,
                                      const std::function<void (float)>& progress)
{
    constexpr int order = 12, N = 1 << order, H = N / 4, B = N / 2 + 1, K = 17, half = K / 2;
    const int64_t n = track.numSamples;
    if (n < N) return nullptr;
    const float sr = (float) track.sampleRate;

    juce::dsp::FFT fft (order);
    // calibración de escala forward→inverse (independiente del motor FFT de JUCE)
    float scale = 1.0f;
    {
        std::vector<float> t ((size_t) N * 2, 0.0f);
        t[1] = 1.0f;
        fft.performRealOnlyForwardTransform (t.data(), true);
        fft.performRealOnlyInverseTransform (t.data());
        scale = std::abs (t[1]) > 1.0e-9f ? 1.0f / t[1] : 1.0f;
    }
    std::vector<float> win ((size_t) N);
    for (int i = 0; i < N; ++i) win[(size_t) i] = 0.5f - 0.5f * std::cos (2.0f * kPi * (float) i / (float) N);
    const float olaNorm = scale / 1.5f;   // Σ ventana² con 75 % de solape = 1,5

    // pesos por frecuencia
    std::vector<float> wBass ((size_t) B), wVoc ((size_t) B);
    for (int b = 0; b < B; ++b)
    {
        const float f = b * sr / N;
        wBass[(size_t) b] = 1.0f - smoothStep (f, 140.0f, 280.0f);
        wVoc[(size_t) b] = smoothStep (f, 160.0f, 320.0f) * (1.0f - smoothStep (f, 6000.0f, 11000.0f));
    }

    auto out = std::make_unique<StemSet>();
    out->method = "DSP";
    for (auto& s : out->data) for (auto& c : s) c.assign ((size_t) n, 0);

    struct Frame { std::vector<float> L, R, mag; };
    std::vector<Frame> ring ((size_t) K);
    for (auto& f : ring) { f.L.assign ((size_t) N * 2, 0); f.R.assign ((size_t) N * 2, 0); f.mag.assign ((size_t) B, 0); }

    const int64_t pad = N - H;
    const int F = (int) ((n + pad) / H) + 1;
    auto frameStart = [&] (int f) { return (int64_t) f * H - pad; };

    std::array<std::array<std::vector<float>, 2>, StemSet::Count> acc;
    for (auto& s : acc) for (auto& c : s) c.assign ((size_t) N, 0.0f);
    std::vector<float> tmp ((size_t) N * 2), hMed ((size_t) B), med (K);

    auto analyse = [&] (int f)
    {
        auto& fr = ring[(size_t) (f % K)];
        const int64_t s0 = frameStart (f);
        for (int c = 0; c < 2; ++c)
        {
            auto& buf = c == 0 ? fr.L : fr.R;
            std::fill (buf.begin(), buf.end(), 0.0f);
            for (int i = 0; i < N; ++i)
            {
                const int64_t k = s0 + i;
                buf[(size_t) i] = (k >= 0 && k < n) ? track.sample (c, k) * win[(size_t) i] : 0.0f;
            }
            fft.performRealOnlyForwardTransform (buf.data(), true);
        }
        for (int b = 0; b < B; ++b)
            fr.mag[(size_t) b] = std::hypot (fr.L[(size_t) (2 * b)], fr.L[(size_t) (2 * b + 1)])
                               + std::hypot (fr.R[(size_t) (2 * b)], fr.R[(size_t) (2 * b + 1)]);
    };

    auto synth = [&] (int t)
    {
        const auto& fr = ring[(size_t) (t % K)];
        // mediana temporal (armónico)
        const int t0 = juce::jmax (0, t - half), t1 = juce::jmin (F - 1, t + half);
        for (int b = 0; b < B; ++b)
        {
            int m = 0;
            for (int u = t0; u <= t1; ++u) med[(size_t) m++] = ring[(size_t) (u % K)].mag[(size_t) b];
            std::nth_element (med.begin(), med.begin() + m / 2, med.begin() + m);
            hMed[(size_t) b] = med[(size_t) (m / 2)];
        }
        std::array<std::vector<float>, StemSet::Count> mask;
        for (auto& mk : mask) mk.assign ((size_t) B, 0.0f);
        for (int b = 0; b < B; ++b)
        {
            int m = 0;
            for (int v = juce::jmax (0, b - half); v <= juce::jmin (B - 1, b + half); ++v) med[(size_t) m++] = fr.mag[(size_t) v];
            std::nth_element (med.begin(), med.begin() + m / 2, med.begin() + m);
            const float P = med[(size_t) (m / 2)], Hh = hMed[(size_t) b];
            const float h2 = Hh * Hh, p2 = P * P;
            const float mh = h2 / (h2 + p2 + 1.0e-12f), mp = 1.0f - mh;
            // "centro": 1 si izquierda = derecha, 0,5 si no están relacionados
            const float lr = fr.L[(size_t) (2 * b)], li = fr.L[(size_t) (2 * b + 1)];
            const float rr = fr.R[(size_t) (2 * b)], ri = fr.R[(size_t) (2 * b + 1)];
            const float sum2 = (lr + rr) * (lr + rr) + (li + ri) * (li + ri);
            const float pow2 = 2.0f * (lr * lr + li * li + rr * rr + ri * ri) + 1.0e-12f;
            const float centre = smoothStep (sum2 / pow2, 0.62f, 0.97f);
            mask[StemSet::Drums][(size_t) b] = mp;
            mask[StemSet::Bass][(size_t) b]  = mh * wBass[(size_t) b];
            mask[StemSet::Vocals][(size_t) b] = mh * wVoc[(size_t) b] * (1.0f - wBass[(size_t) b]) * centre;
        }
        const int64_t s0 = frameStart (t);
        for (int k = 0; k < StemSet::Count; ++k)
            for (int c = 0; c < 2; ++c)
            {
                const auto& spec = c == 0 ? fr.L : fr.R;
                std::fill (tmp.begin(), tmp.end(), 0.0f);
                for (int b = 0; b < B; ++b)
                {
                    tmp[(size_t) (2 * b)] = spec[(size_t) (2 * b)] * mask[(size_t) k][(size_t) b];
                    tmp[(size_t) (2 * b + 1)] = spec[(size_t) (2 * b + 1)] * mask[(size_t) k][(size_t) b];
                }
                fft.performRealOnlyInverseTransform (tmp.data());
                auto& a = acc[(size_t) k][(size_t) c];
                for (int i = 0; i < N; ++i) a[(size_t) i] += tmp[(size_t) i] * win[(size_t) i] * olaNorm;
                // las primeras H muestras ya están completas: se vuelcan a 16 bits
                auto& dst = out->data[(size_t) k][(size_t) c];
                for (int i = 0; i < H; ++i)
                {
                    const int64_t p = s0 + i;
                    if (p >= 0 && p < n) dst[(size_t) p] = toI16 (a[(size_t) i]);
                }
                std::copy (a.begin() + H, a.end(), a.begin());
                std::fill (a.end() - H, a.end(), 0.0f);
            }
    };

    for (int f = 0; f < F + half; ++f)
    {
        if (cancel.load()) return nullptr;
        if (f < F) analyse (f);
        const int t = f - half;
        if (t >= 0 && t < F) synth (t);
        if (progress && (f & 63) == 0) progress ((float) f / (F + half));
    }
    // vacía la cola del último fragmento
    const int64_t sLast = frameStart (F - 1) + H;
    for (int k = 0; k < StemSet::Count; ++k)
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < N - H; ++i)
                if (const int64_t p = sLast + i; p >= 0 && p < n)
                    out->data[(size_t) k][(size_t) c][(size_t) p] = toI16 (acc[(size_t) k][(size_t) c][(size_t) i]);
    if (progress) progress (1.0f);
    return out;
}

// ------------------------------------------------------------------------------------------------
juce::File findDemucs() { return components::demucsExecutable(); }

/** Demucs sin quitarle tiempo al sonido: en Linux con la prioridad «solo cuando el procesador está libre»
    (SCHED_IDLE, con chrt) y nice 19, y como mucho la mitad de los hilos del procesador.
    Antes usaba todos menos uno con nice 12 y, en un i5 de 2 núcleos (4 hilos), la música daba saltos
    cada pocos segundos mientras preparaba los stems (7 de diciembre de 2026). */
static juce::StringArray lowPriority (juce::StringArray args)
{
    const int threads = juce::jmax (1, juce::SystemStats::getNumCpus() / 2);
    juce::StringArray out;
    if (juce::File ("/usr/bin/chrt").existsAsFile()) out.addArray ({ "/usr/bin/chrt", "--idle", "0" });
    if (juce::File ("/usr/bin/nice").existsAsFile() || juce::File ("/bin/nice").existsAsFile()) out.addArray ({ "nice", "-n", "19" });
    if (juce::File ("/usr/bin/env").existsAsFile())
        out.addArray ({ "env", "OMP_NUM_THREADS=" + juce::String (threads), "MKL_NUM_THREADS=" + juce::String (threads) });
    out.addArray (args);
    return out;
}

std::atomic<int>& deckDemucsBusy() { static std::atomic<int> n { 0 }; return n; }
/** Demucs de la preparación por lotes en marcha (los platos esperan a que se cierre antes de lanzar el suyo). */
static std::atomic<int>& batchDemucsRunning() { static std::atomic<int> n { 0 }; return n; }

juce::File demucsCacheDir (const juce::File& file)
{
    // La clave es la ruta del archivo. Antes incluía tamaño y fecha: al editar las etiquetas (o al identificar
    // la canción) cambiaban, los stems de IA ya hechos «desaparecían» y el karaoke no quitaba la voz.
    // Si alguien reemplaza el audio con el mismo nombre, se nota al cargarlos (la duración no coincide).
    const auto root = juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile (".cache/TornaDJ/stems");
    const auto dir = root.getChildFile ("r" + juce::String::toHexString ((juce::int64) file.getFullPathName().hashCode64())).getChildFile ("htdemucs");
    if (! dir.isDirectory())
    {
        // de la clave antigua a la nueva (una sola vez por canción)
        const auto old = root.getChildFile (juce::String::toHexString ((juce::int64) (file.getFullPathName().hashCode64()
                                            ^ file.getSize() ^ file.getLastModificationTime().toMilliseconds()))).getChildFile ("htdemucs");
        if (old.isDirectory())
        {
            dir.getParentDirectory().createDirectory();
            old.moveFileTo (dir);
            old.getParentDirectory().deleteRecursively();
        }
    }
    return dir;
}

std::atomic<bool>& allowGpu() { static std::atomic<bool> v { true }; return v; }

bool hasDemucsCache (const juce::File& audio)
{
    const auto d = demucsCacheDir (audio);
    for (auto* nm : { "vocals", "drums", "bass" }) if (! d.getChildFile (juce::String (nm) + ".wav").existsAsFile()) return false;
    return true;
}

juce::String demucsDevice (const juce::File& exe)
{
    static juce::CriticalSection lock;
    static std::map<juce::String, juce::String> cache;
    if (! allowGpu().load()) return "cpu";
    const juce::ScopedLock sl (lock);
    if (auto it = cache.find (exe.getFullPathName()); it != cache.end()) return it->second;
    juce::String dev = "cpu";
    // el Python del mismo entorno que Demucs
    for (auto name : { "python3", "python" })
    {
        const auto py = exe.getSiblingFile (name);
        if (! py.existsAsFile()) continue;
        juce::ChildProcess p;
        if (p.start ({ py.getFullPathName(), "-c", "import torch;print('cuda' if torch.cuda.is_available() else 'cpu')" }, juce::ChildProcess::wantStdOut))
        {
            const auto out = p.readAllProcessOutput().trim();
            p.waitForProcessToFinish (30000);
            if (out.endsWith ("cuda")) dev = "cuda";
        }
        break;
    }
    cache[exe.getFullPathName()] = dev;
    return dev;
}

bool separateDemucsProgressive (const TrackData& track, StemSet& out, const juce::File& exe, const std::atomic<bool>& cancel,
                                std::function<double()> playhead, std::function<void (float)> progress, juce::String& error,
                                std::function<bool()> stillWanted)
{
    if (! exe.existsAsFile()) { error = juce::String::fromUTF8 ("Demucs no está instalado"); return false; }
    const int64_t n = track.numSamples;
    const double sr = track.sampleRate;
    const int blocksPerSeg = juce::jmax (4, (int) std::lround (30.0 * sr / (double) (1 << StemSet::kBlockShift)));
    const int numSegs = (int) ((out.numBlocks + (size_t) blocksPerSeg - 1) / (size_t) blocksPerSeg);
    std::vector<bool> done ((size_t) numSegs, false);
    const auto device = demucsDevice (exe);
    const auto work = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tornadj-demucs-" + juce::String::toHexString (juce::Random::getSystemRandom().nextInt()));
    work.createDirectory();
    const juce::ScopeGuard cleanup { [work] { work.deleteRecursively(); } };
    const int64_t margin = (int64_t) (2.0 * sr);
    juce::WavAudioFormat wav;
    juce::AudioFormatManager fm; fm.registerBasicFormats();
    const char* names[StemSet::Count] = { "vocals", "drums", "bass" };
    // El primer trozo (el que suena) va solo, para que la voz se pueda quitar cuanto antes; los demás se juntan
    // de 4 en 4 (unos 2 minutos): cada vez que se lanza Demucs hay que cargar PyTorch y el modelo, y en un equipo
    // modesto con Windows eso son 10-20 s por trozo. Así una canción de 4 minutos son 3 arranques en vez de 8.
    int finished = 0;
    while (finished < numSegs)
    {
        if (cancel.load() || (stillWanted && ! stillWanted())) { error = "Cancelado"; return false; }
        // el trozo que suena ahora (o el siguiente que falte, dando la vuelta al final)
        const int64_t at = (int64_t) (juce::jmax (0.0, playhead ? playhead() : 0.0) * sr);
        int seg = (int) juce::jlimit<int64_t> (0, numSegs - 1, (at >> StemSet::kBlockShift) / blocksPerSeg);
        for (int k = 0; k < numSegs && done[(size_t) seg]; ++k) seg = (seg + 1) % numSegs;
        int segLast = seg;
        if (finished > 0)
            while (segLast + 1 < numSegs && ! done[(size_t) segLast + 1] && segLast - seg + 1 < 4) ++segLast;
        const int64_t s0 = (int64_t) seg * blocksPerSeg << StemSet::kBlockShift;
        const int64_t s1 = juce::jmin (n, (int64_t) (segLast + 1) * blocksPerSeg << StemSet::kBlockShift);
        const int64_t c0 = juce::jmax<int64_t> (0, s0 - margin), c1 = juce::jmin (n, s1 + margin);
        // 1) el trozo (con margen) a un WAV
        const auto in = work.getChildFile ("trozo.wav");
        in.deleteFile();
        {
            std::unique_ptr<juce::OutputStream> os (in.createOutputStream());
            std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (os.get(), sr, 2, 16, {}, 0));
            if (w == nullptr) { error = "No se pudo preparar el trozo"; return false; }
            os.release();
            juce::AudioBuffer<float> piece (2, (int) (c1 - c0));   // el trozo en coma flotante (la pista puede estar en 16 bits)
            for (int c = 0; c < 2; ++c) track.readFloat (c, c0, (int) (c1 - c0), piece.getWritePointer (c));
            const float* chans[2] = { piece.getReadPointer (0), piece.getReadPointer (1) };
            w->writeFromFloatArrays (chans, 2, (int) (c1 - c0));
        }
        // 2) Demucs sobre el trozo
        const auto outDir = work.getChildFile ("salida");
        outDir.deleteRecursively();
        juce::StringArray args { exe.getFullPathName(), "-n", "htdemucs", "-o", outDir.getFullPathName(), "--filename", "{stem}.{ext}" };
        if (device == "cuda") args.addArray ({ "-d", "cuda" });
        args.add (in.getFullPathName());
        // si la preparación por lotes tenía un Demucs en marcha, ya se le pidió parar: se espera a que se cierre
        for (int w = 0; w < 100 && batchDemucsRunning().load() > 0 && ! cancel.load(); ++w) juce::Thread::sleep (50);
        juce::ChildProcess p;
        if (! p.start (lowPriority (args), juce::ChildProcess::wantStdOut | juce::ChildProcess::wantStdErr)) { error = "No se pudo ejecutar Demucs"; return false; }
        // leer lo que escribe Demucs se queda esperando hasta que escribe algo: un vigilante aparte lo para en
        // cuanto ya no hace falta (la canción salió del plato, se cerró TornaDJ o el karaoke necesita a Demucs)
        std::atomic<bool> stopped { false }, finishedRun { false };
        std::thread guard ([&]
        {
            while (! finishedRun.load())
            {
                if (cancel.load() || (stillWanted && ! stillWanted())) { stopped.store (true); p.kill(); return; }
                std::this_thread::sleep_for (std::chrono::milliseconds (150));
            }
        });
        juce::String tail;
        for (;;)
        {
            char buf[2048];
            const int got = p.readProcessOutput (buf, sizeof (buf));
            if (got > 0) { tail = (tail + juce::String::fromUTF8 (buf, got)).getLastCharacters (400); continue; }
            if (! p.isRunning()) break;
            juce::Thread::sleep (30);
        }
        finishedRun.store (true);
        guard.join();
        if (stopped.load()) { p.waitForProcessToFinish (3000); error = "Cancelado"; return false; }   // (esperar = no deja un proceso «zombi»)
        p.waitForProcessToFinish (5000);
        // 3) leer los stems y colocarlos en su sitio
        const auto dir = outDir.getChildFile ("htdemucs");
        for (int k = 0; k < StemSet::Count; ++k)
        {
            std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (dir.getChildFile (juce::String (names[k]) + ".wav")));
            if (r == nullptr) { error = juce::String::fromUTF8 ("Demucs no generó los stems: ") + tail.trim().getLastCharacters (160); return false; }
            juce::AudioBuffer<float> b ((int) juce::jmax (1u, r->numChannels), (int) r->lengthInSamples);
            r->read (&b, 0, (int) r->lengthInSamples, 0, true, true);
            const double ratio = r->sampleRate / sr;
            for (int c = 0; c < 2; ++c)
            {
                const float* src = b.getReadPointer (juce::jmin (c, b.getNumChannels() - 1));
                auto& d = out.data[(size_t) k][(size_t) c];
                for (int64_t i = s0; i < s1; ++i)
                {
                    const double q = (double) (i - c0) * ratio;
                    const int64_t q0 = (int64_t) q;
                    if (q0 + 1 >= b.getNumSamples()) break;
                    const float t = (float) (q - (double) q0);
                    d[(size_t) i] = toI16 (src[q0] + (src[q0 + 1] - src[q0]) * t);
                }
            }
        }
        for (int64_t blk = s0 >> StemSet::kBlockShift; blk <= (s1 - 1) >> StemSet::kBlockShift && blk < (int64_t) out.numBlocks; ++blk)
            out.ready[(size_t) blk].store (true, std::memory_order_release);
        for (int k = seg; k <= segLast; ++k) if (! done[(size_t) k]) { done[(size_t) k] = true; ++finished; }
        if (progress) progress ((float) finished / (float) numSegs);
    }
    // 4) caché de la canción entera: la próxima vez se carga al instante
    {
        const auto cache = demucsCacheDir (track.file);
        cache.createDirectory();
        for (int k = 0; k < StemSet::Count; ++k)
        {
            const auto f = cache.getChildFile (juce::String (names[k]) + ".wav");
            f.deleteFile();
            std::unique_ptr<juce::OutputStream> os (f.createOutputStream());
            std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (os.get(), sr, 2, 16, {}, 0));
            if (w == nullptr) break;
            os.release();
            juce::AudioBuffer<float> tmp (2, 65536);
            for (int64_t pos = 0; pos < n; pos += 65536)
            {
                const int len = (int) juce::jmin<int64_t> (65536, n - pos);
                for (int c = 0; c < 2; ++c)
                    for (int i = 0; i < len; ++i) tmp.setSample (c, i, out.data[(size_t) k][(size_t) c][(size_t) (pos + i)] / 32767.0f);
                w->writeFromAudioSampleBuffer (tmp, 0, len);
            }
        }
    }
    return true;
}

bool demucsToCache (const juce::File& file, const std::atomic<bool>& cancel, juce::String& error,
                    const std::function<void (float)>& progress, juce::File& stemsDir, bool yieldToDecks)
{
    stemsDir = demucsCacheDir (file);
    const auto cache = stemsDir.getParentDirectory();
    const auto dir = stemsDir;
    auto haveAll = [&] { for (auto* nm : { "vocals", "drums", "bass" }) if (! dir.getChildFile (juce::String (nm) + ".wav").existsAsFile()) return false; return true; };
    if (haveAll()) return true;   // los ya guardados sirven aunque Demucs no esté (o ya no esté) instalado
    const auto exe = findDemucs();
    if (! exe.existsAsFile()) { error = juce::String::fromUTF8 ("Demucs no está instalado"); return false; }

    cache.createDirectory();
    for (;;)   // se repite si hubo que ceder el paso a los platos a mitad
    {
    // nunca dos Demucs a la vez: si los platos lo necesitan (karaoke, lo que suena), esta espera
    while (yieldToDecks && deckDemucsBusy().load() > 0)
    {
        if (cancel.load()) { error = "Cancelado"; return false; }
        juce::Thread::sleep (500);
    }
    std::atomic<bool> yielded { false };
    juce::ChildProcess p;
    juce::StringArray args { exe.getFullPathName(), "-n", "htdemucs", "-o", cache.getFullPathName(), "--filename", "{stem}.{ext}" };
    if (demucsDevice (exe) == "cuda") args.addArray ({ "-d", "cuda" });
    args.add (file.getFullPathName());
    if (! p.start (lowPriority (args), juce::ChildProcess::wantStdOut | juce::ChildProcess::wantStdErr))
    { error = "No se pudo ejecutar Demucs"; return false; }
    if (yieldToDecks) ++batchDemucsRunning();
    // se descuenta cuando el proceso ya terminó y se recogió (al salir de esta vuelta)
    const juce::ScopeGuard batchDone { [&] { if (yieldToDecks) { p.waitForProcessToFinish (3000); --batchDemucsRunning(); } } };
    // Demucs puede pasar mucho rato sin escribir nada y la lectura se queda esperando: un vigilante mata
    // el proceso en cuanto se cancela (al cerrar TornaDJ o cambiar de canción). Antes, al cerrar en mitad
    // de una separación, el hilo se mataba a la fuerza dentro de fread() y el programa abortaba.
    std::atomic<bool> finished { false };
    std::thread watchdog ([&]
    {
        while (! finished.load())
        {
            if (cancel.load()) { p.kill(); return; }
            if (yieldToDecks && deckDemucsBusy().load() > 0) { yielded.store (true); p.kill(); return; }
            std::this_thread::sleep_for (std::chrono::milliseconds (100));
        }
    });
    const juce::ScopeGuard stopWatchdog { [&] { finished.store (true); watchdog.join(); } };
    juce::String tail;
    for (;;)
    {
        if (cancel.load()) { p.kill(); error = "Cancelado"; return false; }
        if (yielded.load()) break;
        char buf[4096];
        const int got = p.readProcessOutput (buf, sizeof (buf));
        if (got <= 0) { if (! p.isRunning()) break; juce::Thread::sleep (50); continue; }
        // Demucs escribe barras de progreso del tipo " 45%|████" : se toma el último porcentaje
        tail = (tail + juce::String::fromUTF8 (buf, got)).getLastCharacters (400);
        const int pc = tail.lastIndexOfChar ('%');
        if (pc > 0 && progress)
        {
            int st = pc;
            while (st > 0 && juce::CharacterFunctions::isDigit (tail[st - 1])) --st;
            if (st < pc) progress (tail.substring (st, pc).getIntValue() / 100.0f);
        }
    }
    if (yielded.load()) { p.waitForProcessToFinish (3000); if (progress) progress (0.0f); continue; }   // los platos lo necesitaban: se repite luego
    if (! haveAll()) { error = juce::String::fromUTF8 ("Demucs terminó sin generar los stems: ") + tail.trim().getLastCharacters (160); return false; }
    return true;
    }
}

std::unique_ptr<StemSet> separateDemucs (const TrackData& track, const std::atomic<bool>& cancel, juce::String& error,
                                         const std::function<void (float)>& progress, bool yieldToDecks)
{
    juce::File dir;
    if (! demucsToCache (track.file, cancel, error, progress, dir, yieldToDecks)) return nullptr;
    const char* names[StemSet::Count] = { "vocals", "drums", "bass" };

    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    auto out = std::make_unique<StemSet>();
    out->method = "Demucs";
    for (int k = 0; k < StemSet::Count; ++k)
    {
        std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (dir.getChildFile (juce::String (names[k]) + ".wav")));
        if (r == nullptr) { error = "No se pudo leer el resultado de Demucs"; return nullptr; }
        // ¿es de esta misma canción? (si el audio se reemplazó con el mismo nombre, la duración no coincide)
        const double cachedSecs = (double) r->lengthInSamples / r->sampleRate, trackSecs = (double) track.numSamples / track.sampleRate;
        if (std::abs (cachedSecs - trackSecs) > 1.5)
        {
            dir.deleteRecursively();
            if (! demucsToCache (track.file, cancel, error, progress, dir, yieldToDecks)) return nullptr;
            r.reset (fm.createReaderFor (dir.getChildFile (juce::String (names[k]) + ".wav")));
            if (r == nullptr) { error = "No se pudo leer el resultado de Demucs"; return nullptr; }
        }
        juce::AudioBuffer<float> b ((int) juce::jmax (1u, r->numChannels), (int) r->lengthInSamples);
        r->read (&b, 0, (int) r->lengthInSamples, 0, true, true);
        const double ratio = r->sampleRate / track.sampleRate;   // Demucs trabaja a 44,1 kHz
        for (int c = 0; c < 2; ++c)
        {
            const float* s = b.getReadPointer (juce::jmin (c, b.getNumChannels() - 1));
            auto& d = out->data[(size_t) k][(size_t) c];
            d.assign ((size_t) track.numSamples, 0);
            for (int64_t i = 0; i < track.numSamples; ++i)
            {
                const double p = i * ratio;
                const int64_t i0 = (int64_t) p;
                if (i0 + 1 >= b.getNumSamples()) break;
                const float t = (float) (p - (double) i0);
                d[(size_t) i] = toI16 (s[i0] + (s[i0 + 1] - s[i0]) * t);
            }
        }
    }
    return out;
}

// ------------------------------------------------------------------------------------------------
StemWorker::StemWorker (Done cb) : juce::Thread ("TornaDJ stems"), done (std::move (cb))
{
    startThread (juce::Thread::Priority::low);
}

StemWorker::~StemWorker()
{
    cancel.store (true);
    cachedCancel->store (true);
    signalThreadShouldExit();
    wake.signal();
    stopThread (10000);
}

void StemWorker::request (TrackData::Ptr t, int mode, bool urgent)
{
    if (t == nullptr || mode <= 0) return;
    // stems de IA ya guardados: se cargan enseguida y aparte (antes esperaban en la cola detrás de otras
    // canciones —o de su propia separación rápida— y el karaoke se quedaba en «Preparando la voz…»)
    if (mode >= 2 && t->numSamples > 0 && hasDemucsCache (t->file)) { loadCachedAsync (t); return; }
    {
        const juce::ScopedLock sl (lock);
        // la misma pista ya pedida: se sube el modo y, si es urgente, pasa adelante
        for (size_t i = 0; i < queue.size(); ++i)
            if (queue[i].track.get() == t.get())
            {
                auto job = queue[i];
                job.mode = juce::jmax (job.mode, mode);
                job.urgent = job.urgent || urgent;
                queue.erase (queue.begin() + (long) i);
                if (job.urgent) queue.insert (queue.begin(), job); else queue.insert (queue.begin() + (long) juce::jmin (i, queue.size()), job);
                if (job.urgent && working.load() != nullptr && working.load() != t.get() && ! workingUrgent.load()) preempt.store (true);
                wake.signal();
                return;
            }
        if (urgent)
        {
            queue.insert (queue.begin(), Job { t, mode, true });
            // lo que se está preparando para otra canción (no urgente) se interrumpe y vuelve a la cola
            if (working.load() != nullptr && working.load() != t.get() && ! workingUrgent.load()) preempt.store (true);
        }
        else queue.push_back (Job { t, mode, false });
    }
    wake.signal();
}

int StemWorker::queuePosition (const TrackData* t) const
{
    if (t == nullptr) return -1;
    const juce::ScopedLock sl (lock);
    if (working.load() == t) return 0;
    for (auto* c : loadingCached) if (c == t) return 0;
    for (size_t i = 0; i < queue.size(); ++i) if (queue[i].track.get() == t) return (int) i + 1;
    return -1;
}

void StemWorker::loadCachedAsync (TrackData::Ptr t)
{
    {
        const juce::ScopedLock sl (lock);
        for (auto* c : loadingCached) if (c == t.get()) return;   // ya se está cargando
        loadingCached.push_back (t.get());
    }
    std::weak_ptr<bool> w = alive;
    auto cancelFlag = cachedCancel;
    std::thread ([this, w, t, cancelFlag]
    {
        backgroundPriority (8);
        juce::String err;
        auto hq = separateDemucs (*t, *cancelFlag, err, {}, false);   // con caché no ejecuta Demucs: solo lee los WAV
        StemSet* raw = hq.release();
        const auto status = raw != nullptr ? juce::String ("Demucs") : "Demucs: " + err;
        juce::MessageManager::callAsync ([this, w, t, raw, status]
        {
            if (w.lock() == nullptr) { delete raw; return; }
            {
                const juce::ScopedLock sl (lock);
                loadingCached.erase (std::remove (loadingCached.begin(), loadingCached.end(), t.get()), loadingCached.end());
            }
            done (t, raw, status);
        });
    }).detach();
}

void StemWorker::run()
{
    backgroundPriority (12);
    while (! threadShouldExit())
    {
        Job job;
        {
            const juce::ScopedLock sl (lock);
            if (! queue.empty()) { job = queue.front(); queue.erase (queue.begin()); }
            working.store (job.track.get());
            workingUrgent.store (job.urgent);
            preempt.store (false);
        }
        if (job.track == nullptr) { wake.wait (500); continue; }
        // si la pista ya no está cargada en ningún plato (solo la retiene esta cola), no vale la pena
        if (job.track->getReferenceCount() <= 1) { working.store (nullptr); continue; }
        // ya tiene los de IA completos (por ejemplo, se cargaron de lo guardado): nada que hacer
        if (const auto* st = job.track->stems.load(); st != nullptr && st->method == "Demucs" && st->readyFraction() >= 0.999f)
        { working.store (nullptr); continue; }

        busy.store (true);
        progress.store (0.0f);
        std::weak_ptr<bool> w = alive;
        auto deliver = [this, w] (TrackData::Ptr t, StemSet* s, juce::String status)
        {
            juce::MessageManager::callAsync ([this, w, t, s, status]
            {
                if (w.lock() == nullptr) { delete s; return; }
                done (t, s, status);
            });
        };
        const bool haveCache = hasDemucsCache (job.track->file);
        if (haveCache && job.mode >= 2)
        {
            // se guardó mientras esperaba en la cola: se carga directamente
            loadCachedAsync (job.track);
            working.store (nullptr);
            busy.store (false);
            continue;
        }
        std::unique_ptr<StemSet> dspStems = separateDsp (*job.track, cancel, [this] (float p) { progress.store (p); });
        const StemSet* dspRaw = dspStems.get();
        if (dspStems != nullptr) deliver (job.track, dspStems.release(), "DSP");
        bool preempted = false;
        if (job.mode == 2 && findDemucs().existsAsFile() && ! threadShouldExit() && job.track->numSamples > 0)
        {
            // Demucs por trozos: se publica ya (con la separación propia de respaldo) y se va llenando
            auto hq = std::make_unique<StemSet>();
            hq->method = "Demucs";
            hq->fallback = dspRaw;
            for (auto& st : hq->data) for (auto& ch : st) ch.assign ((size_t) job.track->numSamples, 0);
            hq->makeProgressive (job.track->numSamples);
            StemSet* hqRaw = hq.get();
            deliver (job.track, hq.release(), "Demucs por trozos");
            progress.store (-0.0001f);
            TrackData::Ptr t = job.track;
            const bool urgent = job.urgent;
            juce::String err;
            ++deckDemucsBusy();   // la preparación por lotes espera: nunca dos Demucs a la vez
            const bool ok = separateDemucsProgressive (*t, *hqRaw, findDemucs(), cancel,
                [this, t] { return playheadOf ? playheadOf (*t) : 0.0; },
                [this] (float p) { progress.store (-juce::jmax (0.0001f, p)); }, err,
                [t, this, urgent] { return t->getReferenceCount() > 1 && ! threadShouldExit() && (urgent || ! preempt.load()); });
            --deckDemucsBusy();
            preempted = ! ok && preempt.load() && ! urgent && t->getReferenceCount() > 1 && ! threadShouldExit();
            if (! preempted) deliver (job.track, nullptr, ok ? juce::String ("Demucs") : "Demucs: " + err);
        }
        else if (job.mode >= 3 && findDemucs().existsAsFile() && ! threadShouldExit())
        {
            juce::String err;
            progress.store (-0.0001f);   // fase Demucs (valores negativos = progreso de Demucs)
            ++deckDemucsBusy();
            auto hq = separateDemucs (*job.track, cancel, err, [this] (float p) { progress.store (-juce::jmax (0.0001f, p)); }, false);
            --deckDemucsBusy();
            const auto status = hq != nullptr ? juce::String ("Demucs") : "Demucs: " + err;
            deliver (job.track, hq.release(), status);
        }
        if (preempted)
        {
            // cedió el paso a una urgente (karaoke): vuelve a la cola, detrás de ella
            const juce::ScopedLock sl (lock);
            queue.push_back (job);
        }
        working.store (nullptr);
        busy.store (false);
    }
}
} // namespace torna::stems
