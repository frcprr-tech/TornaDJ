#include "VideoMixer.h"
#include "VideoSources.h"
#include <iostream>
#include "BinaryData.h"

namespace torna::video
{
static juce::Font vfont (float h, bool bold = true) { return juce::Font (juce::FontOptions (h, bold ? juce::Font::bold : juce::Font::plain)); }
static juce::String upper (const juce::String& s)
{
    // toUpperCase de JUCE no cambia las vocales con tilde
    return s.toUpperCase().replace (juce::String::fromUTF8 ("á"), juce::String::fromUTF8 ("Á")).replace (juce::String::fromUTF8 ("é"), juce::String::fromUTF8 ("É"))
            .replace (juce::String::fromUTF8 ("í"), juce::String::fromUTF8 ("Í")).replace (juce::String::fromUTF8 ("ó"), juce::String::fromUTF8 ("Ó"))
            .replace (juce::String::fromUTF8 ("ú"), juce::String::fromUTF8 ("Ú")).replace (juce::String::fromUTF8 ("ñ"), juce::String::fromUTF8 ("Ñ"))
            .replace (juce::String::fromUTF8 ("ü"), juce::String::fromUTF8 ("Ü"));
}
static const juce::Colour deckCol[2] = { juce::Colour (0xff29b0d4), juce::Colour (0xffe14b52) };

Mixer::Mixer (AudioEngine& e) : juce::Thread (juce::String::fromUTF8 ("TornaDJ mezclador de vídeo")), engine (e)
{
    output = juce::Image (juce::Image::ARGB, W, H, true);
    work = juce::Image (juce::Image::ARGB, W, H, true);
    for (auto& im : deckImg) im = juce::Image (juce::Image::ARGB, W, H, true);
    logo = juce::ImageCache::getFromMemory (BinaryData::icon256_png, BinaryData::icon256_pngSize);
    extra = std::make_unique<Sources>();
    startThread (juce::Thread::Priority::normal);
}

Mixer::~Mixer()
{
    stopThread (3000);
    recorder.stop ({});
    extra.reset();
}

void Mixer::setDeck (int deck, TrackData::Ptr track, Clip::Ptr clip)
{
    const juce::ScopedLock sl (lock);
    decks[(size_t) deck] = { track, clip, Lyrics::findFor (track != nullptr ? track->file : juce::File()), juce::Time::getMillisecondCounterHiRes() * 0.001 };
    if (deck == lastMain) titleStart = juce::Time::getMillisecondCounterHiRes() * 0.001;
}

void Mixer::run()
{
    backgroundPriority (6);
    double next = juce::Time::getMillisecondCounterHiRes();
    while (! threadShouldExit())
    {
        if (enabled.load())
        {
            static const bool prof = juce::SystemStats::getEnvironmentVariable ("TORNADJ_VIDEO_PROFILE", {}).isNotEmpty();
            const double p0 = juce::Time::getMillisecondCounterHiRes();
            compose (work);
            {
                static double accAll = 0; static int nAll = 0;
                accAll += juce::Time::getMillisecondCounterHiRes() - p0;
                if (++nAll == 150) { avgComposeMs.store ((float) (accAll / nAll)); accAll = 0; nAll = 0; }
            }
            extra->feedRecorder (work, juce::Time::getMillisecondCounterHiRes() * 0.001);   // grabar un trozo al sampler de vídeo
            if (prof)
            {
                static double acc = 0; static int n = 0;
                acc += juce::Time::getMillisecondCounterHiRes() - p0;
                if (++n == 150) { std::cout << "video: componer " << juce::String (acc / n, 1) << " ms/fotograma; platos " << juce::String (profDeck / n, 1)
                                            << " ms (decodificar " << juce::String (profDecode / n, 1) << " ms); letra " << juce::String (profLyrics / n, 1) << " ms" << std::endl; acc = 0; n = 0; profDeck = profLyrics = profDecode = 0; }
            }
            Brand b; { const juce::ScopedLock sl (lock); b = brand; }
            // la marca puede ir en la pantalla, en lo grabado/emitido, en los dos o en ninguno
            const bool sameForStream = ! b.any() || b.onScreen == b.onStream;
            if (! sameForStream)
            {
                if (streamWork.getWidth() != W) streamWork = juce::Image (juce::Image::ARGB, W, H, false);
                { juce::Graphics gs (streamWork); gs.drawImageAt (work, 0, 0); if (b.onStream) drawBrand (gs, b, W, H); }
            }
            // imagen ya escalada para la ventana de salida (si está abierta y no mide 1280×720); la marca
            // se dibuja después, al tamaño de la pantalla, para que el logo y las letras salgan nítidos
            const int sw = screenW.load(), sh = screenH.load();
            const bool wantScaled = sw > 0 && sh > 0 && ! (sw == W && sh == H);
            if (wantScaled)
            {
                const auto busyS = scaledWork.isValid() && scaledWork.getPixelData() != nullptr && scaledWork.getPixelData()->getReferenceCount() > 1;
                if (busyS || scaledWork.getWidth() != sw || scaledWork.getHeight() != sh) scaledWork = juce::Image (juce::Image::ARGB, sw, sh, false);
                scaleInto (work, scaledWork, screenFill.load());
                if (b.any() && b.onScreen)
                {
                    juce::Graphics gs (scaledWork);
                    const float px = screenFill.load() ? juce::jmax ((float) sw / W, (float) sh / H) : juce::jmin ((float) sw / W, (float) sh / H);
                    // con «encajar», la marca va dentro de la imagen (no sobre las franjas negras)
                    const int iw = juce::jmin (sw, juce::roundToInt (W * px)), ih = juce::jmin (sh, juce::roundToInt (H * px));
                    gs.setOrigin ((sw - iw) / 2, (sh - ih) / 2);
                    drawBrand (gs, b, iw, ih, px);
                }
            }
            if (b.any() && b.onScreen) { juce::Graphics gw (work); drawBrand (gw, b, W, H); }
            const auto& forStream = sameForStream ? work : streamWork;
            if (recorder.isRecording()) recorder.pushFrame (forStream);
            std::function<void (const juce::Image&)> sink;
            { const juce::ScopedLock sl (lock); sink = onStreamFrame; }
            if (sink) sink (forStream);
            {
                const juce::ScopedLock sl (outLock);
                std::swap (output, work);
                if (wantScaled) std::swap (scaledOut, scaledWork); else { scaledOut = {}; scaledWork = {}; }
                if (sameForStream) streamOut = {}; else std::swap (streamOut, streamWork);
            }
            // Si la pantalla (o la grabación) aún tiene la imagen anterior, no se reescribe encima:
            // eso producía franjas negras y parpadeos al dibujar una imagen a medio componer.
            auto busy = [] (const juce::Image& im) { return im.isValid() && im.getPixelData() != nullptr && im.getPixelData()->getReferenceCount() > 1; };
            if (busy (work)) work = juce::Image (juce::Image::ARGB, W, H, true);
            if (busy (streamWork)) streamWork = juce::Image (juce::Image::ARGB, W, H, false);
            if (work.getWidth() != W) work = juce::Image (juce::Image::ARGB, W, H, true);
            ++frameCounter;
        }
        {
            const int fps = lowPower().load() ? 15 : FPS;   // PC viejo: la mitad de imágenes por segundo
            next += 1000.0 / (previewOnly.load() ? fps / 2 : fps);
        }
        const double wait = next - juce::Time::getMillisecondCounterHiRes();
        if (wait > 0) juce::Thread::sleep ((int) wait);
        else next = juce::Time::getMillisecondCounterHiRes();   // si va lento, no acumula retraso
    }
}

// ------------------------------------------------------------------------------------------------
void Mixer::scaleInto (const juce::Image& src, juce::Image& dst, bool fillDst)
{
    const int sw = src.getWidth(), sh = src.getHeight(), dw = dst.getWidth(), dh = dst.getHeight();
    if (sw <= 1 || sh <= 1 || dw <= 0 || dh <= 0) return;
    // rectángulo de destino (encajar) o de origen (llenar), centrado y sin deformar
    double scale = fillDst ? juce::jmax ((double) dw / sw, (double) dh / sh) : juce::jmin ((double) dw / sw, (double) dh / sh);
    const int outW = juce::jmin (dw, (int) std::lround (sw * scale)), outH = juce::jmin (dh, (int) std::lround (sh * scale));
    const int ox = (dw - outW) / 2, oy = (dh - outH) / 2;
    const double srcX0 = (sw - outW / scale) * 0.5, srcY0 = (sh - outH / scale) * 0.5;
    const juce::Image::BitmapData s (src, juce::Image::BitmapData::readOnly);
    juce::Image::BitmapData d (dst, juce::Image::BitmapData::writeOnly);
    if (s.pixelStride != 4 || d.pixelStride != 4) return;
    // tablas por columna: píxel de origen y peso (8 bits) — se calculan una vez por fotograma
    thread_local std::vector<int> xs; thread_local std::vector<int> xw;
    xs.resize ((size_t) outW); xw.resize ((size_t) outW);
    for (int x = 0; x < outW; ++x)
    {
        const double fx = juce::jlimit (0.0, sw - 1.001, srcX0 + (x + 0.5) / scale - 0.5);
        xs[(size_t) x] = (int) fx; xw[(size_t) x] = (int) ((fx - (int) fx) * 256.0);
    }
    for (int y = 0; y < dh; ++y)
    {
        auto* out = reinterpret_cast<juce::uint32*> (d.getLinePointer (y));
        if (y < oy || y >= oy + outH) { std::fill (out, out + dw, 0xff000000u); continue; }
        std::fill (out, out + ox, 0xff000000u);
        std::fill (out + ox + outW, out + dw, 0xff000000u);
        const double fy = juce::jlimit (0.0, sh - 1.001, srcY0 + (y - oy + 0.5) / scale - 0.5);
        const int y0 = (int) fy; const juce::uint32 wy = (juce::uint32) ((fy - y0) * 256.0), iy = 256 - wy;
        const auto* r0 = reinterpret_cast<const juce::uint32*> (s.getLinePointer (y0));
        const auto* r1 = reinterpret_cast<const juce::uint32*> (s.getLinePointer (juce::jmin (sh - 1, y0 + 1)));
        auto* o = out + ox;
        for (int x = 0; x < outW; ++x)
        {
            const int sx = xs[(size_t) x];
            const juce::uint32 wx = (juce::uint32) xw[(size_t) x], ix = 256 - wx;
            const juce::uint32 a = r0[sx], b = r0[sx + 1], c = r1[sx], e = r1[sx + 1];
            // dos canales a la vez (máscaras 0x00ff00ff): la mitad de multiplicaciones
            auto mix = [] (juce::uint32 p, juce::uint32 q, juce::uint32 wp, juce::uint32 wq)
            {
                const juce::uint32 rb = (((p & 0x00ff00ffu) * wp + (q & 0x00ff00ffu) * wq) >> 8) & 0x00ff00ffu;
                const juce::uint32 ag = ((((p >> 8) & 0x00ff00ffu) * wp + ((q >> 8) & 0x00ff00ffu) * wq)) & 0xff00ff00u;
                return rb | ag;
            };
            o[x] = mix (mix (a, b, ix, wx), mix (c, e, ix, wx), iy, wy) | 0xff000000u;
        }
    }
}

// ------------------------------------------------------------------------------------------------
void Mixer::renderVisualizer (juce::Graphics& g, int d, juce::Rectangle<int> area, double pos)
{
    using namespace juce;
    TrackData::Ptr t; Clip::Ptr clip;
    { const ScopedLock sl (lock); t = decks[(size_t) d].track; clip = decks[(size_t) d].clip; }
    const auto col = deckCol[d];
    auto& st = engine.state (d);
    const double bpm = st.bpm.load();
    double phase = 0;
    if (bpm > 0) { const double x = (pos - st.firstBeat.load()) / (60.0 / bpm); phase = x - std::floor (x); }
    const float pulse = (float) std::exp (-phase * 6.0);   // golpe en cada tiempo

    // fondo
    g.setGradientFill (ColourGradient (col.darker (2.2f), (float) area.getX(), (float) area.getY(),
                                       Colour (0xff07080b), (float) area.getRight(), (float) area.getBottom(), false));
    g.fillRect (area);
    const auto c = area.getCentre().toFloat().translated (0.0f, lyricsOnScreen.load() ? -(float) area.getHeight() * 0.10f : 0.0f);
    // anillos al ritmo
    for (int k = 0; k < 3; ++k)
    {
        const float r = (float) area.getHeight() * (0.28f + 0.16f * k + 0.05f * pulse);
        g.setColour (col.withAlpha (0.10f + 0.12f * pulse / (k + 1)));
        g.drawEllipse (c.x - r, c.y - r, r * 2, r * 2, 3.0f + 4.0f * pulse);
    }
    // onda circular a partir de la forma de onda de la canción
    if (t != nullptr && ! t->wave.empty())
    {
        Path p;
        const int N = 180;
        const float base = (float) area.getHeight() * 0.27f;
        for (int i = 0; i <= N; ++i)
        {
            const double tt = pos - 1.2 + 1.2 * i / N;
            const int bi = jlimit (0, (int) t->wave.size() - 1, (int) (tt * t->wavePerSecond));
            const auto& w = t->wave[(size_t) bi];
            const float amp = (w.low * 0.6f + w.mid * 0.3f + w.high * 0.3f) / 255.0f;
            const float a = MathConstants<float>::twoPi * i / N - MathConstants<float>::halfPi;
            const float r = base + amp * (float) area.getHeight() * 0.16f * (0.7f + 0.3f * pulse);
            const auto pt = Point<float> (c.x + std::cos (a) * r, c.y + std::sin (a) * r);
            if (i == 0) p.startNewSubPath (pt); else p.lineTo (pt);
        }
        p.closeSubPath();
        g.setColour (col.withAlpha (0.35f));
        g.fillPath (p);
        g.setColour (col.brighter (0.4f));
        g.strokePath (p, PathStrokeType (3.0f));
    }
    // carátula o logotipo en el centro
    const auto cover = clip != nullptr ? clip->getCover() : Image();
    const float s = (float) area.getHeight() * (0.40f + 0.015f * pulse);
    const Rectangle<float> box (c.x - s / 2, c.y - s / 2, s, s);
    Path round; round.addEllipse (box);
    g.saveState();
    g.reduceClipRegion (round);
    if (cover.isValid()) g.drawImage (cover, box, RectanglePlacement::centred | RectanglePlacement::fillDestination);
    else { g.setColour (Colour (0xff15171c)); g.fillEllipse (box); g.drawImage (logo, box.reduced (s * 0.18f), RectanglePlacement::centred); }
    g.restoreState();
    g.setColour (Colours::white.withAlpha (0.8f));
    g.drawEllipse (box, 3.0f);
    // nombre de la canción (con letra en pantalla va arriba, para no quedar detrás de la letra)
    if (t != nullptr)
    {
        const bool up = lyricsOnScreen.load();
        const float y1 = up ? 0.035f : 0.80f, y2 = up ? 0.115f : 0.88f;
        g.setColour (Colours::white.withAlpha (0.92f));
        g.setFont (vfont ((float) area.getHeight() * 0.06f));
        g.drawText (t->title, area.withTrimmedTop ((int) (area.getHeight() * y1)).withHeight ((int) (area.getHeight() * 0.08f)), Justification::centred, true);
        g.setColour (Colours::white.withAlpha (0.6f));
        g.setFont (vfont ((float) area.getHeight() * 0.04f, false));
        g.drawText (t->artist, area.withTrimmedTop ((int) (area.getHeight() * y2)).withHeight ((int) (area.getHeight() * 0.06f)), Justification::centred, true);
    }
}

void Mixer::renderDeck (juce::Graphics& g, int d, juce::Rectangle<int> area, double pos)
{
    Clip::Ptr clip;
    { const juce::ScopedLock sl (lock); clip = decks[(size_t) d].clip; }
    if (clip != nullptr && clip->hasVideo.load())
    {
        const double q0 = juce::Time::getMillisecondCounterHiRes();
        const auto frame = clip->frameAt (pos);
        profDecode += juce::Time::getMillisecondCounterHiRes() - q0;
        if (frame.isValid())
        {
            g.setColour (juce::Colours::black);
            g.fillRect (area);
            // fotograma ligero (640×360, solo vista previa): ampliarlo sin filtrar cuesta muy poco y en la
            // vista previa pequeña no se nota
            if (frame.getWidth() * 2 <= area.getWidth()) { g.saveState(); g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality); }
            g.drawImage (frame, area.toFloat(), juce::RectanglePlacement::centred);
            if (frame.getWidth() * 2 <= area.getWidth()) g.restoreState();
            return;
        }
    }
    renderVisualizer (g, d, area, pos);
}

