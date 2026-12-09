#include "Export.h"
#include "CdSource.h"
#include "../engine/FFmpeg.h"
#include "WinCd.h"
#include <juce_events/juce_events.h>

namespace torna::exporter
{
namespace
{
juce::String U (const char* s) { return juce::String::fromUTF8 (s); }

juce::String safeName (juce::String s)
{
    s = s.replaceCharacters ("/\\:*?\"<>|", "---------").trim();
    return s.isEmpty() ? juce::String ("pista") : s.substring (0, 120);
}

juce::File findTool (const juce::String& n)
{
    for (const auto& d : juce::StringArray::fromTokens (juce::SystemStats::getEnvironmentVariable ("PATH", "/usr/bin:/bin"), ":", ""))
        if (auto f = juce::File (d).getChildFile (n); d.isNotEmpty() && f.existsAsFile()) return f;
    for (auto d : { "/usr/bin", "/usr/local/bin", "/bin" })
        if (auto f = juce::File (d).getChildFile (n); f.existsAsFile()) return f;
    return {};
}

void onMessage (std::function<void()> fn) { juce::MessageManager::callAsync (std::move (fn)); }

bool run (const juce::StringArray& args, const Progress& progress, juce::String& out)
{
    juce::ChildProcess p;
    if (! p.start (args, juce::ChildProcess::wantStdOut | juce::ChildProcess::wantStdErr)) { out = "No se pudo ejecutar " + args[0]; return false; }
    juce::String pending;
    char buf[2048];
    for (;;)
    {
        const int n = p.readProcessOutput (buf, sizeof (buf));
        if (n <= 0) { if (! p.isRunning()) break; juce::Thread::sleep (30); continue; }
        pending += juce::String::fromUTF8 (buf, n);
        out = (out + juce::String::fromUTF8 (buf, n)).getLastCharacters (4000);
        // muestra el último porcentaje que escriba la herramienta de grabación
        const int pc = pending.lastIndexOfChar ('%');
        if (pc > 0)
        {
            int st = pc; while (st > 0 && (juce::CharacterFunctions::isDigit (pending[st - 1]) || pending[st - 1] == '.')) --st;
            if (st < pc && progress) { const auto v = pending.substring (st, pc); onMessage ([progress, v] { progress (U ("Grabando… ") + v + " %"); }); }
            pending = pending.substring (pc + 1);
        }
    }
    return p.getExitCode() == 0;   // se lee ya: volver a esperar al proceso hacía que JUCE devolviera 0 siempre
}
} // namespace

void toFolder (const juce::String& listName, const std::vector<LibEntry>& tracks, const juce::File& destination,
               Progress progress, Done done)
{
    launchBackground ([=]
    {
        const auto dir = destination.getChildFile (safeName (listName));
        juce::int64 need = 0;
        for (const auto& t : tracks) need += juce::File (t.path).getSize();
        if (destination.getBytesFreeOnVolume() > 0 && destination.getBytesFreeOnVolume() < need + 1024 * 1024)
        {
            const auto msg = U ("No hay espacio suficiente: hacen falta ") + juce::File::descriptionOfSizeInBytes (need)
                             + U (" y quedan ") + juce::File::descriptionOfSizeInBytes (destination.getBytesFreeOnVolume()) + ".";
            onMessage ([done, msg] { done (false, msg); });
            return;
        }
        if (! dir.createDirectory()) { onMessage ([done] { done (false, U ("No se pudo crear la carpeta en el destino (¿solo lectura?)")); }); return; }
        juce::String m3u = "#EXTM3U\n";
        int n = 0, copied = 0;
        for (const auto& t : tracks)
        {
            ++n;
            const juce::File src (t.path);
            if (! src.existsAsFile()) continue;
            const auto name = juce::String (n).paddedLeft ('0', tracks.size() >= 100 ? 3 : 2) + " - "
                               + safeName ((t.artist.isNotEmpty() ? t.artist + " - " : juce::String()) + t.title) + src.getFileExtension();
            const auto dst = dir.getChildFile (name);
            onMessage ([progress, n, total = (int) tracks.size(), name] { if (progress) progress (U ("Copiando ") + juce::String (n) + "/" + juce::String (total) + ": " + name); });
            if (src.copyFileTo (dst))
            {
                ++copied;
                m3u << "#EXTINF:" << (int) t.duration << "," << (t.artist.isNotEmpty() ? t.artist + " - " : juce::String()) << t.title << "\n" << name << "\n";
            }
        }
        dir.getChildFile (safeName (listName) + ".m3u8").replaceWithText (m3u, false, false, "\n");
        const auto summary = juce::String (copied) + U (" canciones copiadas en ") + dir.getFullPathName() + U (" con la lista ") + safeName (listName) + ".m3u8";
        onMessage ([done, copied, summary] { done (copied > 0, summary); });
    });
}

juce::StringArray opticalDrives()
{
   #if JUCE_WINDOWS
    return wincd::drives();   // «E:», «F:»…
   #endif
    juce::StringArray out;
    for (int i = 0; i < 8; ++i)
        if (juce::File ("/dev/sr" + juce::String (i)).exists()) out.add ("/dev/sr" + juce::String (i));
    return out;
}

juce::String missingBurnTools (CdMode mode)
{
   #if JUCE_WINDOWS
    juce::ignoreUnused (mode);
    return {};   // Windows graba con lo que trae el sistema (IMAPI2)
   #endif
    if (mode == CdMode::Audio && ! findTool ("cdrskin").existsAsFile() && ! findTool ("wodim").existsAsFile()) return "cdrskin";
    if (mode == CdMode::Data && ! findTool ("xorriso").existsAsFile()) return "xorriso";
    return {};
}

void burnCd (CdMode mode, const juce::String& listName, const std::vector<LibEntry>& tracks, const juce::String& device,
             Progress progress, Done done)
{
    launchBackground ([=]
    {
        const cdsource::DriveUse driveUse;   // el reproductor de CD no lee mientras se graba
        juce::String out;
        if (mode == CdMode::Audio)
        {
            double total = 0;
            for (const auto& t : tracks) total += t.duration;
            if (total > 79.5 * 60)
            {
                const auto msg = U ("La lista dura ") + juce::String ((int) (total / 60)) + U (" minutos y un CD de audio admite 80. Quita canciones o graba un CD de datos.");
                onMessage ([done, msg] { done (false, msg); });
                return;
            }
            const auto tmp = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tornadj-cd");
            tmp.deleteRecursively(); tmp.createDirectory();
            juce::StringArray wavs;
            int n = 0;
            for (const auto& t : tracks)
            {
                ++n;
                const auto wav = tmp.getChildFile (juce::String (n).paddedLeft ('0', 2) + ".wav");
                onMessage ([progress, n, total = (int) tracks.size()] { if (progress) progress (U ("Preparando pista ") + juce::String (n) + "/" + juce::String (total) + U ("…")); });
                juce::String o;
                if (! run ({ ffmpeg::tool ("ffmpeg").getFullPathName(), "-nostdin", "-v", "error", "-y", "-i", t.path, "-vn",
                             "-ar", "44100", "-ac", "2", "-c:a", "pcm_s16le", wav.getFullPathName() }, {}, o))
                {
                    onMessage ([done, t] { done (false, U ("No se pudo preparar «") + t.title + U ("» para el CD")); });
                    return;
                }
                wavs.add (wav.getFullPathName());
            }
            onMessage ([progress] { if (progress) progress (U ("Grabando el CD de audio…")); });
           #if JUCE_WINDOWS
            const bool ok = wincd::burnAudio (device, wavs, [progress] (const juce::String& m) { onMessage ([progress, m] { if (progress) progress (m); }); }, out);
           #else
            const auto burner = findTool ("cdrskin").existsAsFile() ? findTool ("cdrskin") : findTool ("wodim");
            juce::StringArray args { burner.getFullPathName(), "-v", "dev=" + device, "-eject", "-dao", "-pad", "-audio" };
            args.addArray (wavs);
            const bool ok = run (args, progress, out);
           #endif
            tmp.deleteRecursively();
            const auto msg = ok ? U ("CD de audio grabado: ") + juce::String ((int) tracks.size()) + U (" pistas.")
                                : U ("La grabación falló. ¿Hay un CD-R vacío en la grabadora? Detalle: ") + out.trim().getLastCharacters (180);
            onMessage ([done, ok, msg] { done (ok, msg); });
            return;
        }
        // CD de MP3: primero se convierten todas (192 kbps, con sus etiquetas) y se graba como disco de datos
        std::vector<LibEntry> source = tracks;
        const auto mp3dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tornadj-cd-mp3");
        if (mode == CdMode::Mp3)
        {
            mp3dir.deleteRecursively(); mp3dir.createDirectory();
            juce::int64 bytes = 0;
            int k = 0;
            for (auto& t : source)
            {
                ++k;
                onMessage ([progress, k, total = (int) source.size()] { if (progress) progress (U ("Convirtiendo a MP3 ") + juce::String (k) + "/" + juce::String (total) + U ("…")); });
                const auto out3 = mp3dir.getChildFile (juce::String (k).paddedLeft ('0', 3) + ".mp3");
                juce::String o;
                if (! run ({ ffmpeg::tool ("ffmpeg").getFullPathName(), "-nostdin", "-v", "error", "-y", "-i", t.path, "-vn", "-map_metadata", "0",
                             "-id3v2_version", "3", "-c:a", "libmp3lame", "-b:a", "192k", out3.getFullPathName() }, {}, o))
                {
                    mp3dir.deleteRecursively();
                    onMessage ([done, t] { done (false, U ("No se pudo convertir «") + t.title + U ("» a MP3")); });
                    return;
                }
                bytes += out3.getSize();
                t.path = out3.getFullPathName();
            }
            if (bytes > (juce::int64) 695 * 1024 * 1024)
                onMessage ([progress, bytes] { if (progress) progress (U ("Ocupan ") + juce::String ((int) (bytes / (1024 * 1024))) + U (" MB: no caben en un CD (700 MB); hace falta un DVD")); });
        }
        // CD/DVD de datos con los archivos (originales o MP3) y la lista
       #if JUCE_WINDOWS
        {
            std::vector<std::pair<juce::File, juce::String>> files;
            juce::String m3uW = "#EXTM3U\n";
            int nW = 0;
            for (const auto& t : source)
            {
                const juce::File src (t.path);
                if (! src.existsAsFile()) continue;
                auto name = juce::String (++nW).paddedLeft ('0', 2) + " - " + safeName ((t.artist.isNotEmpty() ? t.artist + " - " : juce::String()) + t.title);
                if (name.length() > 55) name = name.substring (0, 55).trimEnd();   // Joliet: 64 letras como mucho
                name += src.getFileExtension();
                files.push_back ({ src, name });
                m3uW << "#EXTINF:" << (int) t.duration << "," << t.title << "\n" << name << "\n";
            }
            const auto listW = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile (safeName (listName).substring (0, 40) + ".m3u8");
            listW.replaceWithText (m3uW, false, false, "\r\n");
            files.push_back ({ listW, listW.getFileName() });
            onMessage ([progress] { if (progress) progress (U ("Grabando el disco de datos…")); });
            const auto vol = safeName (listName).toUpperCase().retainCharacters ("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_").substring (0, 16);
            const bool okW = wincd::burnData (device, vol, files, [progress] (const juce::String& m) { onMessage ([progress, m] { if (progress) progress (m); }); }, out);
            listW.deleteFile();
            mp3dir.deleteRecursively();
            const auto msgW = okW ? (mode == CdMode::Mp3 ? U ("CD de MP3 grabado con ") : U ("Disco de datos grabado con ")) + juce::String (nW) + U (" canciones y su lista.")
                                  : U ("La grabación falló: ") + out;
            onMessage ([done, okW, msgW] { done (okW, msgW); });
            return;
        }
       #endif
        juce::StringArray args { findTool ("xorriso").getFullPathName(), "-outdev", device, "-blank", "as_needed",
                                 "-volid", safeName (listName).toUpperCase().retainCharacters ("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_").substring (0, 30) };
        juce::String m3u = "#EXTM3U\n";
        int n = 0;
        for (const auto& t : source)
        {
            const juce::File src (t.path);
            if (! src.existsAsFile()) continue;
            const auto name = juce::String (++n).paddedLeft ('0', 2) + " - " + safeName ((t.artist.isNotEmpty() ? t.artist + " - " : juce::String()) + t.title) + src.getFileExtension();
            args.addArray ({ "-map", src.getFullPathName(), "/" + name });
            m3u << "#EXTINF:" << (int) t.duration << "," << t.title << "\n" << name << "\n";
        }
        const auto list = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile (safeName (listName) + ".m3u8");
        list.replaceWithText (m3u, false, false, "\n");
        args.addArray ({ "-map", list.getFullPathName(), "/" + list.getFileName(), "-commit_eject", "all" });
        onMessage ([progress] { if (progress) progress (U ("Grabando el disco de datos…")); });
        const bool ok = run (args, progress, out);
        list.deleteFile();
        mp3dir.deleteRecursively();
        const auto msg = ok ? (mode == CdMode::Mp3 ? U ("CD de MP3 grabado con ") : U ("Disco de datos grabado con ")) + juce::String (n) + U (" canciones y su lista.")
                            : U ("La grabación falló. ¿Hay un disco grabable en la unidad? Detalle: ") + out.trim().getLastCharacters (180);
        onMessage ([done, ok, msg] { done (ok, msg); });
    });
}

std::vector<double> readCuePoints (const juce::String& cueText, juce::StringArray* titles)
{
    std::vector<double> out;
    juce::String pendingTitle;
    bool inTrack = false;
    for (auto line : juce::StringArray::fromLines (cueText))
    {
        line = line.trim();
        if (line.startsWithIgnoreCase ("TRACK")) { inTrack = true; pendingTitle = {}; }
        else if (inTrack && line.startsWithIgnoreCase ("TITLE")) pendingTitle = line.fromFirstOccurrenceOf ("\"", false, false).upToLastOccurrenceOf ("\"", false, false);
        else if (inTrack && line.startsWithIgnoreCase ("INDEX 01"))
        {
            const auto p = juce::StringArray::fromTokens (line.substring (8).trim(), ":", {});
            if (p.size() == 3)
            {
                out.push_back (p[0].getIntValue() * 60.0 + p[1].getIntValue() + p[2].getIntValue() / 75.0);
                if (titles != nullptr) titles->add (pendingTitle);
            }
        }
    }
    return out;
}

std::vector<double> mixTrackPoints (const juce::File& rec, double total, double everyMinutes, juce::StringArray* titles, juce::String* how)
{
    std::vector<double> pts;
    juce::StringArray names;
    const auto cue = rec.withFileExtension ("cue");
    if (cue.existsAsFile())
    {
        pts = readCuePoints (cue.loadFileAsString(), &names);
        if (how != nullptr) *how = U ("las canciones anotadas al grabar (") + cue.getFileName() + ")";
    }
    if (pts.size() < 2)
    {
        pts.clear(); names.clear();
        // energía en ventanas de 0,5 s (FFmpeg decodifica cualquier formato)
        juce::AudioBuffer<float> audio;
        double sr = 0;
        juce::String err;
        std::vector<float> energy;
        if (ffmpeg::decode (rec, audio, sr, err) && sr > 0)
        {
            const int win = (int) (sr * 0.5);
            for (int i = 0; i + win <= audio.getNumSamples(); i += win)
            {
                double e = 0;
                for (int ch = 0; ch < audio.getNumChannels(); ++ch) { auto* d = audio.getReadPointer (ch, i); for (int k = 0; k < win; ++k) e += d[k] * d[k]; }
                energy.push_back ((float) (e / win));
            }
            total = audio.getNumSamples() / sr;
        }
        pts.push_back (0.0);
        const double every = juce::jmax (1.0, everyMinutes) * 60.0;
        for (double t = every; t < total - 20.0; t += every)
        {
            double best = t;
            if (! energy.empty())
            {
                // el momento más tranquilo (media de 2 s) entre t-40 y t+40
                float bestE = 1e30f;
                for (double c = t - 40.0; c <= t + 40.0; c += 0.5)
                {
                    const int i = (int) (c / 0.5);
                    if (i < 2 || i + 2 >= (int) energy.size()) continue;
                    const float e = energy[(size_t) i - 2] + energy[(size_t) i - 1] + energy[(size_t) i] + energy[(size_t) i + 1];
                    if (e < bestE) { bestE = e; best = c; }
                }
            }
            if (best - pts.back() > 30.0 && total - best > 20.0) pts.push_back (best);
            t = best;   // el siguiente, 'every' después de este corte
        }
        if (how != nullptr) *how = energy.empty() ? U ("un corte cada ") + juce::String (everyMinutes, 0) + U (" minutos")
                                                 : U ("un corte cada ~") + juce::String (everyMinutes, 0) + U (" minutos en el momento más tranquilo");
    }
    // a fotogramas de CD, ordenadas y sin pistas de menos de 4 s (el CD exige 4 s por pista)
    std::vector<double> clean;
    juce::StringArray cleanNames;
    std::vector<size_t> order (pts.size());
    for (size_t i = 0; i < pts.size(); ++i) order[i] = i;
    std::sort (order.begin(), order.end(), [&] (size_t a, size_t b) { return pts[a] < pts[b]; });
    for (auto i : order)
    {
        const double p = std::round (juce::jmax (0.0, pts[i]) * 75.0) / 75.0;
        if (clean.empty()) { clean.push_back (0.0); cleanNames.add (names[(int) i]); continue; }
        if (p - clean.back() < 4.0 || (total > 0 && total - p < 4.0)) continue;
        clean.push_back (p); cleanNames.add (names[(int) i]);
    }
    if (clean.size() > 99) clean.resize (99);   // el máximo de un CD
    if (titles != nullptr) *titles = cleanNames;
    return clean;
}

void burnMixCd (const juce::File& rec, const juce::String& device, double everyMinutes, Progress progress, Done done)
{
    launchBackground ([=]
    {
        const cdsource::DriveUse driveUse;
        onMessage ([progress] { if (progress) progress (U ("Leyendo la mezcla…")); });
        ffmpeg::ProbeInfo info;
        ffmpeg::probe (rec, info);
        if (info.duration > 79.8 * 60)
        {
            const auto msg = U ("La mezcla dura ") + juce::String ((int) (info.duration / 60)) + U (" minutos y un CD de audio admite 80.");
            onMessage ([done, msg] { done (false, msg); });
            return;
        }
        juce::String how;
        const auto pts = mixTrackPoints (rec, info.duration, everyMinutes, nullptr, &how);
        const auto tmp = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tornadj-cd-mezcla");
        tmp.deleteRecursively(); tmp.createDirectory();
        // una sola conversión a 44,1 kHz y luego cortes exactos en muestras (588 por fotograma de CD): sin huecos ni clics
        const auto whole = tmp.getChildFile ("mezcla.wav");
        juce::String o;
        if (! run ({ ffmpeg::tool ("ffmpeg").getFullPathName(), "-nostdin", "-v", "error", "-y", "-i", rec.getFullPathName(), "-vn",
                     "-ar", "44100", "-ac", "2", "-c:a", "pcm_s16le", whole.getFullPathName() }, {}, o))
        {
            onMessage ([done] { done (false, U ("No se pudo preparar la mezcla para el CD")); });
            return;
        }
        juce::StringArray wavs;
        {
            juce::AudioFormatManager fm; fm.registerBasicFormats();
            std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (whole));
            if (r == nullptr) { onMessage ([done] { done (false, U ("No se pudo leer la mezcla convertida")); }); return; }
            const juce::int64 n = r->lengthInSamples;
            for (size_t k = 0; k < pts.size(); ++k)
            {
                const juce::int64 a = (juce::int64) std::llround (pts[k] * 75.0) * 588;
                juce::int64 b = k + 1 < pts.size() ? (juce::int64) std::llround (pts[k + 1] * 75.0) * 588 : n;
                if (b > n) b = n;
                const auto f = tmp.getChildFile (juce::String ((int) k + 1).paddedLeft ('0', 2) + ".wav");
                juce::WavAudioFormat wf;
                std::unique_ptr<juce::FileOutputStream> os (f.createOutputStream());
                std::unique_ptr<juce::AudioFormatWriter> w (os != nullptr ? wf.createWriterFor (os.get(), 44100.0, 2, 16, {}, 0) : nullptr);
                if (w == nullptr) { onMessage ([done] { done (false, U ("No se pudo escribir una pista temporal")); }); return; }
                os.release();
                w->writeFromAudioReader (*r, a, b - a);
                wavs.add (f.getFullPathName());
                onMessage ([progress, k, total = (int) pts.size()] { if (progress) progress (U ("Pista ") + juce::String ((int) k + 1) + "/" + juce::String (total) + U ("…")); });
            }
        }
        whole.deleteFile();
        onMessage ([progress] { if (progress) progress (U ("Grabando la mezcla en CD…")); });
        juce::String out;
       #if JUCE_WINDOWS
        const bool ok = wincd::burnAudio (device, wavs, [progress] (const juce::String& m) { onMessage ([progress, m] { if (progress) progress (m); }); }, out);
       #else
        const auto burner = findTool ("cdrskin").existsAsFile() ? findTool ("cdrskin") : findTool ("wodim");
        juce::StringArray args { burner.getFullPathName(), "-v", "dev=" + device, "-eject", "-dao", "-pad", "-audio" };
        args.addArray (wavs);
        const bool ok = run (args, progress, out);
       #endif
        tmp.deleteRecursively();
        const auto msg = ok ? U ("Mezcla grabada en CD: ") + juce::String ((int) pts.size()) + U (" pistas sin silencios entre ellas (cortes según ") + how + ")."
                            : U ("La grabación falló. ¿Hay un CD-R vacío en la grabadora? Detalle: ") + out.trim().getLastCharacters (180);
        onMessage ([done, ok, msg] { done (ok, msg); });
    });
}
} // namespace torna::exporter
