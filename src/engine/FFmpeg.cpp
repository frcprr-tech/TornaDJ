#include "FFmpeg.h"
#include <cstring>
#include <map>

namespace torna::ffmpeg
{
static juce::CriticalSection cacheLock;
static std::map<juce::String, juce::File> cache;

void rescan() { const juce::ScopedLock sl (cacheLock); cache.clear(); }

juce::File tool (const juce::String& name)
{
    const juce::ScopedLock sl (cacheLock);
    if (auto it = cache.find (name); it != cache.end()) return it->second;

    // primero junto al propio ejecutable (AppImage o versión portable con su propio FFmpeg), luego el PATH
    juce::StringArray dirs { juce::File::getSpecialLocation (juce::File::currentExecutableFile).getParentDirectory().getFullPathName() };
    dirs.addArray (juce::StringArray::fromTokens (juce::SystemStats::getEnvironmentVariable ("PATH", {}),
                                                  (juce::File::getSeparatorChar() == '\\' ? ";" : ":"), ""));
    dirs.addArray ({ "/usr/bin", "/usr/local/bin", "/opt/homebrew/bin", "/snap/bin", "C:\\ffmpeg\\bin" });
    juce::File found;
    for (const auto& d : dirs)
    {
        if (d.isEmpty()) continue;
        for (const auto& n : { name, name + ".exe" })
            if (auto f = juce::File (d).getChildFile (n); f.existsAsFile()) { found = f; break; }
        if (found.existsAsFile()) break;
    }
    cache[name] = found;
    return found;
}

bool available() { return tool ("ffmpeg").existsAsFile() && tool ("ffprobe").existsAsFile(); }

const char* extraExtensions()
{
    return "m4a;aac;alac;mp4;m4v;opus;wma;ape;wv;mka;mkv;webm;ac3;eac3;dts;mpc;tta;caf;w64;amr;mov;avi;flv;3gp";
}

bool probe (const juce::File& f, ProbeInfo& info)
{
    const auto exe = tool ("ffprobe");
    if (! exe.existsAsFile()) return false;
    juce::ChildProcess p;
    if (! p.start (juce::StringArray { exe.getFullPathName(), "-v", "error", "-select_streams", "a:0",
                                       "-show_entries", "stream=sample_rate:format=duration:format_tags=title,artist,album,genre,date,comment:stream_tags=title,artist,album,genre,date,comment",
                                       "-of", "json", f.getFullPathName() }))
        return false;
    const auto text = p.readAllProcessOutput();
    p.waitForProcessToFinish (2000);   // recoger el proceso (si no, queda «zombi»)
    const auto json = juce::JSON::parse (text);
    if (! json.isObject()) return false;
    if (const auto* streams = json["streams"].getArray(); streams != nullptr && ! streams->isEmpty())
        info.sampleRate = (*streams)[0]["sample_rate"].toString().getDoubleValue();
    info.duration = json["format"]["duration"].toString().getDoubleValue();
    const juce::var tags = json["format"]["tags"];
    auto tag = [&tags] (const char* k)
    {
        for (const auto& key : { juce::String (k), juce::String (k).toUpperCase() })
            if (tags.hasProperty (key)) return tags[juce::Identifier (key)].toString();
        return juce::String();
    };
    info.title = tag ("title").trim();
    info.artist = tag ("artist").trim();
    info.album = tag ("album").trim();
    info.genre = tag ("genre").trim();
    info.year = tag ("date").trim();
    info.comment = tag ("comment").trim();
    return info.sampleRate > 0;
}

bool supportsEmbeddedCover (const juce::File& f) { return f.hasFileExtension ("mp3;flac;m4a;mp4;aac;alac"); }

bool writeTags (const juce::File& f, const juce::StringPairArray& tags, juce::String& error, const juce::File& coverJpeg, bool removeCover)
{
    const auto exe = tool ("ffmpeg");
    if (! exe.existsAsFile()) { error = "Falta FFmpeg"; return false; }
    const bool newCover = coverJpeg.existsAsFile();
    if ((newCover || removeCover) && ! supportsEmbeddedCover (f))
    {
        // OGG, WAV, AIFF…: la carátula va en un archivo al lado con el mismo nombre
        const auto side = f.withFileExtension ("jpg");
        if (removeCover) side.deleteFile();
        else if (! coverJpeg.copyFileTo (side)) { error = juce::String::fromUTF8 ("No se pudo guardar la carátula junto a la canción"); return false; }
        if (tags.size() == 0) return true;
        return writeTags (f, tags, error);
    }
    const auto tmp = f.getSiblingFile (".tornadj-etiquetas-" + juce::String::toHexString (juce::Random::getSystemRandom().nextInt()) + f.getFileExtension());
    juce::StringArray args { exe.getFullPathName(), "-nostdin", "-v", "error", "-y", "-i", f.getFullPathName() };
    if (newCover)
    {
        args.addArray ({ "-i", coverJpeg.getFullPathName(), "-map", "0:a", "-map", "1:0", "-c", "copy", "-map_metadata", "0",
                         "-disposition:v:0", "attached_pic", "-metadata:s:v", "title=Album cover", "-metadata:s:v", "comment=Cover (front)" });
    }
    else if (removeCover) args.addArray ({ "-map", "0:a", "-c", "copy", "-map_metadata", "0" });
    else args.addArray ({ "-map", "0", "-c", "copy", "-map_metadata", "0" });
    for (const auto& k : tags.getAllKeys()) args.addArray ({ "-metadata", k + "=" + tags[k] });
    if (f.hasFileExtension ("mp3")) args.addArray ({ "-id3v2_version", "3", "-write_id3v1", "1" });
    args.add (tmp.getFullPathName());
    juce::ChildProcess p;
    if (! p.start (args, juce::ChildProcess::wantStdErr | juce::ChildProcess::wantStdOut)) { error = "No se pudo ejecutar FFmpeg"; return false; }
    const auto out = p.readAllProcessOutput();
    p.waitForProcessToFinish (120000);
    if (p.getExitCode() != 0 || ! tmp.existsAsFile() || tmp.getSize() < 1024)
    {
        tmp.deleteFile();
        error = out.trim().isNotEmpty() ? out.trim().getLastCharacters (200) : juce::String ("FFmpeg no pudo escribir el archivo");
        return false;
    }
    // sustitución segura: el original solo se reemplaza cuando la copia nueva está completa
    if (! tmp.moveFileTo (f)) { tmp.deleteFile(); error = juce::String::fromUTF8 ("No se pudo reemplazar el archivo (¿permisos?)"); return false; }
    return true;
}

bool decode (const juce::File& f, juce::AudioBuffer<float>& out, double& sampleRate, juce::String& error,
             const std::atomic<bool>* cancel, double knownRate)
{
    ProbeInfo info;
    if (knownRate > 0) { info.sampleRate = knownRate; info.duration = 360.0; }   // la duración real se ve al decodificar
    else if (! probe (f, info)) { error = "FFmpeg no reconoce audio en este archivo"; return false; }
    sampleRate = juce::jlimit (8000.0, 192000.0, info.sampleRate);
    if (info.duration > 45 * 60) { error = juce::String::fromUTF8 ("La canción dura más de 45 minutos"); return false; }

    juce::ChildProcess p;
    if (! p.start (juce::StringArray { tool ("ffmpeg").getFullPathName(), "-nostdin", "-v", "error", "-i", f.getFullPathName(),
                                       "-vn", "-f", "f32le", "-acodec", "pcm_f32le", "-ac", "2",
                                       "-ar", juce::String ((int) sampleRate), "-" },
                   juce::ChildProcess::wantStdOut))
    { error = "No se pudo ejecutar FFmpeg"; return false; }

    std::vector<float> data;
    data.reserve ((size_t) ((info.duration + 2.0) * sampleRate * 2.0));
    std::vector<char> buf (1 << 16);
    std::vector<char> carry;
    for (;;)
    {
        if (cancel != nullptr && cancel->load()) { p.kill(); error = "Cancelado"; return false; }
        const int got = p.readProcessOutput (buf.data(), (int) buf.size());
        if (got <= 0) { if (! p.isRunning()) break; juce::Thread::sleep (1); continue; }
        carry.insert (carry.end(), buf.begin(), buf.begin() + got);
        const size_t whole = carry.size() / sizeof (float) * sizeof (float);
        const size_t start = data.size();
        data.resize (start + whole / sizeof (float));
        std::memcpy (data.data() + start, carry.data(), whole);
        carry.erase (carry.begin(), carry.begin() + (long) whole);
        if (data.size() > (size_t) (sampleRate * 2 * 60 * 46)) { p.kill(); error = "Archivo demasiado largo"; return false; }
    }
    const int frames = (int) (data.size() / 2);
    if (frames < 16) { error = "FFmpeg no pudo decodificar el archivo"; return false; }
    out.setSize (2, frames, false, false, false);
    float* l = out.getWritePointer (0);
    float* r = out.getWritePointer (1);
    for (int i = 0; i < frames; ++i) { l[i] = data[(size_t) (2 * i)]; r[i] = data[(size_t) (2 * i + 1)]; }
    return true;
}
} // namespace torna::ffmpeg