void Mixer::applyEffects (juce::Image& im, int fx, float strobe)
{
    if (fx & FxPixel)
    {
        auto small = im.rescaled (W / 24, H / 24, juce::Graphics::lowResamplingQuality);
        juce::Graphics g (im);
        g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
        g.drawImage (small, im.getBounds().toFloat());
    }
    if (fx & (FxMono | FxInvert | FxMirror | FxKaleido))
    {
        juce::Image::BitmapData bd (im, juce::Image::BitmapData::readWrite);
        for (int y = 0; y < H; ++y)
        {
            auto* line = reinterpret_cast<juce::PixelARGB*> (bd.getLinePointer (y));
            if (fx & (FxMirror | FxKaleido))
                for (int x = W / 2; x < W; ++x) line[x] = line[W - 1 - x];
            if (fx & FxKaleido && y >= H / 2) std::memcpy (line, bd.getLinePointer (H - 1 - y), (size_t) W * 4);
            if (fx & (FxMono | FxInvert))
                for (int x = 0; x < W; ++x)
                {
                    auto& p = line[x];
                    int r = p.getRed(), gg = p.getGreen(), b = p.getBlue();
                    if (fx & FxMono) { const int l = (r * 77 + gg * 151 + b * 28) >> 8; r = gg = b = l; }
                    if (fx & FxInvert) { r = 255 - r; gg = 255 - gg; b = 255 - b; }
                    p.setARGB (255, (juce::uint8) r, (juce::uint8) gg, (juce::uint8) b);
                }
        }
    }
    if ((fx & FxStrobe) && strobe > 0.01f)
    {
        juce::Graphics g (im);
        g.setColour (juce::Colours::white.withAlpha (juce::jmin (0.85f, strobe)));
        g.fillAll();
    }
}

