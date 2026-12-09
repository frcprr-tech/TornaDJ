// TornaDJ — decodificar con las librerías de FFmpeg dentro de TornaDJ
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Las librerías se cargan en tiempo de ejecución (como un complemento): si faltan o no son de la versión
// con la que se compiló TornaDJ, no pasa nada, se sigue usando ffmpeg.exe. Solo se compila donde hay
// cabeceras de FFmpeg (TORNADJ_FFMPEG_HEADERS); en los demás casos available() siempre es falso.
#include "FFmpegLib.h"
#include <memory>
#include <mutex>
#include <vector>

#if TORNADJ_FFMPEG_HEADERS
extern "C"
{
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/avutil.h>
#include <libavutil/channel_layout.h>
#include <libswresample/swresample.h>
}
#endif

namespace torna::ffmpeglib
{
namespace
{
juce::File& libraryFolder()
{
    static juce::File folder = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getParentDirectory();
    return folder;
}
} // namespace

void resetApi();
void setLibraryFolder (const juce::File& folder) { libraryFolder() = folder; resetApi(); }

#if TORNADJ_FFMPEG_HEADERS
namespace
{
#define TORNADJ_FN(name) decltype (&::name) name = nullptr;
struct Api
{
    juce::DynamicLibrary util, codec, format, resample;
    TORNADJ_FN (avformat_open_input) TORNADJ_FN (avformat_find_stream_info) TORNADJ_FN (av_find_best_stream)
    TORNADJ_FN (avformat_close_input) TORNADJ_FN (av_read_frame)
    TORNADJ_FN (avcodec_alloc_context3) TORNADJ_FN (avcodec_parameters_to_context) TORNADJ_FN (avcodec_open2)
    TORNADJ_FN (avcodec_free_context) TORNADJ_FN (avcodec_send_packet) TORNADJ_FN (avcodec_receive_frame)
    TORNADJ_FN (av_packet_alloc) TORNADJ_FN (av_packet_free) TORNADJ_FN (av_packet_unref)
    TORNADJ_FN (av_frame_alloc) TORNADJ_FN (av_frame_free) TORNADJ_FN (av_log_set_level)
    TORNADJ_FN (av_channel_layout_default) TORNADJ_FN (av_channel_layout_uninit)
    TORNADJ_FN (swr_alloc_set_opts2) TORNADJ_FN (swr_init) TORNADJ_FN (swr_convert) TORNADJ_FN (swr_free)
    TORNADJ_FN (avutil_version) TORNADJ_FN (avcodec_version) TORNADJ_FN (avformat_version) TORNADJ_FN (swresample_version)
    bool ok = false;
};
#undef TORNADJ_FN

juce::String libName (const char* base, int major)
{
   #if JUCE_WINDOWS
    return juce::String (base) + "-" + juce::String (major) + ".dll";
   #elif JUCE_MAC
    return "lib" + juce::String (base) + "." + juce::String (major) + ".dylib";
   #else
    return "lib" + juce::String (base) + ".so." + juce::String (major);
   #endif
}

bool openLib (juce::DynamicLibrary& lib, const char* base, int major)
{
    const auto local = libraryFolder().getChildFile (libName (base, major));
    if (local.existsAsFile() && lib.open (local.getFullPathName())) return true;
    return false;   // solo las que vienen con TornaDJ: las del sistema pueden ser de otra versión
}

std::mutex& apiLock() { static std::mutex m; return m; }
std::unique_ptr<Api>& apiSlot() { static std::unique_ptr<Api> a; return a; }

Api& api()
{
    const std::lock_guard<std::mutex> g (apiLock());
    auto& slot = apiSlot();
    if (slot != nullptr) return *slot;
    slot = std::make_unique<Api>();
    {
        auto& x = *slot;
        if (! openLib (x.util, "avutil", LIBAVUTIL_VERSION_MAJOR) || ! openLib (x.resample, "swresample", LIBSWRESAMPLE_VERSION_MAJOR)
            || ! openLib (x.codec, "avcodec", LIBAVCODEC_VERSION_MAJOR) || ! openLib (x.format, "avformat", LIBAVFORMAT_VERSION_MAJOR))
            return x;
        bool all = true;
        auto get = [&all] (juce::DynamicLibrary& lib, auto& fn, const char* name)
        {
            fn = reinterpret_cast<std::remove_reference_t<decltype (fn)>> (lib.getFunction (name));
            all = all && fn != nullptr;
        };
       #define G(lib, name) get (x.lib, x.name, #name);
        G (format, avformat_open_input) G (format, avformat_find_stream_info) G (format, av_find_best_stream)
        G (format, avformat_close_input) G (format, av_read_frame) G (format, avformat_version)
        G (codec, avcodec_alloc_context3) G (codec, avcodec_parameters_to_context) G (codec, avcodec_open2)
        G (codec, avcodec_free_context) G (codec, avcodec_send_packet) G (codec, avcodec_receive_frame)
        G (codec, av_packet_alloc) G (codec, av_packet_free) G (codec, av_packet_unref) G (codec, avcodec_version)
        G (util, av_frame_alloc) G (util, av_frame_free) G (util, av_log_set_level) G (util, avutil_version)
        G (util, av_channel_layout_default) G (util, av_channel_layout_uninit)
        G (resample, swr_alloc_set_opts2) G (resample, swr_init) G (resample, swr_convert) G (resample, swr_free)
        G (resample, swresample_version)
       #undef G
        // misma versión mayor que las cabeceras con las que se compiló (si no, las estructuras no coinciden)
        all = all && (int) (x.avutil_version() >> 16) == LIBAVUTIL_VERSION_MAJOR
                  && (int) (x.avcodec_version() >> 16) == LIBAVCODEC_VERSION_MAJOR
                  && (int) (x.avformat_version() >> 16) == LIBAVFORMAT_VERSION_MAJOR
                  && (int) (x.swresample_version() >> 16) == LIBSWRESAMPLE_VERSION_MAJOR;
        if (all) x.av_log_set_level (AV_LOG_QUIET);
        x.ok = all;
    }
    return *slot;
}
} // namespace

void resetApi()
{
    const std::lock_guard<std::mutex> g (apiLock());
    apiSlot().reset();   // solo en pruebas, antes de decodificar nada
}

bool available() { return api().ok; }

bool decode (const juce::File& f, juce::AudioBuffer<float>& out, double& sampleRate, juce::String& error,
             const std::atomic<bool>* cancel)
{
    auto& A = api();
    if (! A.ok) { error = "Las librerías de FFmpeg no están disponibles"; return false; }

    AVFormatContext* fmt = nullptr;
    AVCodecContext* dec = nullptr;
    SwrContext* swr = nullptr;
    AVPacket* pkt = nullptr;
    AVFrame* frame = nullptr;
    const juce::ScopeGuard cleanup { [&]
    {
        if (frame != nullptr) A.av_frame_free (&frame);
        if (pkt != nullptr) A.av_packet_free (&pkt);
        if (swr != nullptr) A.swr_free (&swr);
        if (dec != nullptr) A.avcodec_free_context (&dec);
        if (fmt != nullptr) A.avformat_close_input (&fmt);
    } };

    if (A.avformat_open_input (&fmt, f.getFullPathName().toRawUTF8(), nullptr, nullptr) < 0)
    { error = "FFmpeg no pudo abrir el archivo"; return false; }
    if (A.avformat_find_stream_info (fmt, nullptr) < 0) { error = "FFmpeg no reconoce audio en este archivo"; return false; }
    const AVCodec* codec = nullptr;
    const int si = A.av_find_best_stream (fmt, AVMEDIA_TYPE_AUDIO, -1, -1, &codec, 0);
    if (si < 0 || codec == nullptr) { error = "FFmpeg no reconoce audio en este archivo"; return false; }
    dec = A.avcodec_alloc_context3 (codec);
    if (dec == nullptr || A.avcodec_parameters_to_context (dec, fmt->streams[si]->codecpar) < 0
        || A.avcodec_open2 (dec, codec, nullptr) < 0)
    { error = "FFmpeg no pudo decodificar el archivo"; return false; }
    const int rate = dec->sample_rate;
    if (rate < 8000 || rate > 192000) { error = "Frecuencia no válida"; return false; }

    AVChannelLayout stereo;
    A.av_channel_layout_default (&stereo, 2);
    AVChannelLayout inLayout = dec->ch_layout;
    AVChannelLayout fallback;
    if (inLayout.order == AV_CHANNEL_ORDER_UNSPEC || inLayout.nb_channels <= 0)
    {
        A.av_channel_layout_default (&fallback, juce::jmax (1, dec->ch_layout.nb_channels));
        inLayout = fallback;
    }
    if (A.swr_alloc_set_opts2 (&swr, &stereo, AV_SAMPLE_FMT_FLTP, rate, &inLayout, dec->sample_fmt, rate, 0, nullptr) < 0
        || A.swr_init (swr) < 0)
    { error = "FFmpeg no pudo preparar el audio"; return false; }

    pkt = A.av_packet_alloc();
    frame = A.av_frame_alloc();
    if (pkt == nullptr || frame == nullptr) { error = "Sin memoria"; return false; }

    std::vector<float> l, r;
    const double dur = fmt->duration > 0 ? (double) fmt->duration / AV_TIME_BASE : 300.0;
    if (dur > 45 * 60) { error = juce::String::fromUTF8 ("La canción dura más de 45 minutos"); return false; }
    l.reserve ((size_t) ((dur + 2.0) * rate)); r.reserve (l.capacity());
    const size_t limit = (size_t) rate * 60 * 46;
    std::vector<float> tl, tr;

    auto drain = [&]() -> bool
    {
        for (;;)
        {
            const int got = A.avcodec_receive_frame (dec, frame);
            if (got == AVERROR (EAGAIN) || got == AVERROR_EOF) return true;
            if (got < 0) return true;   // un trozo dañado: se sigue con el resto, como ffmpeg.exe
            const int cap = frame->nb_samples + 256;
            tl.resize ((size_t) cap); tr.resize ((size_t) cap);
            uint8_t* outs[2] = { reinterpret_cast<uint8_t*> (tl.data()), reinterpret_cast<uint8_t*> (tr.data()) };
            const int n = A.swr_convert (swr, outs, cap, (const uint8_t**) frame->extended_data, frame->nb_samples);
            if (n > 0) { l.insert (l.end(), tl.begin(), tl.begin() + n); r.insert (r.end(), tr.begin(), tr.begin() + n); }
            if (l.size() > limit) { error = "Archivo demasiado largo"; return false; }
        }
    };

    while (A.av_read_frame (fmt, pkt) >= 0)
    {
        if (cancel != nullptr && cancel->load()) { A.av_packet_unref (pkt); error = "Cancelado"; return false; }
        if (pkt->stream_index == si)
        {
            A.avcodec_send_packet (dec, pkt);
            if (! drain()) { A.av_packet_unref (pkt); return false; }
        }
        A.av_packet_unref (pkt);
    }
    A.avcodec_send_packet (dec, nullptr);   // vaciar el decodificador
    if (! drain()) return false;
    // lo que quede dentro del conversor
    for (;;)
    {
        tl.resize (4096); tr.resize (4096);
        uint8_t* outs[2] = { reinterpret_cast<uint8_t*> (tl.data()), reinterpret_cast<uint8_t*> (tr.data()) };
        const int n = A.swr_convert (swr, outs, 4096, nullptr, 0);
        if (n <= 0) break;
        l.insert (l.end(), tl.begin(), tl.begin() + n); r.insert (r.end(), tr.begin(), tr.begin() + n);
    }
    A.av_channel_layout_uninit (&stereo);
    if (l.size() < 16) { error = "FFmpeg no pudo decodificar el archivo"; return false; }
    out.setSize (2, (int) l.size(), false, false, false);
    std::memcpy (out.getWritePointer (0), l.data(), l.size() * sizeof (float));
    std::memcpy (out.getWritePointer (1), r.data(), r.size() * sizeof (float));
    sampleRate = rate;
    return true;
}

#else
void resetApi() {}
bool available() { return false; }
bool decode (const juce::File&, juce::AudioBuffer<float>&, double&, juce::String& error, const std::atomic<bool>*)
{
    error = "Las librerías de FFmpeg no están disponibles";
    return false;
}
#endif
} // namespace torna::ffmpeglib
