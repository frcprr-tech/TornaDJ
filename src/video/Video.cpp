#include <iostream>
#include "Video.h"
#include "Cdg.h"
#include "engine/FFmpeg.h"
#include <cstdio>

namespace torna::video
{
class Clip::Streamer : public juce::Thread
{
public:
    Streamer (Clip& c, const juce::File& ff) : juce::Thread (juce::String::fromUTF8 ("TornaDJ vídeo (canción)")), clip (c), ffmpeg (ff) {}
    ~Streamer() override { signalThreadShouldExit(); stopThread (3000); }
    void run() override
    {
        backgroundPriority (8);
        const double fps = clip.fps.load();
        constexpr int kAhead = 120, kBehind = 45;
        while (! threadShouldExit())
        {
            const int w = clip.want.load();
            const int start = juce::jmax (0, w - (w < lastWant ? 40 : 4));   // hacia atrás: se abre un poco antes
            lastWant = w;
            juce::ChildProcess p;
            const bool light = lightDecode().load();
            juce::StringArray args;
            // un poco menos de prioridad que el audio y la interfaz: con un vídeo 1080p pesado, si falta CPU
            // se retrasa algún fotograma en vez de trabarse todo
            static const juce::File nice ("/usr/bin/nice");
            if (nice.existsAsFile()) args.addArray ({ nice.getFullPathName(), "-n", "4" });
            args.addArray ({ ffmpeg.getFullPathName(), "-nostdin", "-v", "error", "-threads", "2" });
            // decodificar con la tarjeta gráfica (VA-API): un 1080p H.264/HEVC deja de gastar CPU; si falla, se repite con la CPU
            const auto hw = clip.hwFailed.load() ? juce::StringArray() : hwDecodeArgs();
            args.addArray (hw);
            args.addArray ({ "-ss", juce::String (start / fps, 3), "-i", clip.file.getFullPathName(), "-an", "-sn",
                             "-vf", "fps=" + juce::String (fps, 3) + ",scale=" + juce::String (light ? kW / 2 : kW) + ":" + juce::String (light ? kH / 2 : kH)
                                    + ":force_original_aspect_ratio=decrease:flags=" + (light ? "fast_bilinear" : "bicubic"),
                             "-f", "image2pipe", "-c:v", "mjpeg", "-q:v", light ? "5" : "4", "-" });
            if (! p.start (args, juce::ChildProcess::wantStdOut)) { wait (1000); continue; }
            if (! hw.isEmpty()) ++hwDecodeActive();
            std::vector<char> buf;
            char tmp[1 << 16];
            int idx = start;
            bool restart = false, eof = false;
            while (! threadShouldExit() && ! restart)
            {
                const int cw = clip.want.load();
                if (lightDecode().load() != light) { restart = true; break; }   // se abrió/cerró la salida: otra resolución
                // salto: lo pedido queda fuera de lo que este proceso va a dar pronto
                if (cw < start || cw > idx + 45) { restart = true; break; }
                if (cw < lastWant - 2 && cw < start + 8 && start > 0) { lastWant = cw; restart = true; break; }   // va hacia atrás
                lastWant = juce::jmax (lastWant, cw);
                if (idx > cw + kAhead || eof)
                {
                    // ya hay de sobra por delante: se espera (FFmpeg se detiene solo al llenarse la tubería)
                    if (eof && cw >= start && cw <= idx + 45) { wait (20); continue; }
                    if (eof) { restart = true; break; }
                    wait (15);
                    continue;
                }
                const int got = p.readProcessOutput (tmp, sizeof (tmp));
                if (got <= 0)
                {
                    if (p.isRunning()) { juce::Thread::sleep (2); continue; }
                    eof = true;
                    // terminó sin dar ni un fotograma con la tarjeta gráfica (códec raro, controlador): se repite con la CPU
                    if (! hw.isEmpty() && idx == start && buf.empty())
                    {
                        clip.hwFailed.store (true);
                        if (juce::SystemStats::getEnvironmentVariable ("TORNADJ_HWDEC_LOG", {}).isNotEmpty())
                            std::cout << "video: la tarjeta grafica no pudo con " << clip.file.getFileName() << ", se pasa a la CPU" << std::endl;
                        restart = true;
                        break;
                    }
                    continue;
                }
                buf.insert (buf.end(), tmp, tmp + got);
                for (auto& jpg : split (buf))
                {
                    const juce::ScopedLock sl (clip.lock);
                    clip.window[idx++] = std::move (jpg);
                    const int now = clip.want.load();
                    while (! clip.window.empty() && clip.window.begin()->first < now - kBehind) clip.window.erase (clip.window.begin());
                    while (! clip.window.empty() && clip.window.rbegin()->first > now + kAhead + 60) clip.window.erase (std::prev (clip.window.end()));
                }
            }
            p.kill();
            if (! hw.isEmpty())
            {
                --hwDecodeActive();
            }
        }
    }
private:
    static std::vector<juce::MemoryBlock> split (std::vector<char>& buf)
    {
        std::vector<juce::MemoryBlock> out;
        size_t start = 0, i = 0;
        bool inFrame = false;
        for (; i + 1 < buf.size(); ++i)
        {
            const auto a = (unsigned char) buf[i], b = (unsigned char) buf[i + 1];
            if (! inFrame && a == 0xFF && b == 0xD8) { start = i; inFrame = true; ++i; }
            else if (inFrame && a == 0xFF && b == 0xD9) { out.emplace_back (buf.data() + start, i + 2 - start); inFrame = false; ++i; start = i + 1; }
        }
        const size_t keep = inFrame ? start : juce::jmin (buf.size(), i);
        buf.erase (buf.begin(), buf.begin() + (long) keep);
        return out;
    }
    Clip& clip;
    juce::File ffmpeg;
    int lastWant = 0;
};

Clip::Clip (const juce::File& f) : file (f) {}
Clip::~Clip() { streamer.reset(); }
void Clip::setCdg (std::unique_ptr<CdgPlayer> p) { const juce::ScopedLock sl (lock); cdg = std::move (p); }

std::atomic<int>& hwDecodeActive() { static std::atomic<int> n { 0 }; return n; }
std::atomic<bool>& hwDecodeEnabled() { static std::atomic<bool> on { false }; return on; }

bool hwDecodeAvailable()
{
    static juce::CriticalSection lock;
    static int state = -1;   // -1 sin probar · 0 no · 1 sí
    const juce::ScopedLock sl (lock);
    if (state >= 0) return state == 1;
    state = 0;
    const juce::File node ("/dev/dri/renderD128");
    const auto ffm = ffmpeg::tool ("ffmpeg");
    if (! node.exists() || ! ffm.existsAsFile()) return false;
    juce::ChildProcess p;
    if (! p.start (juce::StringArray { ffm.getFullPathName(), "-v", "error", "-nostdin", "-init_hw_device", "vaapi=va:" + node.getFullPathName(),
                                       "-f", "lavfi", "-i", "color=c=black:s=64x64:r=5", "-t", "0.2", "-vf", "format=nv12,hwupload", "-f", "null", "-" },
                   juce::ChildProcess::wantStdOut | juce::ChildProcess::wantStdErr)) return false;
    p.readAllProcessOutput();
    if (p.waitForProcessToFinish (10000) && p.getExitCode() == 0) state = 1;
    else p.kill();
    return state == 1;
}

juce::StringArray hwDecodeArgs()
{
    // pruebas: TORNADJ_FORCE_HWDEC=1 la pide aunque no haya tarjeta (para comprobar que se vuelve a la CPU)
    const bool forced = juce::SystemStats::getEnvironmentVariable ("TORNADJ_FORCE_HWDEC", {}).isNotEmpty();
    if (! forced && (! useGpu().load() || ! hwDecodeEnabled().load() || ! hwDecodeAvailable())) return {};
    return { "-hwaccel", "vaapi", "-hwaccel_device", "/dev/dri/renderD128" };
}

void Clip::startStreaming (const juce::File& ffmpeg)
{
    if (streamer != nullptr) return;
    streamer = std::make_unique<Streamer> (*this, ffmpeg);
    streamer->startThread (juce::Thread::Priority::low);
}

size_t Clip::memoryBytes() const
{
    const juce::ScopedLock sl (lock);
    size_t n = 0;
    for (auto& [k, m] : window) n += m.getSize();
    if (cached.isValid()) n += (size_t) cached.getWidth() * (size_t) cached.getHeight() * 4;
    return n;
}

juce::Image Clip::frameAt (double seconds)
{
    juce::MemoryBlock data;
    int idx;
    {
        const juce::ScopedLock sl (lock);
        if (cdg != nullptr) return cdg->render (seconds);   // karaoke CD+G: se dibuja al momento
        idx = juce::jmax (0, (int) std::floor (juce::jmax (0.0, seconds) * fps.load()));
        want.store (idx);
        if (idx == cachedIndex && cached.isValid()) return cached;
        // el exacto o, si aún no llegó, el anterior más cercano (hasta medio segundo)
        auto it = window.upper_bound (idx);
        if (it == window.begin()) return cached;
        --it;
        if (idx - it->first > 15 || it->first == cachedIndex) return cached;
        idx = it->first;
        data = it->second;
    }
    auto im = juce::ImageFileFormat::loadFrom (data.getData(), data.getSize());
    if (! im.isValid()) { const juce::ScopedLock sl (lock); return cached; }
    const juce::ScopedLock sl (lock);
    cached = im; cachedIndex = idx;
    return im;
}

void Decoder::request (Clip::Ptr c)
{
    { const juce::ScopedLock sl (lock); queue.push_back (c); }
    wake.signal();
}

void Decoder::run()
{
    backgroundPriority (8);
    while (! threadShouldExit())
    {
        Clip::Ptr c;
        { const juce::ScopedLock sl (lock); if (! queue.empty()) { c = queue.front(); queue.erase (queue.begin()); } }
        if (c == nullptr) { wake.wait (500); continue; }
        if (c->getReferenceCount() > 1) decode (*c);   // si ya nadie lo quiere, se omite
        c->finished.store (true);
    }
}

static std::vector<juce::MemoryBlock> splitJpegs (std::vector<char>& buf, bool flushAll)
{
    std::vector<juce::MemoryBlock> out;
    size_t start = 0, i = 0;
    bool inFrame = false;
    for (; i + 1 < buf.size(); ++i)
    {
        const auto a = (unsigned char) buf[i], b = (unsigned char) buf[i + 1];
        if (! inFrame && a == 0xFF && b == 0xD8) { start = i; inFrame = true; ++i; }
        else if (inFrame && a == 0xFF && b == 0xD9)
        {
            out.emplace_back (buf.data() + start, i + 2 - start);
            inFrame = false; ++i;
            start = i + 1;
        }
    }
    const size_t keep = inFrame ? start : (flushAll ? buf.size() : juce::jmin (buf.size(), i));
    buf.erase (buf.begin(), buf.begin() + (long) keep);
    return out;
}

void Decoder::decode (Clip& c)
{
    // karaoke MP3+G: «cancion.mp3» con «cancion.cdg» al lado → los gráficos del CD+G son el vídeo
    if (const auto cdgFile = CdgPlayer::companionFor (c.file); cdgFile.existsAsFile())
    {
        auto p = std::make_unique<CdgPlayer>();
        if (p->load (cdgFile)) { c.setCdg (std::move (p)); c.hasVideo.store (true); return; }
    }
    const auto ffprobe = ffmpeg::tool ("ffprobe"), ffm = ffmpeg::tool ("ffmpeg");
    if (! ffprobe.existsAsFile() || ! ffm.existsAsFile()) return;

    juce::ChildProcess probe;
    if (! probe.start (juce::StringArray { ffprobe.getFullPathName(), "-v", "error", "-select_streams", "v",
                                           "-show_entries", "stream=index,avg_frame_rate:stream_disposition=attached_pic",
                                           "-of", "json", c.file.getFullPathName() }))
        return;
    const auto probeText = probe.readAllProcessOutput();
    probe.waitForProcessToFinish (2000);   // recoger el proceso (si no, queda «zombi»)
    const auto json = juce::JSON::parse (probeText);
    const auto* streams = json["streams"].getArray();
    if (streams == nullptr || streams->isEmpty())
    {
        // sin imagen dentro: «cancion.jpg», «cover.jpg» o «folder.jpg» al lado
        for (const auto& side : { c.file.withFileExtension ("jpg"), c.file.withFileExtension ("png"), c.file.getSiblingFile ("cover.jpg"),
                                  c.file.getSiblingFile ("folder.jpg"), c.file.getSiblingFile ("Folder.jpg") })
            if (side.existsAsFile())
                if (auto im = juce::ImageFileFormat::loadFrom (side); im.isValid()) { c.setCover (im.rescaled (512, 512)); return; }
        return;
    }

    const auto& s = (*streams)[0];
    const bool attachedPic = (int) s["disposition"]["attached_pic"] == 1;
    auto runPipe = [&] (const juce::StringArray& args, bool continuous)
    {
        juce::ChildProcess p;
        if (! p.start (args, juce::ChildProcess::wantStdOut)) return;
        std::vector<char> buf;
        char tmp[1 << 16];
        for (;;)
        {
            if (threadShouldExit() || c.getReferenceCount() <= 1) { p.kill(); return; }
            const int got = p.readProcessOutput (tmp, sizeof (tmp));
            if (got <= 0) { if (! p.isRunning()) break; juce::Thread::sleep (2); continue; }
            buf.insert (buf.end(), tmp, tmp + got);
            for (auto& jpg : splitJpegs (buf, false))
            {
                juce::ignoreUnused (continuous);
                c.setCover (juce::ImageFileFormat::loadFrom (jpg.getData(), jpg.getSize()));
            }
        }
        for (auto& jpg : splitJpegs (buf, true))
            if (! continuous) c.setCover (juce::ImageFileFormat::loadFrom (jpg.getData(), jpg.getSize()));
    };

    if (attachedPic)   // carátula de un MP3/FLAC/M4A
    {
        runPipe ({ ffm.getFullPathName(), "-nostdin", "-v", "error", "-i", c.file.getFullPathName(), "-an", "-frames:v", "1",
                   "-vf", "scale=512:512:force_original_aspect_ratio=decrease", "-f", "image2pipe", "-c:v", "mjpeg", "-q:v", "3", "-" }, false);
        return;
    }
    // vídeo de verdad: se decodifica sobre la marcha alrededor de lo que suena
    const auto rate = s["avg_frame_rate"].toString();
    double fps = rate.contains ("/") ? rate.upToFirstOccurrenceOf ("/", false, false).getDoubleValue()
                                           / juce::jmax (1.0, rate.fromFirstOccurrenceOf ("/", false, false).getDoubleValue())
                                     : rate.getDoubleValue();
    if (! (fps > 1.0)) fps = 25.0;
    c.fps.store (juce::jmin (30.0, fps));
    c.hasVideo.store (true);
    // Sin decodificación por tarjeta gráfica: con algunos controladores (VAAPI) salen fotogramas con
    // franjas negras o corruptos, y a 720p el procesador lo hace sin esfuerzo. La tarjeta se usa para grabar.
    c.startStreaming (ffm);
}

// ------------------------------------------------------------------------------------------------
static juce::String shellQuote (const juce::String& s)
{
#if JUCE_WINDOWS
    return "\"" + s.replace ("\"", "\\\"") + "\"";
#else
    return "'" + s.replace ("'", "'\\''") + "'";
#endif
}

std::atomic<bool>& useGpu() { static std::atomic<bool> v { true }; return v; }
std::atomic<bool>& lightDecode() { static std::atomic<bool> v { false }; return v; }
std::atomic<bool>& lowPower() { static std::atomic<bool> v { false }; return v; }

void encoderArgs (const juce::String& enc, juce::StringArray& g, juce::StringArray& o)
{
    g.clear(); o.clear();
    if (enc == "h264_nvenc")      o = { "-c:v", "h264_nvenc", "-preset", "p4", "-cq", "23", "-pix_fmt", "yuv420p" };
    else if (enc == "h264_vaapi") { g = { "-vaapi_device", "/dev/dri/renderD128" }; o = { "-vf", "format=nv12,hwupload", "-c:v", "h264_vaapi", "-qp", "23" }; }
    else if (enc == "h264_qsv")   o = { "-c:v", "h264_qsv", "-global_quality", "23", "-pix_fmt", "nv12" };
    else                          o = { "-c:v", "libx264", "-preset", "veryfast", "-crf", "21", "-pix_fmt", "yuv420p" };
}

juce::String encoderDescription (const juce::String& e)
{
    if (e == "h264_nvenc") return juce::String::fromUTF8 ("tarjeta gráfica NVIDIA (NVENC)");
    if (e == "h264_vaapi") return juce::String::fromUTF8 ("tarjeta gráfica Intel/AMD (VAAPI)");
    if (e == "h264_qsv") return juce::String::fromUTF8 ("Intel Quick Sync");
    return juce::String::fromUTF8 ("procesador (x264)");
}

namespace { juce::CriticalSection encLock; juce::String encFound; }
juce::String knownEncoder()
{
    if (! useGpu().load()) return "libx264";
    const juce::ScopedTryLock sl (encLock);
    return sl.isLocked() ? encFound : juce::String();
}

juce::String bestEncoder()
{
    auto& lock = encLock;
    auto& found = encFound;
    const juce::ScopedLock sl (lock);
    if (! useGpu().load()) return "libx264";
    if (found.isNotEmpty()) return found;
    found = "libx264";
    const auto ffm = ffmpeg::tool ("ffmpeg");
    if (! ffm.existsAsFile()) return found;
    for (auto enc : { "h264_nvenc", "h264_vaapi", "h264_qsv" })
    {
        if (juce::String (enc) == "h264_vaapi" && ! juce::File ("/dev/dri/renderD128").exists()) continue;
        juce::StringArray g, o;
        encoderArgs (enc, g, o);
        juce::StringArray args { ffm.getFullPathName(), "-v", "error", "-nostdin" };
        args.addArray (g);
        args.addArray ({ "-f", "lavfi", "-i", "color=c=black:s=320x240:r=30", "-t", "0.5" });
        args.addArray (o);
        args.addArray ({ "-f", "null", "-" });
        juce::ChildProcess p;
        if (! p.start (args, juce::ChildProcess::wantStdOut | juce::ChildProcess::wantStdErr)) continue;
        p.readAllProcessOutput();
        if (p.waitForProcessToFinish (15000) && p.getExitCode() == 0) { found = enc; break; }
        p.kill();
    }
    return found;
}

bool Recorder::start (const juce::File& tempVideo, int w, int h, int fps)
{
    const juce::ScopedLock sl (lock);
    const auto ffm = ffmpeg::tool ("ffmpeg");
    if (pipe != nullptr || ! ffm.existsAsFile()) return false;
    temp = tempVideo; width = w; height = h; rate = fps;
    temp.getParentDirectory().createDirectory();
    juce::StringArray g, o;
    encoder = bestEncoder();
    encoderArgs (encoder, g, o);
    auto join = [] (const juce::StringArray& a) { juce::String s; for (auto& x : a) s << " " << shellQuote (x); return s; };
    const auto cmd = shellQuote (ffm.getFullPathName()) + " -y -v error" + join (g) + " -f rawvideo -pix_fmt bgra -s " + juce::String (w) + "x" + juce::String (h)
                     + " -r " + juce::String (fps) + " -i -" + join (o) + " " + shellQuote (temp.getFullPathName());
#if JUCE_WINDOWS
    pipe = _popen (cmd.toRawUTF8(), "wb");
#else
    pipe = popen (cmd.toRawUTF8(), "w");
#endif
    row.allocate ((size_t) (w * 4), true);
    startTime = juce::Time::getMillisecondCounterHiRes();
    written = 0;
    return pipe != nullptr;
}

void Recorder::pushFrame (const juce::Image& frame)
{
    const juce::ScopedLock sl (lock);
    if (pipe == nullptr || frame.getWidth() != width || frame.getHeight() != height) return;
    // mantiene el ritmo exacto de fotogramas aunque el compositor se retrase o adelante
    const auto due = (juce::int64) ((juce::Time::getMillisecondCounterHiRes() - startTime) * 0.001 * rate) + 1;
    if (written >= due) return;
    const juce::Image::BitmapData bd (frame, juce::Image::BitmapData::readOnly);
    const bool direct = bd.pixelFormat == juce::Image::ARGB && bd.pixelStride == 4;   // en memoria ya es BGRA
    for (; written < due; ++written)
        for (int y = 0; y < height; ++y)
        {
            const juce::uint8* line = bd.getLinePointer (y);
            if (! direct)
            {
                for (int x = 0; x < width; ++x)
                {
                    const auto px = bd.getPixelColour (x, y);
                    auto* d = row.get() + x * 4;
                    d[0] = px.getBlue(); d[1] = px.getGreen(); d[2] = px.getRed(); d[3] = 255;
                }
                line = row.get();
            }
            if (fwrite (line, 1, (size_t) (width * 4), pipe) != (size_t) (width * 4)) return;
        }
}

juce::File Recorder::stop (const juce::File& wav)
{
    {
        const juce::ScopedLock sl (lock);
        if (pipe == nullptr) return {};
#if JUCE_WINDOWS
        _pclose (pipe);
#else
        pclose (pipe);
#endif
        pipe = nullptr;
    }
    if (! wav.existsAsFile()) return temp;
    const auto out = wav.withFileExtension ("mp4");
    juce::ChildProcess p;
    if (p.start (juce::StringArray { ffmpeg::tool ("ffmpeg").getFullPathName(), "-y", "-v", "error", "-i", temp.getFullPathName(),
                                     "-i", wav.getFullPathName(), "-c:v", "copy", "-c:a", "aac", "-b:a", "320k", "-shortest",
                                     out.getFullPathName() }))
    {
        p.waitForProcessToFinish (10 * 60 * 1000);
        if (out.existsAsFile()) { temp.deleteFile(); return out; }
    }
    return temp;
}
} // namespace torna::video