void Mixer::compose (juce::Image& target)
{
    const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
    // peso de cada plato: crossfader (de audio o propio) y si está sonando / cargado
    const float x = followAudio.load() ? engine.global().crossfader.load() : crossfader.load();
    float wA = juce::jmin (1.0f, 2.0f * (1.0f - x)), wB = juce::jmin (1.0f, 2.0f * x);
    bool loaded[2], playing[2];
    for (int d = 0; d < 2; ++d)
    {
        const juce::ScopedLock sl (lock);
        loaded[d] = decks[(size_t) d].track != nullptr;
        playing[d] = engine.state (d).playing.load();
    }
    if (! playing[0]) wA *= loaded[0] && ! playing[1] ? 1.0f : 0.0f;
    if (! playing[1]) wB *= loaded[1] && ! playing[0] ? 1.0f : 0.0f;

    juce::Graphics g (target);
    if (wA + wB < 1.0e-3f && extra->drawKaraokeBreak (g, W, H, now)) { extra->draw (g, W, H, now, 0.0); return; }
    if (wA + wB < 1.0e-3f)   // pantalla de espera
    {
        g.fillAll (juce::Colour (0xff07080b));
        if (extra->anyActive()) { extra->draw (g, W, H, now, 0.0); return; }
        Brand b; { const juce::ScopedLock sl (lock); b = brand; }
        const bool own = b.any() && (b.onScreen || b.onStream);
        // pantalla de espera: la marca propia, si hay, en grande en el centro
        if (own && b.logo.isValid())
        {
            juce::Image big;
            {
                // la caché del logo la comparten la pantalla y la vista previa de Ajustes (otro hilo): con candado
                const std::scoped_lock cl { logoCacheLock() };
                auto& cached = (*b.logoCache)[-1];   // el logo grande de la pantalla de espera (preparado una vez)
                if (! cached.isValid())
                {
                    const float f = juce::jmin (260.0f / b.logo.getWidth(), 260.0f / b.logo.getHeight(), 1.0f);
                    cached = downscale (b.logo, juce::jmax (1, juce::roundToInt (b.logo.getWidth() * f)), juce::jmax (1, juce::roundToInt (b.logo.getHeight() * f)));
                }
                big = cached;
            }
            g.drawImageAt (big, W / 2 - big.getWidth() / 2, H / 2 - 40 - big.getHeight() / 2);
        }
        else g.drawImage (logo, juce::Rectangle<float> (W / 2.0f - 130, H / 2.0f - 170, 260, 260), juce::RectanglePlacement::centred);
        g.setColour (juce::Colours::white.withAlpha (0.85f));
        g.setFont (vfont (40.0f));
        g.drawText (own && b.name.isNotEmpty() ? b.name : juce::String ("TornaDJ"), 0, H / 2 + 100, W, 54, juce::Justification::centred);
        if (own && b.tagline.isNotEmpty())
        {
            g.setColour (b.accent.withAlpha (0.9f)); g.setFont (vfont (26.0f, false));
            g.drawText (b.tagline, 0, H / 2 + 156, W, 36, juce::Justification::centred);
        }
        return;
    }
    const float t = wB / (wA + wB);   // 0 = solo A, 1 = solo B
    const int main = t < 0.5f ? 0 : 1;
    if (main != lastMain) { lastMain = main; titleStart = now; }

    {
        const juce::ScopedLock sl (lock);
        lyricsOnScreen.store (showLyrics.load() && decks[(size_t) main].lyrics != nullptr);
    }
    for (int d = 0; d < 2; ++d)
        if ((d == 0 ? t < 0.999f : t > 0.001f))
        {
            const double q0 = juce::Time::getMillisecondCounterHiRes();
            juce::Graphics gd (deckImg[d]);
            renderDeck (gd, d, deckImg[d].getBounds(), engine.state (d).position.load());
            profDeck += juce::Time::getMillisecondCounterHiRes() - q0;
        }

    const auto full = juce::Rectangle<float> (0, 0, (float) W, (float) H);
    g.fillAll (juce::Colours::black);
    switch ((Transition) transition.load())
    {
        case Transition::Cut:   g.drawImageAt (deckImg[main], 0, 0); break;
        case Transition::Wipe:
            g.drawImageAt (deckImg[0], 0, 0);
            g.saveState(); g.reduceClipRegion (0, 0, (int) (W * t), H); g.drawImageAt (deckImg[1], 0, 0); g.restoreState();
            g.setColour (juce::Colours::white.withAlpha (t > 0.01f && t < 0.99f ? 0.9f : 0.0f));
            g.fillRect (W * t - 2.0f, 0.0f, 4.0f, (float) H);
            break;
        case Transition::Slide:
            g.drawImageAt (deckImg[0], (int) (-W * t), 0);
            g.drawImageAt (deckImg[1], (int) (W * (1.0f - t)), 0);
            break;
        case Transition::Zoom:
            g.setOpacity (1.0f - t);
            g.drawImage (deckImg[0], full.withSizeKeepingCentre (W * (1 + 0.4f * t), H * (1 + 0.4f * t)));
            g.setOpacity (t);
            g.drawImage (deckImg[1], full.withSizeKeepingCentre (W * (0.6f + 0.4f * t), H * (0.6f + 0.4f * t)));
            g.setOpacity (1.0f);
            break;
        case Transition::Fade:
        case Transition::Count:
        default:
            if (t < 0.999f) g.drawImageAt (deckImg[0], 0, 0);
            if (t > 0.001f) { g.setOpacity (t); g.drawImageAt (deckImg[1], 0, 0); g.setOpacity (1.0f); }
            break;
    }

    // karaoke con fondo de color: solo la letra (salvo un karaoke CD+G, que ya es la letra)
    if (karaokeBg.load() == 1 && lyricsOnScreen.load())
    {
        Clip::Ptr mc; { const juce::ScopedLock sl (lock); mc = decks[(size_t) main].clip; }
        if (mc == nullptr || ! mc->isCdg()) g.fillAll (juce::Colour (karaokeBgColour.load()).withAlpha (1.0f));   // siempre opaco (un color mal guardado no deja ver el vídeo detrás)
    }

    // efectos (el estrobo sigue el ritmo del plato principal)
    float strobe = 0;
    {
        auto& st = engine.state (main);
        if (st.bpm.load() > 0 && st.playing.load())
        {
            const double xph = (st.position.load() - st.firstBeat.load()) / (60.0 / st.bpm.load());
            strobe = (float) std::exp (-(xph - std::floor (xph)) * 10.0);
        }
    }
    if (const int fx = effects.load(); fx != 0) applyEffects (target, fx, strobe);
    if (extra->anyActive())
    {
        const double bpm = engine.state (main).bpm.load();
        extra->draw (g, W, H, now, bpm > 0 ? 60.0 / bpm : 0.0);
    }

    // títulos automáticos (rótulo inferior durante 6 s cuando cambia la canción principal)
    TrackData::Ptr mt;
    juce::String text;
    Lyrics::Ptr ly;
    { const juce::ScopedLock sl (lock); mt = decks[(size_t) main].track; text = customText; ly = decks[(size_t) main].lyrics; }
    const double age = now - titleStart;
    const bool karaoke = showLyrics.load() && ly != nullptr;
    if (karaoke)
    {
        // posición prevista: la del motor llega cada bloque de audio; entre bloques se avanza al tempo
        // (así el barrido no va a saltos ni con el retraso del fotograma)
        auto& ms = engine.state (main);
        const double rawPos = ms.position.load();
        const double nowS = juce::Time::getMillisecondCounterHiRes() * 0.001;
        double pos = rawPos;
        {
            const juce::ScopedLock sl (lock);
            auto& slot = decks[(size_t) main];
            if (rawPos != slot.lastPos) { slot.lastPos = rawPos; slot.lastPosTime = nowS; }
            if (ms.playing.load()) pos = rawPos + juce::jmin (0.1, nowS - slot.lastPosTime) * ms.tempo.load();
            // la voz separada dice cuándo se canta dentro de cada línea
            if (auto tr = engine.getTrack (main))
            {
                const auto* st = tr->stems.load();
                const bool full = st != nullptr && st->readyFraction() > 0.999f;
                const bool autoSync = lyricsAuto.load();
                // con la IA a medio hacer, su voz tiene trozos vacíos (aún sin calcular): se analiza la separación
                // rápida de respaldo hasta que termine, y entonces se repite con la de IA
                const StemSet* src = st;
                if (st != nullptr && ! full && st->fallback != nullptr) src = st->fallback;
                if (st != nullptr && (slot.voiceLyrics != ly.get() || slot.voiceStems != st || slot.voiceFull != full || slot.voiceAuto != autoSync)
                    && src != nullptr && ! src->data[0][0].empty())
                {
                    ly->analyseVoice (src->data[0][0].data(), src->data[0][1].empty() ? nullptr : src->data[0][1].data(),
                                      (juce::int64) src->data[0][0].size(), tr->sampleRate, autoSync);
                    slot.voiceLyrics = ly.get(); slot.voiceStems = st; slot.voiceFull = full; slot.voiceAuto = autoSync;
                }
            }
        }
        // lo que se oye va por detrás del motor (latencia de salida); lo que se ve, un fotograma por delante
        const double q0 = juce::Time::getMillisecondCounterHiRes();
        renderLyrics (g, *ly, pos - audioLatency.load() + 1.0 / 30.0 + lyricsOffset.load(), deckCol[main]);
        profLyrics += juce::Time::getMillisecondCounterHiRes() - q0;
        // con vídeo de fondo: el título arriba al cambiar de canción (el visualizador ya lo lleva arriba)
        Clip::Ptr mc; { const juce::ScopedLock sl (lock); mc = decks[(size_t) main].clip; }
        if (showTitles.load() && mt != nullptr && age < 6.5 && mc != nullptr && mc->hasVideo.load())
        {
            const float a = (float) juce::jlimit (0.0, 1.0, juce::jmin (age * 3.0, (6.5 - age) * 2.0));
            auto band = juce::Rectangle<float> (W * 0.5f - 420.0f, 28.0f, 840.0f, 96.0f);
            g.setColour (juce::Colours::black.withAlpha (0.6f * a));
            g.fillRoundedRectangle (band, 12.0f);
            g.setColour (juce::Colours::white.withAlpha (a));
            g.setFont (vfont (38.0f));
            g.drawText (mt->title, band.reduced (20, 6).removeFromTop (50), juce::Justification::centred, true);
            g.setColour (juce::Colours::white.withAlpha (0.75f * a));
            g.setFont (vfont (26.0f, false));
            g.drawText (mt->artist, band.reduced (20, 6).removeFromBottom (36), juce::Justification::centred, true);
        }
    }
    if (showTitles.load() && mt != nullptr && age < 6.5 && ! karaoke)
    {
        const float a = (float) juce::jlimit (0.0, 1.0, juce::jmin (age * 3.0, (6.5 - age) * 2.0));
        auto band = juce::Rectangle<float> (60.0f, H - 190.0f, 760.0f, 110.0f);
        g.setColour (juce::Colours::black.withAlpha (0.6f * a));
        g.fillRoundedRectangle (band, 10.0f);
        g.setColour (deckCol[main].withAlpha (a));
        g.fillRect (band.removeFromLeft (8.0f));
        g.setColour (juce::Colours::white.withAlpha (a));
        g.setFont (vfont (42.0f));
        g.drawText (mt->title, band.reduced (22, 8).removeFromTop (54), juce::Justification::centredLeft, true);
        g.setColour (juce::Colours::white.withAlpha (0.75f * a));
        g.setFont (vfont (30.0f, false));
        g.drawText (mt->artist, band.reduced (22, 8).removeFromBottom (40), juce::Justification::centredLeft, true);
    }
    if (text.isNotEmpty())   // texto propio, siempre visible arriba a la derecha
    {
        g.setFont (vfont (36.0f));
        const float tw = (float) juce::GlyphArrangement::getStringWidth (vfont (36.0f), text) + 40.0f;
        auto r = juce::Rectangle<float> (W - tw - 40.0f, 36.0f, tw, 60.0f);
        g.setColour (juce::Colours::black.withAlpha (0.55f));
        g.fillRoundedRectangle (r, 8.0f);
        g.setColour (juce::Colours::white);
        g.drawText (text, r, juce::Justification::centred, true);
    }
    juce::Image ov; juce::String cap;
    { const juce::ScopedLock sl (lock); ov = overlay; cap = overlayCaption; }
    if (ov.isValid())
    {
        const float s = 190.0f;
        auto card = juce::Rectangle<float> (W - s - 50.0f, H - s - 96.0f, s + 24.0f, s + 64.0f);
        g.setColour (juce::Colours::white);
        g.fillRoundedRectangle (card, 12.0f);
        g.drawImage (ov, card.withTrimmedTop (40.0f).reduced (12.0f, 0.0f).withHeight (s), juce::RectanglePlacement::centred);
        g.setColour (juce::Colours::black);
        g.setFont (vfont (24.0f));
        g.drawText (cap, card.removeFromTop (40.0f), juce::Justification::centred, true);
    }
}
juce::Image Mixer::downscale (const juce::Image& src, int w, int h)
{
    if (! src.isValid() || w <= 0 || h <= 0) return {};
    juce::Image cur = src.convertedToFormat (juce::Image::ARGB);
    // mitades con promedio 2×2 mientras sobre más del doble; el último paso, bilineal de calidad
    while (cur.getWidth() >= w * 2 && cur.getHeight() >= h * 2)
    {
        const int nw = cur.getWidth() / 2, nh = cur.getHeight() / 2;
        juce::Image half (juce::Image::ARGB, nw, nh, false);
        const juce::Image::BitmapData s (cur, juce::Image::BitmapData::readOnly);
        juce::Image::BitmapData d (half, juce::Image::BitmapData::writeOnly);
        for (int y = 0; y < nh; ++y)
        {
            const auto* r0 = reinterpret_cast<const juce::uint32*> (s.getLinePointer (y * 2));
            const auto* r1 = reinterpret_cast<const juce::uint32*> (s.getLinePointer (y * 2 + 1));
            auto* o = reinterpret_cast<juce::uint32*> (d.getLinePointer (y));
            for (int x = 0; x < nw; ++x)
            {
                const juce::uint32 p[4] = { r0[x * 2], r0[x * 2 + 1], r1[x * 2], r1[x * 2 + 1] };
                juce::uint32 out = 0;
                for (int sh = 0; sh < 32; sh += 8)
                    out |= (((p[0] >> sh & 255) + (p[1] >> sh & 255) + (p[2] >> sh & 255) + (p[3] >> sh & 255) + 2) / 4) << sh;
                o[x] = out;
            }
        }
        cur = half;
    }
    return cur.getWidth() == w && cur.getHeight() == h ? cur : cur.rescaled (w, h, juce::Graphics::highResamplingQuality);
}

