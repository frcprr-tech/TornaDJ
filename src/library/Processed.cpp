// TornaDJ — guardar canciones procesadas (ver Processed.h)
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Processed.h"
#include "engine/Analyzer.h"
#include "engine/FFmpeg.h"

namespace torna::processed
{
namespace { juce::String U (const char* s) { return juce::String::fromUTF8 (s); } }

const std::vector<Target>& targets()
{
    static const std::vector<Target> v = {
        { "Casa y audífonos (−14 LUFS, como Spotify y YouTube)", -14.0f, -1.0f, true },
        { "Carro (−12 LUFS: un poco más fuerte, se oye sobre el motor)", -12.0f, -1.0f, true },
        { "Fiestas, bares y eventos (−11 LUFS, picos controlados)", -11.0f, -1.0f, true },
        { "Radio y televisión (EBU R128: −23 LUFS)", -23.0f, -1.0f, true },
        { "Podcast y locución (−16 LUFS)", -16.0f, -1.0f, true },
        { "Sin cambiar el volumen (solo la ecualización)", 0.0f, -0.3f, false } };
    return v;
}

juce::String extensionFor (const juce::File& source, Format f)
{
    switch (f)
    {
        case Format::Flac: return ".flac";
        case Format::Mp3:  return ".mp3";
        case Format::Wav:  return ".wav";
        default: break;
    }
    auto ext = source.getFileExtension().toLowerCase();
    // los formatos que no se pueden escribir bien (vídeo, WMA, APE…) pasan a FLAC
    if (! juce::String (".mp3.flac.wav.ogg.m4a.aiff.aif.opus").contains (ext) || ext.isEmpty()) ext = ".flac";
    return ext;
}

juce::File destinationFor (const juce::File& source, const Options& o)
{
    juce::File dir = o.folder;
    if (o.keepFolders && o.commonRoot.isDirectory() && source.isAChildOf (o.commonRoot))
        dir = o.folder.getChildFile (source.getParentDirectory().getRelativePathFrom (o.commonRoot));
    auto dest = dir.getChildFile (source.getFileNameWithoutExtension() + extensionFor (source, o.format));
    if (dest == source || dest.getFullPathName().equalsIgnoreCase (source.getFullPathName()))
        dest = dir.getChildFile (source.getFileNameWithoutExtension() + U (" (procesada)") + extensionFor (source, o.format));
    return dest;
}

bool write (const juce::AudioBuffer<float>& audio, double sr, const juce::File& source, const juce::File& dest, juce::String& error)
{
    dest.getParentDirectory().createDirectory();
    const auto ext = dest.getFileExtension().toLowerCase();
    const auto tmp = dest.getSiblingFile (".tornadj-" + juce::String (juce::Random::getSystemRandom().nextInt (1 << 30)) + ".wav");
    {
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::FileOutputStream> os (tmp.createOutputStream());
        if (os == nullptr) { error = U ("no se puede escribir en la carpeta de destino"); return false; }
        std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (os.get(), sr, (unsigned) audio.getNumChannels(), 24, {}, 0));
        if (w == nullptr) { error = U ("no se pudo crear el archivo"); return false; }
        os.release();
        w->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples());
    }
    const auto ff = ffmpeg::tool ("ffmpeg");
    if (ff.existsAsFile())
    {
        juce::StringArray a { ff.getFullPathName(), "-hide_banner", "-loglevel", "error", "-y", "-i", tmp.getFullPathName() };
        const bool tagsFrom = source.existsAsFile();
        if (tagsFrom) a.addArray ({ "-i", source.getFullPathName(), "-map", "0:a", "-map_metadata", "1" });
        const bool cover = tagsFrom && (ext == ".mp3" || ext == ".flac" || ext == ".m4a");
        if (cover) a.addArray ({ "-map", "1:v?", "-c:v", "copy", "-disposition:v", "attached_pic" });
        if (ext == ".mp3") a.addArray ({ "-c:a", "libmp3lame", "-b:a", "320k", "-id3v2_version", "3" });
        else if (ext == ".flac") a.addArray ({ "-c:a", "flac", "-sample_fmt", "s32" });
        else if (ext == ".ogg") a.addArray ({ "-c:a", "libvorbis", "-q:a", "8" });
        else if (ext == ".opus") a.addArray ({ "-c:a", "libopus", "-b:a", "192k" });
        else if (ext == ".m4a") a.addArray ({ "-c:a", "aac", "-b:a", "320k" });
        else if (ext == ".aiff" || ext == ".aif") a.addArray ({ "-c:a", "pcm_s24be" });
        else a.addArray ({ "-c:a", "pcm_s24le" });
        a.add (dest.getFullPathName());
        juce::ChildProcess p;
        bool ok = p.start (a, juce::ChildProcess::wantStdErr) && p.waitForProcessToFinish (600000) && p.getExitCode() == 0;
        if (! ok)
        {
            error = p.readAllProcessOutput().trim().fromLastOccurrenceOf ("\n", false, false);
            if (error.isEmpty()) error = U ("FFmpeg no pudo guardar el archivo");
            dest.deleteFile();
        }
        tmp.deleteFile();
        return ok && dest.existsAsFile();
    }
    // sin FFmpeg: WAV tal cual, o FLAC con el codificador interno (sin etiquetas)
    if (ext == ".wav") { dest.deleteFile(); return tmp.moveFileTo (dest); }
    if (ext == ".flac")
    {
        juce::FlacAudioFormat flac;
        std::unique_ptr<juce::FileOutputStream> os (dest.createOutputStream());
        if (os == nullptr) { tmp.deleteFile(); error = U ("no se puede escribir en la carpeta de destino"); return false; }
        std::unique_ptr<juce::AudioFormatWriter> w (flac.createWriterFor (os.get(), sr, (unsigned) audio.getNumChannels(), 24, {}, 0));
        if (w == nullptr) { tmp.deleteFile(); error = U ("no se pudo crear el FLAC"); return false; }
        os.release();
        w->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples());
        tmp.deleteFile();
        return true;
    }
    tmp.deleteFile();
    error = U ("para guardar en ") + ext.substring (1).toUpperCase() + U (" hace falta FFmpeg (Ajustes › Componentes)");
    return false;
}

