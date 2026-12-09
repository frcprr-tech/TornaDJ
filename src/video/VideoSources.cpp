// TornaDJ — sampler de vídeo, cámaras, diapositivas y pantalla de karaoke entre canciones
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "VideoSources.h"
#include "engine/FFmpeg.h"
#include "library/Library.h"

namespace torna::video
{
static juce::String T (const char* s) { return juce::String::fromUTF8 (s); }

std::vector<juce::MemoryBlock> MjpegSplitter::push (const void* data, size_t n)
{
    // un JPEG va de FF D8 a FF D9 (dentro de los datos comprimidos un FF siempre va seguido de 00)
    std::vector<juce::MemoryBlock> out;
    pending.append (data, n);
    auto* b = static_cast<const juce::uint8*> (pending.getData());
    const size_t sz = pending.getSize(), none = (size_t) -1;
    size_t start = none, i = 0;
    while (i + 1 < sz)
    {
        if (start == none)
        {
            if (b[i] == 0xFF && b[i + 1] == 0xD8) { start = i; i += 2; } else ++i;
            continue;
        }
        if (b[i] == 0xFF && b[i + 1] == 0xD9) { out.emplace_back (b + start, i + 2 - start); start = none; i += 2; continue; }
        ++i;
    }
    if (start != none) { juce::MemoryBlock rest (b + start, sz - start); pending = rest; }
    else if (sz > 0 && b[sz - 1] == 0xFF) { juce::MemoryBlock rest (b + sz - 1, 1); pending = rest; }
    else pending.reset();
    return out;
}

static bool isImageFile (const juce::File& f)
{
    return f.hasFileExtension ("jpg;jpeg;png;bmp;webp;tif;tiff");
}

static juce::Image fitImage (const juce::Image& src, int w, int h)
{
    juce::Image out (juce::Image::RGB, w, h, true);
    if (! src.isValid()) return out;
    juce::Graphics g (out);
    g.fillAll (juce::Colours::black);
    g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
    g.drawImage (src, juce::Rectangle<float> (0, 0, (float) w, (float) h), juce::RectanglePlacement::centred);
    return out;
}

static juce::MemoryBlock toJpeg (const juce::Image& im, float quality = 0.8f)
{
    juce::MemoryOutputStream mo;
    juce::JPEGImageFormat jpg;
    jpg.setQuality (quality);
    jpg.writeImageToStream (im, mo);
    return mo.getMemoryBlock();
}

static juce::Image fromJpeg (const juce::MemoryBlock& b)
{
    return juce::ImageFileFormat::loadFrom (b.getData(), b.getSize());
}

// ------------------------------------------------------------------------------------------------
juce::var Sources::Sample::toVar() const
{
    auto* o = new juce::DynamicObject();
    o->setProperty ("name", name); o->setProperty ("file", file.getFullPathName());
    o->setProperty ("start", start); o->setProperty ("length", length); o->setProperty ("loop", loop);
    o->setProperty ("place", place); o->setProperty ("beatSync", beatSync);
    return juce::var (o);
}

Sources::Sample Sources::Sample::fromVar (const juce::var& v)
{
    Sample s;
    s.name = v["name"].toString(); s.file = juce::File (v["file"].toString());
    s.start = (double) v["start"]; s.length = (double) v["length"]; s.loop = (bool) v["loop"];
    s.place = (int) v["place"]; s.beatSync = (bool) v["beatSync"];
    return s;
}

/** Prepara los huecos del sampler (FFmpeg → fotogramas JPEG de 640×360 a 25 fps) de uno en uno. */
class Sources::Preparer : private juce::Thread
{
public:
    explicit Preparer (Sources& o) : juce::Thread (juce::String::fromUTF8 ("TornaDJ sampler de vídeo")), owner (o) { startThread (juce::Thread::Priority::low); }
    ~Preparer() override { signalThreadShouldExit(); wake.signal(); stopThread (5000); }
    void add (int slot) { { const juce::ScopedLock sl (qlock); queue.addIfNotAlreadyThere (slot); } wake.signal(); }
private:
    void run() override
    {
        while (! threadShouldExit())
        {
            int slot = -1;
            { const juce::ScopedLock sl (qlock); if (! queue.isEmpty()) slot = queue.removeAndReturn (0); }
            if (slot < 0) { wake.wait (500); continue; }
            Sample s;
            { const juce::ScopedLock sl (owner.lock); s = owner.slots[(size_t) slot]; }
            std::vector<juce::MemoryBlock> frames;
            double fps = 25.0;
            juce::String err;
            if (! s.file.existsAsFile()) err = T ("no se encuentra el archivo");
            else if (isImageFile (s.file))
            {
                const auto im = juce::ImageFileFormat::loadFrom (s.file);
                if (! im.isValid()) err = T ("no se pudo abrir la imagen");
                else { frames.push_back (toJpeg (fitImage (im, kW, kH), 0.88f)); fps = 1.0; }
            }
            else
            {
                const auto ff = ffmpeg::tool ("ffmpeg");
                if (! ff.existsAsFile()) err = T ("hace falta FFmpeg para usar vídeos en el sampler");
                else
                {
                    juce::StringArray a { ff.getFullPathName(), "-hide_banner", "-loglevel", "error", "-nostdin" };
                    if (s.start > 0.0) a.addArray ({ "-ss", juce::String (s.start, 3) });
                    a.addArray ({ "-i", s.file.getFullPathName(), "-t", juce::String (s.length > 0.0 ? juce::jmin (s.length, 20.0) : 20.0, 3), "-an",
                                  "-vf", "scale=" + juce::String (kW) + ":" + juce::String (kH) + ":force_original_aspect_ratio=decrease,pad="
                                       + juce::String (kW) + ":" + juce::String (kH) + ":(ow-iw)/2:(oh-ih)/2,fps=25",
                                  "-q:v", "5", "-f", "image2pipe", "-vcodec", "mjpeg", "pipe:1" });
                    juce::ChildProcess p;
                    if (! p.start (a, juce::ChildProcess::wantStdOut)) err = T ("no se pudo ejecutar FFmpeg");
                    else
                    {
                        MjpegSplitter split;
                        char buf[65536];
                        for (;;)
                        {
                            if (threadShouldExit()) { p.kill(); return; }
                            const int n = p.readProcessOutput (buf, sizeof (buf));
                            if (n <= 0) break;
                            for (auto& f : split.push (buf, (size_t) n)) frames.push_back (std::move (f));
                        }
                        if (frames.empty()) err = T ("FFmpeg no pudo leer el vídeo");
                    }
                }
            }
            {
                const juce::ScopedLock sl (owner.lock);
                auto& d = owner.slots[(size_t) slot];
                if (d.file != s.file) continue;   // lo cambiaron mientras se preparaba
                d.frames = std::move (frames); d.fps = fps; d.ready = err.isEmpty(); d.failed = ! d.ready; d.error = err;
            }
            owner.notifyChanged();
        }
    }
    Sources& owner;
    juce::CriticalSection qlock;
    juce::Array<int> queue;
    juce::WaitableEvent wake;
};

/** Lee una cámara con FFmpeg (v4l2 en Linux, DirectShow en Windows) y guarda el último fotograma. */
class Sources::CameraThread : private juce::Thread
{
public:
    CameraThread (const Camera& c) : juce::Thread (juce::String::fromUTF8 ("TornaDJ cámara")), cam (c) {}
    ~CameraThread() override { signalThreadShouldExit(); if (proc != nullptr) proc->kill(); stopThread (4000); }
    bool begin (juce::String& error)
    {
        const auto ff = ffmpeg::tool ("ffmpeg");
        if (! ff.existsAsFile()) { error = T ("hace falta FFmpeg para usar la cámara"); return false; }
        juce::StringArray a { ff.getFullPathName(), "-hide_banner", "-loglevel", "error", "-nostdin" };
       #if JUCE_WINDOWS
        a.addArray ({ "-f", "dshow", "-i", "video=" + cam.device });
       #else
        a.addArray ({ "-f", "v4l2", "-i", cam.device });
       #endif
        a.addArray ({ "-an", "-vf", "scale=" + juce::String (kW) + ":" + juce::String (kH) + ":force_original_aspect_ratio=decrease,pad="
                          + juce::String (kW) + ":" + juce::String (kH) + ":(ow-iw)/2:(oh-ih)/2,fps=25",
                      "-q:v", "6", "-f", "image2pipe", "-vcodec", "mjpeg", "pipe:1" });
        proc = std::make_unique<juce::ChildProcess>();
        if (! proc->start (a, juce::ChildProcess::wantStdOut | juce::ChildProcess::wantStdErr)) { error = T ("no se pudo ejecutar FFmpeg"); return false; }
        startThread();
        // espera el primer fotograma (o el error)
        for (int i = 0; i < 60; ++i)
        {
            juce::Thread::sleep (100);
            { const juce::ScopedLock sl (lock); if (latest.getSize() > 0) return true; }
            if (! isThreadRunning()) break;
        }
        const juce::ScopedLock sl (lock);
        error = lastError.isNotEmpty() ? lastError : T ("la cámara no mandó imagen (¿la está usando otro programa?)");
        return false;
    }
    juce::MemoryBlock frame() const { const juce::ScopedLock sl (lock); return latest; }
    const Camera cam;
private:
    void run() override
    {
        MjpegSplitter split;
        char buf[65536];
        juce::String text;
        while (! threadShouldExit())
        {
            const int n = proc->readProcessOutput (buf, sizeof (buf));
            if (n <= 0) break;
            auto frames = split.push (buf, (size_t) n);
            if (! frames.empty()) { const juce::ScopedLock sl (lock); latest = std::move (frames.back()); }
            else if (latest.getSize() == 0 && n < 4096) text += juce::String::fromUTF8 (buf, n);   // mensajes de error antes del primer fotograma
        }
        const juce::ScopedLock sl (lock);
        lastError = text.trim().getLastCharacters (160);
    }
    std::unique_ptr<juce::ChildProcess> proc;
    mutable juce::CriticalSection lock;
    juce::MemoryBlock latest;
    juce::String lastError;
};

// ------------------------------------------------------------------------------------------------
void Sources::notifyChanged()
{
    std::weak_ptr<bool> w = alive;
    juce::MessageManager::callAsync ([this, w] { if (w.lock() != nullptr && onChanged) onChanged(); });
}

Sources::Sources() : preparer (std::make_unique<Preparer> (*this)) {}
Sources::~Sources() { camThread.reset(); preparer.reset(); }

void Sources::loadSample (int slot, const Sample& s)
{
    if (slot < 0 || slot >= kSlots) return;
    {
        const juce::ScopedLock sl (lock);
        auto& d = slots[(size_t) slot];
        d = s; d.frames.clear(); d.ready = false; d.failed = false; d.error = {};
        if (d.name.isEmpty()) d.name = s.file.getFileNameWithoutExtension();
        if (playing.load() == slot) playing = -1;
        if (decodedSlot == slot) decodedSlot = -1;
    }
    preparer->add (slot);
}

void Sources::clearSample (int slot)
{
    if (slot < 0 || slot >= kSlots) return;
    const juce::ScopedLock sl (lock);
    slots[(size_t) slot] = {};
    if (playing.load() == slot) playing = -1;
    if (decodedSlot == slot) decodedSlot = -1;
}

Sources::Sample Sources::sampleInfo (int slot) const
{
    const juce::ScopedLock sl (lock);
    Sample s = slots[(size_t) juce::jlimit (0, kSlots - 1, slot)];
    const int n = (int) s.frames.size();
    s.frames.clear();
    s.length = s.length > 0 ? s.length : (s.ready ? n / juce::jmax (1.0, s.fps) : 0.0);
    return s;
}

void Sources::trigger (int slot)
{
    if (slot < 0 || slot >= kSlots) return;
    const juce::ScopedLock sl (lock);
    if (playing.load() == slot) { playing = -1; return; }
    if (! slots[(size_t) slot].ready) return;
    playing = slot;
    playStart = juce::Time::getMillisecondCounterHiRes() * 0.001;
}

void Sources::stopAll() { playing = -1; stopSlides(); }

juce::var Sources::samplerState() const
{
    const juce::ScopedLock sl (lock);
    juce::Array<juce::var> a;
    for (auto& s : slots) a.add (s.file == juce::File() ? juce::var() : s.toVar());
    return a;
}

void Sources::restoreSampler (const juce::var& v)
{
    if (auto* a = v.getArray())
        for (int i = 0; i < juce::jmin (kSlots, a->size()); ++i)
            if ((*a)[i].isObject())
            {
                const auto s = Sample::fromVar ((*a)[i]);
                if (s.file.existsAsFile()) loadSample (i, s);
            }
}

void Sources::recordInto (int slot, double seconds, const juce::String& name)
{
    if (slot < 0 || slot >= kSlots) return;
    const juce::ScopedLock sl (lock);
    recFrames.clear();
    recSeconds = juce::jlimit (1.0, 20.0, seconds);
    recUntil = 0;   // empieza con el próximo fotograma
    recLast = 0;
    recName = name;
    recSlot = slot;
}

void Sources::feedRecorder (const juce::Image& output, double now)
{
    const int slot = recSlot.load();
    if (slot < 0) return;
    {
        const juce::ScopedLock sl (lock);
        if (recUntil == 0) recUntil = now + recSeconds;
        if (now - recLast < 1.0 / 25.0 - 0.004) return;
        recLast = now;
    }
    auto small = output.rescaled (kW, kH, juce::Graphics::mediumResamplingQuality);
    auto jpg = toJpeg (small, 0.8f);
    const juce::ScopedLock sl (lock);
    recFrames.push_back (std::move (jpg));
    if (now < recUntil) return;
    // terminado: el hueco queda listo enseguida (en memoria) y además se guarda como vídeo para la próxima vez
    auto& d = slots[(size_t) slot];
    d = {};
    d.name = recName.isNotEmpty() ? recName : T ("Grabación");
    d.frames = recFrames; d.fps = 25.0; d.ready = true; d.loop = true;
    const auto folder = Library::dataDirectory().getChildFile ("sampler-de-video");
    folder.createDirectory();
    const auto out = folder.getNonexistentChildFile (juce::File::createLegalFileName (d.name), ".mp4", false);
    d.file = out;
    auto frames = recFrames;
    recFrames.clear();
    recSlot = -1;
    if (decodedSlot == slot) decodedSlot = -1;
    juce::Thread::launch ([frames, out]
    {
        // los fotogramas a un MJPEG temporal y FFmpeg lo pasa a MP4 (H.264, se abre en cualquier reproductor)
        const auto tmp = out.withFileExtension (".mjpeg");
        { juce::FileOutputStream fo (tmp); if (fo.openedOk()) for (auto& f : frames) fo.write (f.getData(), f.getSize()); }
        const auto ff = ffmpeg::tool ("ffmpeg");
        if (ff.existsAsFile())
        {
            juce::ChildProcess p;
            if (p.start (juce::StringArray { ff.getFullPathName(), "-hide_banner", "-loglevel", "error", "-nostdin", "-y", "-f", "mjpeg", "-framerate", "25",
                                             "-i", tmp.getFullPathName(), "-c:v", "libx264", "-pix_fmt", "yuv420p", "-preset", "veryfast", out.getFullPathName() }))
                p.waitForProcessToFinish (120000);
        }
        if (! out.existsAsFile()) tmp.moveFileTo (out.withFileExtension (".mjpeg"));
        else tmp.deleteFile();
    });
    notifyChanged();
}

// ------------------------------------------------------------------------------------------------
std::vector<Sources::Camera> Sources::listCameras()
{
    std::vector<Camera> out;
   #if JUCE_WINDOWS
    const auto ff = ffmpeg::tool ("ffmpeg");
    if (! ff.existsAsFile()) return out;
    juce::ChildProcess p;
    if (! p.start (juce::StringArray { ff.getFullPathName(), "-hide_banner", "-list_devices", "true", "-f", "dshow", "-i", "dummy" },
                   juce::ChildProcess::wantStdOut | juce::ChildProcess::wantStdErr)) return out;
    const auto text = p.readAllProcessOutput();
    for (auto line : juce::StringArray::fromLines (text))
        if (line.contains ("(video)") && line.contains ("\""))
        {
            const auto name = line.fromFirstOccurrenceOf ("\"", false, false).upToFirstOccurrenceOf ("\"", false, false);
            if (name.isNotEmpty()) out.push_back ({ name, name });
        }
   #else
    for (int i = 0; i < 64; ++i)
    {
        const juce::File dev ("/dev/video" + juce::String (i));
        if (! dev.exists()) continue;
        const auto sys = juce::File ("/sys/class/video4linux/video" + juce::String (i));
        // cada cámara crea dos dispositivos: el de imagen (index 0) y el de metadatos
        if (sys.getChildFile ("index").exists() && sys.getChildFile ("index").loadFileAsString().trim() != "0") continue;
        auto name = sys.getChildFile ("name").loadFileAsString().trim();
        if (name.isEmpty()) name = T ("Cámara ") + juce::String (i);
        out.push_back ({ name + " (video" + juce::String (i) + ")", dev.getFullPathName() });
    }
   #endif
    return out;
}

bool Sources::startCamera (const Camera& c, int place, juce::String& error)
{
    stopCamera();
    auto t = std::make_unique<CameraThread> (c);
    if (! t->begin (error)) return false;
    cameraPlace = place;
    const juce::ScopedLock sl (lock);
    camThread = std::move (t);
    return true;
}

void Sources::stopCamera()
{
    std::unique_ptr<CameraThread> old;
    { const juce::ScopedLock sl (lock); old = std::move (camThread); }
    old.reset();
}

juce::String Sources::cameraName() const
{
    const juce::ScopedLock sl (lock);
    return camThread != nullptr ? camThread->cam.name : juce::String();
}

// ------------------------------------------------------------------------------------------------
void Sources::startSlides (const juce::File& folder, double secondsEach, bool shuffle, int place)
{
    auto files = folder.findChildFiles (juce::File::findFiles, false, "*.jpg;*.jpeg;*.png;*.bmp;*.webp;*.JPG;*.JPEG;*.PNG");
    files.sort();
    if (shuffle)
    {
        auto& r = juce::Random::getSystemRandom();
        for (int i = files.size(); --i > 0;) files.swap (i, r.nextInt (i + 1));
    }
    const juce::ScopedLock sl (lock);
    slideFiles = files;
    slideEach = juce::jlimit (1.0, 600.0, secondsEach);
    slidesPlace = place;
    slidesStart = juce::Time::getMillisecondCounterHiRes() * 0.001;
    slideCache.clear();
    slidesActive = ! files.isEmpty();
}

void Sources::stopSlides()
{
    slidesActive = false;
    const juce::ScopedLock sl (lock);
    slideCache.clear();
}

int Sources::slideCount() const { const juce::ScopedLock sl (lock); return slideFiles.size(); }

// ------------------------------------------------------------------------------------------------
void Sources::setKaraokeBreak (const juce::Image& background, const juce::StringArray& nextSingers, bool on)
{
    const juce::ScopedLock sl (lock);
    kbBackground = background.isValid() ? fitImage (background, 1280, 720) : juce::Image();
    kbSingers = nextSingers;
    kbOn = on;
}

bool Sources::drawKaraokeBreak (juce::Graphics& g, int W, int H, double now)
{
    if (! kbOn.load()) return false;
    juce::Image bg; juce::StringArray singers;
    { const juce::ScopedLock sl (lock); bg = kbBackground; singers = kbSingers; }
    if (bg.isValid()) g.drawImage (bg, juce::Rectangle<float> (0, 0, (float) W, (float) H), juce::RectanglePlacement::fillDestination);
    else g.setGradientFill (juce::ColourGradient (juce::Colour (0xff1b1030), 0, 0, juce::Colour (0xff07080b), 0, (float) H, false)), g.fillAll();
    // panel con los próximos cantantes
    const float pulse = 0.85f + 0.15f * (float) std::sin (now * 2.0);
    auto panel = juce::Rectangle<float> (W * 0.5f - 400.0f, H * 0.16f, 800.0f, H * 0.68f);
    g.setColour (juce::Colours::black.withAlpha (0.62f));
    g.fillRoundedRectangle (panel, 18.0f);
    auto r = panel.reduced (34.0f, 26.0f);
    g.setColour (juce::Colour (0xffffc94a).withAlpha (pulse));
    g.setFont (juce::FontOptions (46.0f, juce::Font::bold));
    g.drawText (T ("KARAOKE"), r.removeFromTop (58.0f), juce::Justification::centred);
    g.setColour (juce::Colours::white.withAlpha (0.85f));
    g.setFont (juce::FontOptions (26.0f));
    g.drawText (singers.isEmpty() ? T ("¡Apúntate para cantar!") : T ("Próximos cantantes"), r.removeFromTop (40.0f), juce::Justification::centred);
    r.removeFromTop (14.0f);
    for (int i = 0; i < juce::jmin (6, singers.size()); ++i)
    {
        auto row = r.removeFromTop (i == 0 ? 62.0f : 48.0f);
        if (i == 0)
        {
            g.setColour (juce::Colour (0xffffc94a).withAlpha (0.18f));
            g.fillRoundedRectangle (row.reduced (0, 4), 10.0f);
        }
        g.setColour (i == 0 ? juce::Colour (0xffffc94a) : juce::Colours::white.withAlpha (0.9f));
        g.setFont (juce::FontOptions (i == 0 ? 36.0f : 30.0f, i == 0 ? juce::Font::bold : juce::Font::plain));
        g.drawText ((i == 0 ? T ("Ahora: ") : juce::String (i + 1) + ".  ") + singers[i], row.reduced (18, 0), juce::Justification::centredLeft, true);
    }
    if (singers.size() > 6)
    {
        g.setColour (juce::Colours::white.withAlpha (0.6f));
        g.setFont (juce::FontOptions (22.0f));
        g.drawText (T ("… y ") + juce::String (singers.size() - 6) + T (" más"), r.removeFromTop (34.0f), juce::Justification::centred);
    }
    return true;
}

void Sources::drawPlaced (juce::Graphics& g, const juce::Image& im, int W, int H, int place, float alpha)
{
    if (! im.isValid()) return;
    g.setOpacity (alpha);
    if (place == 0) g.drawImage (im, juce::Rectangle<float> (0, 0, (float) W, (float) H), juce::RectanglePlacement::centred);
    else
    {
        // recuadro arriba a la derecha, un tercio del ancho, con borde
        const float w = W / 3.0f, h = w * 9.0f / 16.0f;
        const auto box = juce::Rectangle<float> (W - w - 24.0f, 24.0f, w, h);
        g.setOpacity (1.0f);
        g.setColour (juce::Colours::black.withAlpha (0.7f * alpha));
        g.fillRoundedRectangle (box.expanded (4.0f), 6.0f);
        g.setOpacity (alpha);
        g.drawImage (im, box, juce::RectanglePlacement::centred);
    }
    g.setOpacity (1.0f);
}

void Sources::draw (juce::Graphics& g, int W, int H, double now, double beatSeconds)
{
    // 1) diapositivas (debajo), 2) cámara, 3) el clip del sampler (encima de todo)
    if (slidesActive.load())
    {
        juce::Image cur, next; float fade = 0.0f; int place = 0;
        {
            const juce::ScopedLock sl (lock);
            const int n = slideFiles.size();
            if (n > 0)
            {
                const double el = now - slidesStart;
                const int idx = (int) std::floor (el / slideEach) % n;
                const double inSlide = std::fmod (el, slideEach);
                auto get = [this] (int i) -> juce::Image
                {
                    auto it = slideCache.find (i);
                    if (it != slideCache.end()) return it->second;
                    if (slideCache.size() > 3) slideCache.erase (slideCache.begin());
                    auto im = fitImage (juce::ImageFileFormat::loadFrom (slideFiles[i]), 1280, 720);
                    slideCache[i] = im;
                    return im;
                };
                cur = get (idx);
                if (inSlide > slideEach - 1.0) { next = get ((idx + 1) % n); fade = (float) (inSlide - (slideEach - 1.0)); }
                place = slidesPlace;
            }
        }
        drawPlaced (g, cur, W, H, place, 1.0f);
        if (next.isValid()) drawPlaced (g, next, W, H, place, fade);
    }
    juce::MemoryBlock camFrame;
    { const juce::ScopedLock sl (lock); if (camThread != nullptr) camFrame = camThread->frame(); }
    if (camFrame.getSize() > 0) drawPlaced (g, fromJpeg (camFrame), W, H, cameraPlace.load(), 1.0f);

    const int slot = playing.load();
    if (slot < 0) return;
    juce::Image im; int place = 0; float alpha = 1.0f;
    {
        const juce::ScopedLock sl (lock);
        auto& s = slots[(size_t) slot];
        const int n = (int) s.frames.size();
        if (! s.ready || n == 0) { playing = -1; return; }
        double el = now - playStart;
        double dur = n / juce::jmax (1.0, s.fps);
        if (s.fps <= 1.0) dur = 4.0;   // una imagen: 4 s (o mientras siga disparada, si repite)
        // al ritmo: el clip dura justo 1, 2, 4 u 8 compases del plato principal
        double speed = 1.0;
        if (s.beatSync && beatSeconds > 0.05 && s.fps > 1.0)
        {
            double bars = 1.0;
            while (bars < 8.0 && std::abs (bars * 4.0 * beatSeconds - dur) > std::abs (bars * 8.0 * beatSeconds - dur)) bars *= 2.0;
            speed = dur / (bars * 4.0 * beatSeconds);
        }
        double t = el * speed;
        if (t >= dur)
        {
            if (! s.loop) { playing = -1; return; }
            t = std::fmod (t, dur);
        }
        // entra y sale con un fundido corto
        alpha = (float) juce::jlimit (0.0, 1.0, juce::jmin (el / 0.15, s.loop ? 1.0 : (dur - t) / 0.2));
        const int idx = s.fps <= 1.0 ? 0 : juce::jlimit (0, n - 1, (int) (t * s.fps));
        if (decodedSlot != slot || decodedIndex != idx) { decoded = fromJpeg (s.frames[(size_t) idx]); decodedSlot = slot; decodedIndex = idx; }
        im = decoded;
        place = s.place;
    }
    drawPlaced (g, im, W, H, place, alpha);
}
} // namespace torna::video
