// TornaDJ — exportar stems (acapella, instrumental, batería, bajo, melodía)
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "StemExport.h"
#include "StemSeparator.h"
#include "Analyzer.h"

namespace torna::stemexport
{
juce::File defaultFolder (const juce::File& song)
{
    return juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("TornaDJ Stems")
               .getChildFile (juce::File::createLegalFileName (song.getFileNameWithoutExtension()));
}

bool write (const TrackData& t, const StemSet& s, const Options& o, const juce::String& base, juce::StringArray& written, juce::String& error)
{
    const auto folder = o.folder == juce::File() ? defaultFolder (t.file) : o.folder;
    if (! folder.createDirectory()) { error = juce::String::fromUTF8 ("no se pudo crear la carpeta ") + folder.getFullPathName(); return false; }
    const int64_t n = t.numSamples;
    auto stem = [&] (int k, int c, int64_t i) { const auto& d = s.data[(size_t) k][(size_t) c]; return i < (int64_t) d.size() ? d[(size_t) i] / 32767.0f : 0.0f; };
    struct Part { bool want; const char* label; std::function<float (int, int64_t)> sample; };
    auto orig = [&t] (int c, int64_t i) { return t.sample (c, i); };   // vale también si la pista está en 16 bits
    const std::vector<Part> parts {
        { o.acapella,     "Acapella",     [&] (int c, int64_t i) { return stem (StemSet::Vocals, c, i); } },
        { o.instrumental, "Instrumental", [&] (int c, int64_t i) { return orig (c, i) - stem (StemSet::Vocals, c, i); } },
        { o.drums,        "Batería", [&] (int c, int64_t i) { return stem (StemSet::Drums, c, i); } },
        { o.bass,         "Bajo",         [&] (int c, int64_t i) { return stem (StemSet::Bass, c, i); } },
        { o.melody,       "Melodía", [&] (int c, int64_t i)
            { return orig (c, i) - stem (StemSet::Vocals, c, i) - stem (StemSet::Drums, c, i) - stem (StemSet::Bass, c, i); } } };
    juce::WavAudioFormat wav;
    juce::FlacAudioFormat flac;
    juce::AudioFormat& fmt = o.flac ? (juce::AudioFormat&) flac : (juce::AudioFormat&) wav;
    for (auto& p : parts)
    {
        if (! p.want) continue;
        const auto f = folder.getChildFile (juce::File::createLegalFileName (base + " (" + juce::String::fromUTF8 (p.label) + ")") + (o.flac ? ".flac" : ".wav"));
        f.deleteFile();
        std::unique_ptr<juce::OutputStream> os (f.createOutputStream());
        std::unique_ptr<juce::AudioFormatWriter> w (os != nullptr ? fmt.createWriterFor (os.get(), t.sampleRate, 2, 24, {}, o.flac ? 5 : 0) : nullptr);
        if (w == nullptr) { error = juce::String::fromUTF8 ("no se pudo escribir ") + f.getFileName(); return false; }
        os.release();
        juce::AudioBuffer<float> buf (2, 32768);
        for (int64_t pos = 0; pos < n; pos += 32768)
        {
            const int len = (int) juce::jmin<int64_t> (32768, n - pos);
            for (int c = 0; c < 2; ++c)
            {
                float* d = buf.getWritePointer (c);
                for (int i = 0; i < len; ++i) d[i] = juce::jlimit (-1.0f, 1.0f, p.sample (c, pos + i));
            }
            w->writeFromAudioSampleBuffer (buf, 0, len);
        }
        written.add (f.getFullPathName());
    }
    return true;
}

bool run (const juce::File& song, const Options& o, const std::atomic<bool>& cancel,
          std::function<void (float, const juce::String&)> progress, juce::StringArray& written, juce::String& error)
{
    juce::AudioFormatManager fm; fm.registerBasicFormats();
    TrackData::Ptr t = new TrackData();
    t->file = song;
    if (progress) progress (0.02f, juce::String::fromUTF8 ("Leyendo la canción…"));
    if (! analyzer::decodeFile (fm, song, t->audio, t->sampleRate, error, &cancel)) return false;
    t->numSamples = t->audio.getNumSamples();
    std::unique_ptr<StemSet> s;
    if (o.useDemucs && stems::findDemucs().existsAsFile())
    {
        if (progress) progress (0.05f, juce::String::fromUTF8 ("Separando con IA (Demucs)…"));
        juce::String err;
        s = stems::separateDemucs (*t, cancel, err, [&] (float p) { if (progress) progress (0.05f + 0.85f * p, juce::String::fromUTF8 ("Separando con IA (Demucs)…")); });
        if (s == nullptr && cancel.load()) { error = "Cancelado"; return false; }
    }
    if (s == nullptr)
    {
        if (progress) progress (0.1f, juce::String::fromUTF8 ("Separando…"));
        s = stems::separateDsp (*t, cancel, [&] (float p) { if (progress) progress (0.1f + 0.8f * p, juce::String::fromUTF8 ("Separando…")); });
    }
    if (s == nullptr) { error = cancel.load() ? juce::String ("Cancelado") : juce::String::fromUTF8 ("no se pudo separar"); return false; }
    if (progress) progress (0.92f, juce::String::fromUTF8 ("Guardando archivos…"));
    const bool ok = write (*t, *s, o, song.getFileNameWithoutExtension(), written, error);
    if (progress) progress (1.0f, {});
    return ok;
}
} // namespace torna::stemexport