namespace
{
    // reparte un texto en dos líneas por el espacio más cercano a la mitad
    juce::StringArray twoLines (const juce::String& t)
    {
        const int mid = t.length() / 2;
        int best = -1;
        for (int i = 0; i < t.length(); ++i)
            if (t[i] == ' ' && (best < 0 || std::abs (i - mid) < std::abs (best - mid))) best = i;
        if (best < 0) return { t };
        return { t.substring (0, best).trim(), t.substring (best + 1).trim() };
    }
    struct BrandLayout { float k, logoW, logoH, textW, w, h, nameSize, tagSize; juce::StringArray tag; int fit; };
    BrandLayout layoutBrand (const Mixer::Brand& b, int W)
    {
        BrandLayout L {};
        L.k = juce::jlimit (0.6f, 1.6f, b.scale);
        const float logoS = b.logo.isValid() ? 78.0f * L.k : 0.0f;
        const float aspect = b.logo.isValid() ? (float) b.logo.getWidth() / (float) juce::jmax (1, b.logo.getHeight()) : 1.0f;
        L.logoH = logoS;
        L.logoW = b.logoRound ? logoS : logoS * juce::jlimit (0.5f, 2.6f, aspect);
        const float pad = 14.0f * L.k, gap = logoS > 0 ? 14.0f * L.k : 0.0f;
        const float maxText = juce::jmax (60.0f, W * 0.62f - pad * 2 - L.logoW - gap);
        auto widthOf = [] (const juce::String& s, float size, bool bold, float kern)
        { return (float) juce::GlyphArrangement::getStringWidth (vfont (size, bold).withExtraKerningFactor (kern), s); };
        const auto tagU = upper (b.tagline);
        L.nameSize = 30.0f * L.k; L.tagSize = 18.0f * L.k;
        L.tag = tagU.isEmpty() ? juce::StringArray() : juce::StringArray (tagU);
        auto measure = [&]
        {
            float tw = widthOf (b.name, L.nameSize, true, 0);
            for (auto& line : L.tag) tw = juce::jmax (tw, widthOf (line, L.tagSize, false, 0.12f));
            return tw;
        };
        float tw = measure();
        // 1) se reduce la letra hasta un 70 %; 2) el lema pasa a dos líneas; 3) si aún no cabe, se recorta
        if (tw > maxText) { const float f = juce::jmax (0.7f, maxText / tw); L.nameSize *= f; L.tagSize *= f; tw = measure(); }
        if (tw > maxText && L.tag.size() == 1) { L.tag = twoLines (tagU); tw = measure(); L.fit = L.tag.size() > 1 ? 1 : 2; }
        if (tw > maxText) { L.fit = 2; tw = maxText; }
        L.textW = tw;
        L.w = pad * 2 + L.logoW + gap + tw;
        const float textH = (b.name.isNotEmpty() ? L.nameSize * 1.25f : 0.0f) + (float) L.tag.size() * L.tagSize * 1.3f;
        L.h = juce::jmax (L.logoH, textH) + pad * 2 - (logoS > 0 ? 0 : 6);
        return L;
    }
}

