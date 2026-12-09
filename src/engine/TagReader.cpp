#include "TagReader.h"
#include <cstring>
#include "FFmpeg.h"

namespace torna
{
namespace
{
juce::String decodeText (const uint8_t* d, size_t n)
{
    if (n < 1) return {};
    const uint8_t enc = d[0];
    ++d; --n;
    // quita terminadores (en UTF-16 de dos en dos: "ñ" en UTF-16LE es F1 00 y no debe perder su 00)
    if (enc == 1 || enc == 2) { while (n >= 2 && d[n - 1] == 0 && d[n - 2] == 0) n -= 2; }
    else while (n > 0 && d[n - 1] == 0) --n;
    if (n == 0) return {};
    switch (enc)
    {
        case 0:   // ISO-8859-1
        {
            juce::String s;
            for (size_t i = 0; i < n; ++i) s += (juce::juce_wchar) d[i];
            return s;
        }
        case 1:   // UTF-16 con BOM
        case 2:   // UTF-16BE sin BOM
        {
            bool be = enc == 2;
            size_t i = 0;
            if (enc == 1 && n >= 2) { be = (d[0] == 0xFE && d[1] == 0xFF); i = 2; }
            juce::String s;
            for (; i + 1 < n; i += 2)
            {
                const uint16_t c = be ? (uint16_t) ((d[i] << 8) | d[i + 1]) : (uint16_t) ((d[i + 1] << 8) | d[i]);
                if (c == 0) break;
                s += (juce::juce_wchar) c;
            }
            return s;
        }
        default:
            return juce::String::fromUTF8 ((const char*) d, (int) n);
    }
}

uint32_t syncsafe (const uint8_t* p) { return (uint32_t) ((p[0] & 0x7f) << 21 | (p[1] & 0x7f) << 14 | (p[2] & 0x7f) << 7 | (p[3] & 0x7f)); }
uint32_t be32 (const uint8_t* p) { return (uint32_t) (p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]); }
uint32_t le32 (const uint8_t* p) { return (uint32_t) (p[3] << 24 | p[2] << 16 | p[1] << 8 | p[0]); }

bool readId3v2 (juce::InputStream& in, TrackTags& t)
{
    uint8_t h[10];
    if (in.read (h, 10) != 10 || h[0] != 'I' || h[1] != 'D' || h[2] != '3') return false;
    const int ver = h[3];
    const uint32_t size = syncsafe (h + 6);
    if (size == 0 || size > 4 * 1024 * 1024) return false;
    juce::MemoryBlock mb;
    if (in.readIntoMemoryBlock (mb, (juce::pointer_sized_int) size) != (size_t) size) return false;
    std::vector<uint8_t> tag ((const uint8_t*) mb.getData(), (const uint8_t*) mb.getData() + size);

    if ((h[5] & 0x80) && ver < 4)   // des-sincronización de todo el tag
    {
        std::vector<uint8_t> u; u.reserve (tag.size());
        for (size_t i = 0; i < tag.size(); ++i)
        {
            u.push_back (tag[i]);
            if (tag[i] == 0xFF && i + 1 < tag.size() && tag[i + 1] == 0x00) ++i;
        }
        tag.swap (u);
    }
    size_t p = 0;
    if (h[5] & 0x40)   // cabecera extendida
    {
        if (tag.size() < 4) return false;
        p = ver >= 4 ? syncsafe (tag.data()) : be32 (tag.data()) + 4;
    }
    const size_t idLen = ver == 2 ? 3 : 4, hdrLen = ver == 2 ? 6 : 10;
    while (p + hdrLen < tag.size())
    {
        const uint8_t* f = tag.data() + p;
        if (f[0] == 0) break;
        const std::string id ((const char*) f, idLen);
        uint32_t fs = ver == 2 ? (uint32_t) (f[3] << 16 | f[4] << 8 | f[5]) : (ver >= 4 ? syncsafe (f + 4) : be32 (f + 4));
        p += hdrLen;
        if (fs == 0 || p + fs > tag.size()) break;
        if (id == "TIT2" || id == "TT2") t.title = decodeText (tag.data() + p, fs).trim();
        else if (id == "TPE1" || id == "TP1") t.artist = decodeText (tag.data() + p, fs).trim();
        else if (id == "TALB" || id == "TAL") t.album = decodeText (tag.data() + p, fs).trim();
        else if (id == "TCON" || id == "TCO")
        {
            auto g = decodeText (tag.data() + p, fs).trim();
            if (g.startsWithChar ('(') && g.contains (")")) g = g.fromFirstOccurrenceOf (")", false, false).trim();   // "(17)Rock"
            t.genre = g;
        }
        else if (id == "TYER" || id == "TDRC" || id == "TYE") t.year = decodeText (tag.data() + p, fs).trim().substring (0, 4);
        p += fs;
    }
    return t.title.isNotEmpty() || t.artist.isNotEmpty();
}

bool readId3v1 (juce::FileInputStream& in, TrackTags& t)
{
    if (in.getTotalLength() < 128) return false;
    in.setPosition (in.getTotalLength() - 128);
    char b[128];
    if (in.read (b, 128) != 128 || b[0] != 'T' || b[1] != 'A' || b[2] != 'G') return false;
    auto field = [&] (int o, int n) { juce::String s; for (int i = 0; i < n && b[o + i]; ++i) s += (juce::juce_wchar) (uint8_t) b[o + i]; return s.trim(); };
    t.title = field (3, 30); t.artist = field (33, 30);
    return t.title.isNotEmpty();
}

void parseVorbisComments (const uint8_t* d, size_t n, TrackTags& t)
{
    if (n < 8) return;
    size_t p = 4 + le32 (d);
    if (p + 4 > n) return;
    const uint32_t count = le32 (d + p); p += 4;
    for (uint32_t i = 0; i < count && p + 4 <= n; ++i)
    {
        const uint32_t len = le32 (d + p); p += 4;
        if (p + len > n) break;
        const auto s = juce::String::fromUTF8 ((const char*) d + p, (int) len);
        p += len;
        const auto key = s.upToFirstOccurrenceOf ("=", false, false).toUpperCase();
        const auto val = s.fromFirstOccurrenceOf ("=", false, false).trim();
        if (key == "TITLE" && t.title.isEmpty()) t.title = val;
        else if (key == "ARTIST" && t.artist.isEmpty()) t.artist = val;
        else if (key == "ALBUM" && t.album.isEmpty()) t.album = val;
        else if (key == "GENRE" && t.genre.isEmpty()) t.genre = val;
        else if ((key == "DATE" || key == "YEAR") && t.year.isEmpty()) t.year = val.substring (0, 4);
        else if ((key == "COMMENT" || key == "DESCRIPTION") && t.comment.isEmpty()) t.comment = val;
    }
}

bool readFlac (juce::InputStream& in, TrackTags& t)
{
    uint8_t m[4];
    if (in.read (m, 4) != 4 || memcmp (m, "fLaC", 4) != 0) return false;
    for (int guard = 0; guard < 64; ++guard)
    {
        uint8_t h[4];
        if (in.read (h, 4) != 4) return false;
        const bool last = h[0] & 0x80;
        const int type = h[0] & 0x7f;
        const uint32_t len = (uint32_t) (h[1] << 16 | h[2] << 8 | h[3]);
        if (type == 4 && len < 1024 * 1024)
        {
            juce::MemoryBlock mb;
            in.readIntoMemoryBlock (mb, (juce::pointer_sized_int) len);
            parseVorbisComments ((const uint8_t*) mb.getData(), mb.getSize(), t);
            return t.title.isNotEmpty();
        }
        in.skipNextBytes (len);
        if (last) break;
    }
    return false;
}

bool readOgg (juce::InputStream& in, TrackTags& t)
{
    juce::MemoryBlock mb;
    in.readIntoMemoryBlock (mb, 256 * 1024);
    const auto* d = (const uint8_t*) mb.getData();
    const size_t n = mb.getSize();
    for (size_t i = 0; i + 8 < n; ++i)
    {
        if (d[i] == 3 && memcmp (d + i + 1, "vorbis", 6) == 0) { parseVorbisComments (d + i + 7, n - i - 7, t); break; }
        if (memcmp (d + i, "OpusTags", 8) == 0)                { parseVorbisComments (d + i + 8, n - i - 8, t); break; }
    }
    return t.title.isNotEmpty();
}
} // namespace