Result processFile (const juce::File& source, const juce::File& dest, const tone::Bands& corr, const Options& o, const std::atomic<bool>* cancel)
{
    Result r;
    if (dest.existsAsFile()) { r.skipped = true; r.ok = true; return r; }   // ya estaba (un lote interrumpido se reanuda)
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    juce::AudioBuffer<float> audio;
    double sr = 0;
    if (! analyzer::decodeFile (formats, source, audio, sr, r.error, cancel)) { if (r.error.isEmpty()) r.error = U ("no se pudo leer"); return r; }
    if (cancel != nullptr && cancel->load()) { r.error = U ("cancelado"); return r; }
    const auto& t = targets()[(size_t) juce::jlimit (0, (int) targets().size() - 1, o.target)];
    auto ld = analyzer::measureLoudness (audio, sr);
    r.lufsBefore = ld.lufs;
    if (o.applyCurve)
    {
        tone::GraphicEq eq;
        eq.prepare (sr);
        eq.setTarget (corr);
        eq.processBuffer (audio);
    }
    if (t.changeVolume)
    {
        ld = analyzer::measureLoudness (audio, sr);
        if (ld.valid) audio.applyGain (juce::Decibels::decibelsToGain (juce::jlimit (-24.0f, 24.0f, t.lufs - ld.lufs)));
    }
    if (o.limiter) tone::truePeakLimit (audio, sr, t.ceilingDb);
    r.lufsAfter = analyzer::measureLoudness (audio, sr).lufs;
    r.peakAfter = tone::truePeakDb (audio, sr);
    r.ok = write (audio, sr, source, dest, r.error);
    return r;
}
} // namespace torna::processed