int Mixer::brandFit (const Brand& b) { return layoutBrand (b, W).fit; }

void Mixer::drawBrand (juce::Graphics& g, Brand& b, int Wd, int Hd, float px)
{
    // tarjeta de cristal oscuro con borde fino, logo y nombre con su lema; discreta y legible.
    // Se calcula en coordenadas de 1280×720 y se dibuja a 'px' (nítida en pantallas grandes)
    const auto L = layoutBrand (b, W);
    const float m = 28.0f;
    const float vw = (float) Wd / px, vh = (float) Hd / px;
    const float x = (b.corner == 1 || b.corner == 3) ? vw - m - L.w : m;
    const float y = (b.corner >= 2) ? vh - m - L.h : m;
    const juce::Rectangle<float> card = juce::Rectangle<float> (x, y, L.w, L.h) * px;
    const float rad = juce::jmin (card.getHeight() * 0.5f, 40.0f * px);
    g.setColour (juce::Colours::black.withAlpha (0.35f));
    g.fillRoundedRectangle (card.translated (0, 3 * px), rad);   // sombra
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xe0101216), card.getX(), card.getY(), juce::Colour (0xc0181b22), card.getRight(), card.getBottom(), false));
    g.fillRoundedRectangle (card, rad);
    g.setColour (b.accent.withAlpha (0.55f));
    g.drawRoundedRectangle (card.reduced (0.5f), rad, 1.2f * px);
    const float pad = 14.0f * L.k * px;
    auto r = card.reduced (pad, pad * 0.8f);
    if (L.logoW > 0 && b.logo.isValid())
    {
        auto lb = r.removeFromLeft (L.logoW * px).withSizeKeepingCentre (L.logoW * px, L.logoH * px);
        const int tw = juce::roundToInt (lb.getWidth()), th = juce::roundToInt (lb.getHeight());
        // el logo se prepara una vez a cada tamaño exacto (no a cada fotograma)
        if (b.logoCache == nullptr) b.logoCache = std::make_shared<std::map<juce::int64, juce::Image>>();
        juce::Image sized;
        {
            const std::scoped_lock cl { logoCacheLock() };   // la usan el vídeo y la vista previa de Ajustes a la vez
            auto& cached = (*b.logoCache)[(juce::int64) tw * 100000 + th];
            if (! cached.isValid())
            {
                const float sc = juce::jmax ((float) tw / b.logo.getWidth(), (float) th / b.logo.getHeight());
                const float fit = juce::jmin ((float) tw / b.logo.getWidth(), (float) th / b.logo.getHeight());
                const float use = b.logoRound ? sc : fit;
                cached = downscale (b.logo, juce::jmax (1, juce::roundToInt (b.logo.getWidth() * use)), juce::jmax (1, juce::roundToInt (b.logo.getHeight() * use)));
            }
            sized = cached;
        }
        g.saveState();
        if (b.logoRound) { juce::Path circle; circle.addEllipse (lb); g.reduceClipRegion (circle); }
        g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
        g.drawImageAt (sized, juce::roundToInt (lb.getCentreX() - sized.getWidth() * 0.5f), juce::roundToInt (lb.getCentreY() - sized.getHeight() * 0.5f));
        g.restoreState();
        if (b.logoRound) { g.setColour (b.accent.withAlpha (0.8f)); g.drawEllipse (lb, 1.5f * px); }
        r.removeFromLeft (14.0f * L.k * px);
    }
    const float nameH = b.name.isNotEmpty() ? L.nameSize * 1.25f * px : 0.0f;
    const float tagH = (float) L.tag.size() * L.tagSize * 1.3f * px;
    auto block = r.withSizeKeepingCentre (r.getWidth(), juce::jmin (r.getHeight(), nameH + tagH));
    if (b.name.isNotEmpty())
    {
        g.setColour (juce::Colours::white);
        g.setFont (vfont (L.nameSize * px));
        g.drawFittedText (b.name, block.removeFromTop (nameH).toNearestInt(), juce::Justification::centredLeft, 1, 0.9f);
    }
    g.setColour (b.accent);
    g.setFont (vfont (L.tagSize * px, false).withExtraKerningFactor (0.12f));
    for (auto& line : L.tag)
        g.drawFittedText (line, block.removeFromTop (L.tagSize * 1.3f * px).toNearestInt(), juce::Justification::centredLeft, 1, 0.9f);
}