TrackTags readTags (const juce::File& file)
{
    TrackTags t;
    const auto ext = file.getFileExtension().toLowerCase();
    if (juce::FileInputStream in (file); in.openedOk())
    {
        if (ext == ".mp3") { if (! readId3v2 (in, t)) { TrackTags v1; if (readId3v1 (in, v1)) t = v1; } }
        else if (ext == ".flac") readFlac (in, t);
        else if (ext == ".ogg" || ext == ".oga" || ext == ".opus") readOgg (in, t);
        else if (ext == ".wav" || ext == ".aif" || ext == ".aiff") readId3v2 (in, t);
        else if (ffmpeg::available())
        {
            ffmpeg::ProbeInfo info;
            if (ffmpeg::probe (file, info))
            {
                t.title = info.title; t.artist = info.artist; t.album = info.album;
                t.genre = info.genre; t.year = info.year.substring (0, 4); t.comment = info.comment;
            }
        }
    }
    if (t.title.isEmpty())
    {
        const auto base = file.getFileNameWithoutExtension().replaceCharacter ('_', ' ');
        if (base.contains (" - "))
        {
            if (t.artist.isEmpty()) t.artist = base.upToFirstOccurrenceOf (" - ", false, false).trim();
            t.title = base.fromFirstOccurrenceOf (" - ", false, false).trim();
        }
        else t.title = base;
    }
    return t;
}

#if JUCE_LINUX || JUCE_BSD
 static const char* kExtensions = "mp3;wav;flac;ogg;oga;aif;aiff";
#else   // Windows y macOS añaden los decodificadores del sistema (AAC/M4A, WMA)
 static const char* kExtensions = "mp3;wav;flac;ogg;oga;aif;aiff;m4a;aac;wma";
#endif

bool isSupportedAudioFile (const juce::File& f)
{
    if (f.hasFileExtension (kExtensions)) return true;
    static const bool ff = ffmpeg::available();
    return ff && f.hasFileExtension (ffmpeg::extraExtensions());
}

juce::String supportedWildcard()
{
    juce::String all (kExtensions);
    if (ffmpeg::available()) all << ";" << ffmpeg::extraExtensions();
    return "*." + all.replace (";", ";*.");
}
} // namespace torna