void Mixer::renderLyrics (juce::Graphics& g, const Lyrics& l, double pos, juce::Colour accent)
{
    // línea actual grande, coloreada letra a letra al ritmo del canto, y la siguiente debajo
    const int i = l.lineAt (pos + 0.15);
    const auto& L = l.lines;
    const int cur = i, nxt = i + 1;
    // con «solo la letra, sobre un color» la letra va en el centro y sin la franja oscura (no hay vídeo que tapar)
    const bool plain = karaokeBg.load() == 1;
    auto band = plain ? juce::Rectangle<float> (40.0f, (H - 190.0f) * 0.5f, W - 80.0f, 190.0f)
                      : juce::Rectangle<float> (40.0f, H - 230.0f, W - 80.0f, 190.0f);
    if (! plain)
    {
        g.setColour (juce::Colours::black.withAlpha (0.62f));
        g.fillRoundedRectangle (band, 14.0f);
    }
    auto top = band.reduced (30.0f, 18.0f).removeFromTop (92.0f);
    auto bottom = band.reduced (30.0f, 18.0f).removeFromBottom (56.0f);
    const auto curText = cur >= 0 ? L[(size_t) cur].text : juce::String (juce::CharPointer_UTF8 ("\xe2\x99\xaa"));
    if (curText.isNotEmpty())
    {
        const auto f = vfont (curText.length() > 38 ? 46.0f : 58.0f);
        juce::GlyphArrangement ga;
        ga.addFittedText (f, curText, top.getX(), top.getY(), top.getWidth(), top.getHeight(), juce::Justification::centred, 2, 0.8f);
        const double frac = cur >= 0 ? l.sungFraction (cur, pos) : 1.0;
        // por letras (no por ancho): con la línea partida en dos, se colorea primero la de arriba entera
        const int n = ga.getNumGlyphs();
        const double upto = Lyrics::charsForFraction (curText, frac);
        const auto hi = accent.brighter (0.4f);
        int chars = 0;
        for (int k = 0; k < n; ++k)
        {
            const auto& pg = ga.getGlyph (k);
            const double a = chars, b = chars + 1.0;
            ++chars;
            if (pg.isWhitespace()) continue;
            juce::Path p; pg.createPath (p);
            g.setColour (juce::Colours::white);
            g.fillPath (p);
            if (upto <= a) continue;
            if (upto >= b) { g.setColour (hi); g.fillPath (p); continue; }
            const auto pb = p.getBounds();
            g.saveState();
            g.reduceClipRegion (juce::Rectangle<float> (pb.getX(), pb.getY() - 4, (float) (pb.getWidth() * (upto - a)), pb.getHeight() + 8).toNearestInt());
            g.setColour (hi); g.fillPath (p);
            g.restoreState();
        }
    }
    if (nxt >= 0 && nxt < (int) L.size())
    {
        g.setColour (juce::Colours::white.withAlpha (0.55f));
        g.setFont (vfont (34.0f, false));
        g.drawFittedText (L[(size_t) nxt].text, bottom.toNearestInt(), juce::Justification::centred, 1, 0.8f);
    }
}
} // namespace torna::video
