// TornaDJ — hacer sonar música directamente desde la unidad de CD
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "CdSource.h"
#include "Library.h"
#include "WinCd.h"
#include <juce_events/juce_events.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <climits>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#elif JUCE_LINUX
 #include <fcntl.h>
 #include <linux/cdrom.h>
 #include <sys/ioctl.h>
 #include <unistd.h>
#endif

namespace torna::cdsource
{
namespace
{
juce::String U (const char* s) { return juce::String::fromUTF8 (s); }

// la unidad es una sola: el reproductor, el ripeo y la grabación no la usan a la vez
std::mutex& driveMutex() { static std::mutex m; return m; }
std::atomic<int>& elsewhere() { static std::atomic<int> n { 0 }; return n; }

#if JUCE_LINUX
/** Lee el índice con el núcleo (sin ejecutar programas): pistas de audio, en sectores desde el inicio. */
bool linuxToc (int fd, cdrip::Toc& toc)
{
    cdrom_tochdr hdr {};
    if (ioctl (fd, CDROMREADTOCHDR, &hdr) != 0) return false;
    toc = {};
    int dataStart = -1;
    for (int t = hdr.cdth_trk0; t <= hdr.cdth_trk1; ++t)
    {
        cdrom_tocentry e {};
        e.cdte_track = (unsigned char) t;
        e.cdte_format = CDROM_LBA;
        if (ioctl (fd, CDROMREADTOCENTRY, &e) != 0) return false;
        if ((e.cdte_ctrl & CDROM_DATA_TRACK) != 0) { if (! toc.start.empty()) { dataStart = e.cdte_addr.lba; break; } continue; }
        if (toc.start.empty()) toc.first = t;
        toc.start.push_back (e.cdte_addr.lba);
    }
    cdrom_tocentry lo {};
    lo.cdte_track = CDROM_LEADOUT;
    lo.cdte_format = CDROM_LBA;
    if (ioctl (fd, CDROMREADTOCENTRY, &lo) != 0) return false;
    toc.leadout = dataStart > 0 ? dataStart - 11400 : lo.cdte_addr.lba;   // CD Extra: la sesión de datos va detrás
    toc.last = toc.first + toc.tracks() - 1;
    return toc.valid();
}

/** Dónde está montado el dispositivo (vacío si no lo está). */
juce::File mountPointOf (const juce::String& dev)
{
    const auto real = juce::File (dev).getLinkedTarget().getFullPathName();
    for (const auto& line : juce::StringArray::fromLines (juce::File ("/proc/mounts").loadFileAsString()))
    {
        const auto parts = juce::StringArray::fromTokens (line, " ", {});
        if (parts.size() < 2) continue;
        const auto d = parts[0];
        if (d != dev && d != real && juce::File (d).getLinkedTarget().getFullPathName() != real) continue;
        auto mp = parts[1].replace ("\\040", " ").replace ("\\011", "\t").replace ("\\134", "\\");
        return juce::File (mp);
    }
    return {};
}
#endif

#if JUCE_LINUX
/** Lee una pista de audio directamente con el núcleo (CDROMREADAUDIO), a la velocidad de la unidad y sin programas
    aparte. Lo que no se puede leer tras 3 intentos queda en silencio (se cuenta en 'unreadable').
    Devuelve false si el núcleo no permite leer audio así (entonces se usa cdparanoia). */
bool linuxReadTrack (const juce::String& dev, const cdrip::Toc& toc, int index, const juce::File& wav,
                     const std::function<void (float)>& progress, const std::function<bool()>& cancelled, int& unreadable, juce::String& error)
{
    const int fd = open (dev.toRawUTF8(), O_RDONLY | O_NONBLOCK);
    if (fd < 0) { error = juce::String::fromUTF8 ("no se pudo abrir la unidad"); return false; }
    std::unique_ptr<juce::FileOutputStream> os (wav.createOutputStream());
    if (os == nullptr) { close (fd); error = juce::String::fromUTF8 ("no se pudo escribir en la carpeta temporal"); return false; }
    juce::WavAudioFormat wavFormat;
    std::unique_ptr<juce::AudioFormatWriter> writer (wavFormat.createWriterFor (os.get(), 44100.0, 2, 16, {}, 0));
    if (writer == nullptr) { close (fd); return false; }
    os.release();
    const int first = toc.start[(size_t) index], total = toc.sectors (index);
    constexpr int chunk = 25;                     // sectores por lectura (1/3 de segundo)
    std::vector<unsigned char> raw ((size_t) chunk * CD_FRAMESIZE_RAW);
    juce::AudioBuffer<float> buf (2, chunk * 588);
    unreadable = 0;
    for (int done = 0; done < total;)
    {
        if (cancelled && cancelled()) { close (fd); error = "Cancelado"; return false; }
        const int n = juce::jmin (chunk, total - done);
        cdrom_read_audio ra {};
        ra.addr.lba = first + done;
        ra.addr_format = CDROM_LBA;
        ra.nframes = n;
        ra.buf = raw.data();
        bool ok = false;
        for (int attempt = 0; attempt < 3 && ! ok; ++attempt) ok = ioctl (fd, CDROMREADAUDIO, &ra) == 0;
        if (! ok)
        {
            if (done == 0) { close (fd); error = juce::String::fromUTF8 ("la unidad no deja leer audio directamente"); return false; }
            std::fill (raw.begin(), raw.begin() + (size_t) n * CD_FRAMESIZE_RAW, (unsigned char) 0);
            ++unreadable;
        }
        const int frames = n * 588;
        auto* l = buf.getWritePointer (0);
        auto* r = buf.getWritePointer (1);
        for (int i = 0; i < frames; ++i)
        {
            const auto* p = raw.data() + (size_t) i * 4;
            l[i] = (float) (juce::int16) (p[0] | (p[1] << 8)) / 32768.0f;
            r[i] = (float) (juce::int16) (p[2] | (p[3] << 8)) / 32768.0f;
        }
        writer->writeFromAudioSampleBuffer (buf, 0, frames);
        done += n;
        if (progress) progress ((float) done / (float) total);
    }
    close (fd);
    writer.reset();
    return true;
}
#endif

juce::String niceSeconds (double s) { const int t = juce::roundToInt (s); return juce::String (t / 60) + ":" + juce::String (t % 60).paddedLeft ('0', 2); }
} // namespace

juce::File cacheRoot()
{
    return juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("TornaDJ-CD");
}

bool isCdTrackPath (const juce::String& path)
{
    static const juce::String root = cacheRoot().getFullPathName();
    return path.startsWith (root);
}

DriveUse::DriveUse()  { ++elsewhere(); driveMutex().lock(); }
DriveUse::~DriveUse() { driveMutex().unlock(); --elsewhere(); }
bool driveInUseElsewhere() { return elsewhere().load() > 0; }

// ============================================================================================================
Player::Player (Library& l) : juce::Thread ("TornaDJ CD"), library (l)
{
    cacheRoot().deleteRecursively();   // lo de la vez anterior ya no sirve
    startThread (juce::Thread::Priority::low);
}

Player::~Player()
{
    alive->store (false);
    stopThread (8000);
    const auto d = disc();
    if (d.kind == Disc::Kind::Data) library.removeTransientRoot (d.root.getFullPathName());
    cacheRoot().deleteRecursively();
}

Disc Player::disc() const
{
    std::lock_guard<std::mutex> g (lock);
    return current;
}

bool Player::canProvide (const juce::File& f) const
{
    if (f.existsAsFile()) return true;
    std::lock_guard<std::mutex> g (lock);
    for (const auto& t : current.tracks) if (t.wav == f) return true;
    return false;
}

void Player::request (const juce::File& wav, std::function<void (float)> progress, std::function<void (bool, const juce::String&)> done)
{
    if (wav.existsAsFile()) { juce::MessageManager::callAsync ([done] { if (done) done (true, {}); }); return; }
    {
        std::lock_guard<std::mutex> g (lock);
        requests.erase (std::remove_if (requests.begin(), requests.end(), [&] (const Request& r) { return r.wav == wav; }), requests.end());
        requests.push_back ({ wav, std::move (progress), std::move (done) });
    }
    notify();
}

void Player::forget (const juce::File& wav)
{
    std::lock_guard<std::mutex> g (lock);
    requests.erase (std::remove_if (requests.begin(), requests.end(), [&] (const Request& r) { return r.wav == wav; }), requests.end());
}

void Player::eject()
{
    const auto dev = disc().device;
    launchBackground ([dev]
    {
       #if JUCE_WINDOWS
        wincd::eject (dev);
       #elif JUCE_LINUX
        const int fd = open ((dev.isEmpty() ? juce::String ("/dev/sr0") : dev).toRawUTF8(), O_RDONLY | O_NONBLOCK);
        if (fd >= 0) { ioctl (fd, CDROMEJECT, 0); close (fd); }
       #endif
    }, 5);
    auto a = alive;
    juce::Timer::callAfterDelay (1500, [this, a] { if (a->load()) notify(); });
}

void Player::setDisc (Disc d)
{
    Disc old;
    {
        std::lock_guard<std::mutex> g (lock);
        old = current;
        current = d;
    }
    // lo del disco anterior se olvida (lo que ya está en un plato sigue sonando: está en memoria)
    if (old.kind == Disc::Kind::Data && old.root != d.root) library.removeTransientRoot (old.root.getFullPathName());
    if (old.kind == Disc::Kind::Audio && old.signature != d.signature && old.present())
    {
        library.removeTransientRoot (cacheRoot().getChildFile (old.signature).getFullPathName());
        cacheRoot().getChildFile (old.signature).deleteRecursively();
    }
    if (d.kind == Disc::Kind::Data) library.addTransientRoot (d.root.getFullPathName());
    if (d.kind == Disc::Kind::Audio)
    {
        library.addTransientRoot (cacheRoot().getChildFile (d.signature).getFullPathName());
        for (const auto& t : d.tracks)
        {
            LibEntry e;
            e.path = t.wav.getFullPathName();
            e.title = t.title; e.artist = t.artist; e.album = d.album;
            e.duration = t.seconds;
            e.comment = U ("Pista ") + juce::String (t.index + 1) + U (" del CD");
            if (t.wav.existsAsFile()) { e.size = t.wav.getSize(); e.mtime = t.wav.getLastModificationTime().toMilliseconds(); }
            LibEntry known;
            if (library.lookupFast (e.path, known) && known.analyzed) { known.title = e.title; known.artist = e.artist; known.album = e.album; e = known; }
            library.store (e);   // es temporal: va a la memoria, no a la base de datos
        }
    }
    auto a = alive;
    juce::MessageManager::callAsync ([this, a] { if (a->load() && onChange) onChange(); });
}

void Player::detect()
{
    Disc d;
   #if JUCE_LINUX
    for (int n = 0; n < 4 && ! d.present(); ++n)
    {
        const juce::String dev = "/dev/sr" + juce::String (n);
        if (! juce::File (dev).exists()) continue;
        const int fd = open (dev.toRawUTF8(), O_RDONLY | O_NONBLOCK);
        if (fd < 0) continue;
        const int st = ioctl (fd, CDROM_DRIVE_STATUS, CDSL_CURRENT);
        if (st == CDS_DISC_OK)
        {
            const int ds = ioctl (fd, CDROM_DISC_STATUS, 0);
            d.device = dev;
            cdrip::Toc toc;
            if ((ds == CDS_AUDIO || ds == CDS_MIXED) && linuxToc (fd, toc))
            {
                d.probe = dev + ":" + juce::String (toc.tracks()) + ":" + juce::String (toc.leadout);
                d.kind = Disc::Kind::Audio;
                d.toc = toc;
            }
            else if (ds == CDS_DATA_1 || ds == CDS_DATA_2 || ds == CDS_XA_2_1 || ds == CDS_XA_2_2 || ds == CDS_MIXED)
            {
                d.kind = Disc::Kind::Data;
                d.root = mountPointOf (dev);
                d.probe = dev + ":datos:" + d.root.getFullPathName();
                if (const auto cur = disc(); cur.present() && cur.probe == d.probe) { close (fd); return; }
                if (! d.root.isDirectory() && mountTried != dev)
                {
                    // escritorios sin montaje automático: se pide a udisks (no pide contraseña para discos extraíbles)
                    mountTried = dev;
                    juce::ChildProcess p;
                    if (p.start (juce::StringArray { "udisksctl", "mount", "--no-user-interaction", "-b", dev })) p.waitForProcessToFinish (15000);
                    d.root = mountPointOf (dev);
                }
                if (! d.root.isDirectory()) { d.note = U ("El disco de datos no está montado: ábrelo una vez en el gestor de archivos."); d.root = juce::File(); }
                d.label = d.root.getFileName();
            }
        }
        close (fd);
    }
    if (! d.present()) mountTried.clear();
   #elif JUCE_WINDOWS
    const UINT oldMode = SetErrorMode (SEM_FAILCRITICALERRORS);   // sin la ventana «Inserte un disco»
    for (const auto& drive : wincd::drives())
    {
        const juce::String root = drive + "\\";
        wchar_t label[MAX_PATH + 1] = {}, fs[64] = {};
        DWORD serial = 0, maxLen = 0, flags = 0;
        if (! GetVolumeInformationW (root.toWideCharPointer(), label, MAX_PATH, &serial, &maxLen, &flags, fs, 63)) continue;
        d.device = drive;
        d.probe = drive + juce::String::toHexString ((int) serial) + juce::String (label);
        // el mismo disco ya leído: nada que hacer. Pero si la primera vez no se pudo leer su índice (el disco aún
        // giraba, Windows lo tenía ocupado…), se vuelve a intentar: antes se quedaba en «0 canciones» para siempre.
        if (const auto cur = disc(); cur.present() && cur.probe == d.probe && (cur.kind != Disc::Kind::Audio || cur.toc.valid()))
        { SetErrorMode (oldMode); return; }
        juce::Array<juce::File> cda;
        juce::File (root).findChildFiles (cda, juce::File::findFiles, false, "*.cda");
        if (! cda.isEmpty())
        {
            cdrip::Toc toc; juce::String err;
            bool ok = false;
            for (int attempt = 0; attempt < 4 && ! ok && ! threadShouldExit(); ++attempt)   // hasta ~6 s mientras el disco arranca
            {
                if (attempt > 0) wait (1500);
                err.clear();
                ok = wincd::readToc (drive, toc, err);
            }
            d.kind = Disc::Kind::Audio;
            if (ok) d.toc = toc;
            else d.note = err + U (" (TornaDJ lo seguirá intentando mientras el disco esté en la unidad.)");
        }
        else
        {
            d.kind = Disc::Kind::Data;
            d.root = juce::File (root);
            d.label = juce::String (label).isNotEmpty() ? juce::String (label) : drive;
        }
        d.signature = drive + juce::String::toHexString ((int) serial);
        break;
    }
    SetErrorMode (oldMode);
   #endif

    if (d.kind == Disc::Kind::Audio && d.toc.valid())
    {
        d.signature = cdrip::musicBrainzId (d.toc).replaceCharacters ("._", "-x");
        const auto dir = cacheRoot().getChildFile (d.signature);
        for (int i = 0; i < d.toc.tracks(); ++i)
        {
            Track t;
            t.index = i;
            t.title = U ("Pista ") + juce::String (i + 1).paddedLeft ('0', 2);
            t.seconds = d.toc.seconds (i);
            t.wav = dir.getChildFile (juce::String (i + 1).paddedLeft ('0', 2) + ".wav");
            d.tracks.push_back (t);
        }
        d.label = U ("CD de audio");
    }
    else if (d.kind == Disc::Kind::Data) d.signature = d.device + "|" + d.root.getFullPathName() + "|" + d.signature;
    else if (d.kind == Disc::Kind::Audio && d.signature.isEmpty()) d.signature = d.device + "|sin-indice";

    Disc cur = disc();
    if (cur.probe == d.probe && cur.kind == d.kind) return;   // el mismo disco: ya lo conocemos
    setDisc (d);
}

void Player::lookupNames()
{
    Disc d = disc();
    if (d.kind != Disc::Kind::Audio || ! d.toc.valid() || d.namesSearched) return;
    juce::String err;
    const auto found = cdrip::lookup (d.toc, err);
    // pudo cambiar el disco mientras se buscaba
    Disc now = disc();
    if (now.signature != d.signature) return;
    now.namesSearched = true;
    if (! found.empty())
    {
        const auto& a = found.front();
        now.album = a.title; now.artist = a.artist;
        now.label = (a.artist.isNotEmpty() ? a.artist + U (" — ") : juce::String()) + a.title;
        for (auto& t : now.tracks)
        {
            if (t.index < a.tracks.size() && a.tracks[t.index].isNotEmpty()) t.title = a.tracks[t.index];
            t.artist = t.index < a.trackArtists.size() && a.trackArtists[t.index].isNotEmpty() ? a.trackArtists[t.index] : a.artist;
        }
        setDisc (now);
    }
    else
    {
        std::lock_guard<std::mutex> g (lock);
        current.namesSearched = true;
    }
}

bool Player::readTrackNow (const Track& t, std::function<void (float)> progress, std::function<bool()> cancelled, juce::String& error)
{
    const Disc d = disc();
    t.wav.getParentDirectory().createDirectory();
    const auto part = t.wav.withFileExtension ("part.wav");
    part.deleteFile();
    bool ok = false;
   #if JUCE_WINDOWS
    int unreadable = 0;
    ok = wincd::readTrack (d.device, d.toc, t.index, 0, part, progress, cancelled, unreadable, error);
    if (ok && unreadable > 0) error = U ("algunos trozos no se pudieron leer (rayones): quedan en silencio");
   #else
   #if JUCE_LINUX
    // primero, directo con el núcleo: más rápido y sin depender de cdparanoia (el ripeo sí usa cdparanoia)
    if (juce::SystemStats::getEnvironmentVariable ("TORNADJ_CDPARANOIA", {}).isEmpty())
    {
        int unreadable = 0;
        juce::String derr;
        if (linuxReadTrack (d.device.isEmpty() ? juce::String ("/dev/sr0") : d.device, d.toc, t.index, part, progress,
                            [&] { return (cancelled && cancelled()) || threadShouldExit(); }, unreadable, derr))
        {
            if (unreadable > 0) error = U ("algunos trozos no se pudieron leer (rayones): quedan en silencio");
            t.wav.deleteFile();
            return part.moveFileTo (t.wav);
        }
        part.deleteFile();
        if (derr == "Cancelado") { error = derr; return false; }
    }
   #endif
    const auto exe = cdrip::cdparanoiaProgram();
    if (! exe.existsAsFile()) { error = U ("esta unidad no deja leer el audio directamente y falta cdparanoia (sudo dnf install cdparanoia  o  sudo apt install cdparanoia)"); return false; }
    juce::ChildProcess p;
    // -Y: comprobación más ligera que el modo «paranoico» completo (para que suene pronto; el ripeo usa el completo)
    juce::StringArray args { exe.getFullPathName(), "-e", "-Y" };
    if (d.device.isNotEmpty()) args.addArray ({ "-d", d.device });
    args.addArray ({ "-w", juce::String (d.toc.first + t.index), part.getFullPathName() });
    if (! p.start (args, juce::ChildProcess::wantStdOut | juce::ChildProcess::wantStdErr)) { error = U ("no se pudo ejecutar cdparanoia"); return false; }
    cdrip::ReadStats rs;
    juce::String pending;
    char buf[4096];
    bool stopped = false;
    for (;;)
    {
        const int n = p.readProcessOutput (buf, sizeof (buf));
        if (n > 0)
        {
            pending += juce::String::fromUTF8 (buf, n);
            int nl;
            while ((nl = pending.indexOfAnyOf ("\r\n")) >= 0) { cdrip::parseProgressLine (pending.substring (0, nl), rs); pending = pending.substring (nl + 1); }
            if (rs.lastPos >= 0 && d.toc.sectors (t.index) > 0 && progress)
                progress ((float) juce::jlimit (0.0, 1.0, (rs.lastPos / 1176.0 - d.toc.start[(size_t) t.index]) / d.toc.sectors (t.index)));
        }
        else if (! p.isRunning()) break;
        else juce::Thread::sleep (20);
        if ((cancelled && cancelled()) || threadShouldExit()) { p.kill(); stopped = true; break; }
    }
    if (stopped) { part.deleteFile(); error = U ("Cancelado"); return false; }
    p.waitForProcessToFinish (5000);
    ok = part.existsAsFile() && part.getSize() > 1000;
    if (! ok) error = U ("no se pudo leer la pista (¿disco rayado o sucio?)");
    else if (rs.damaged()) error = U ("algunos trozos no se pudieron leer bien (rayones)");
   #endif
    if (! ok) { part.deleteFile(); return false; }
    t.wav.deleteFile();
    return part.moveFileTo (t.wav);
}

void Player::run()
{
    while (! threadShouldExit())
    {
        // 1) ¿cambió el disco? (cada 3 s; nada de esto ejecuta programas en la interfaz)
        if (juce::Time::getMillisecondCounter() - lastPoll > 3000 || lastPoll == 0)
        {
            lastPoll = juce::Time::getMillisecondCounter();
            if (! driveInUseElsewhere() && driveMutex().try_lock())
            {
                detect();
                driveMutex().unlock();
            }
            lookupNames();
        }

        // 2) pistas pedidas (la más antigua primero)
        Request req;
        Track track;
        bool have = false, prefetch = false;
        {
            std::lock_guard<std::mutex> g (lock);
            while (! requests.empty() && ! have)
            {
                req = requests.front();
                requests.erase (requests.begin());
                for (const auto& t : current.tracks) if (t.wav == req.wav) { track = t; have = true; }
                if (! have)
                {
                    auto done = req.done;
                    juce::MessageManager::callAsync ([done] { if (done) done (false, U ("ese CD ya no está en la unidad")); });
                }
            }
            if (! have && prefetchAfter >= 0)
            {
                // adelantar la siguiente pista (el automix suele seguir el orden del disco)
                const int next = prefetchAfter + 1;
                prefetchAfter = -1;
                if (next < (int) current.tracks.size() && ! current.tracks[(size_t) next].wav.existsAsFile()) { track = current.tracks[(size_t) next]; have = prefetch = true; }
            }
        }
        if (! have) { wait (500); continue; }
        if (track.wav.existsAsFile()) { auto done = req.done; if (! prefetch) juce::MessageManager::callAsync ([done] { if (done) done (true, {}); }); continue; }

        if (driveInUseElsewhere() || ! driveMutex().try_lock())
        {
            if (! prefetch)
            {
                auto done = req.done;
                juce::MessageManager::callAsync ([done] { if (done) done (false, U ("la unidad está ocupada (pasando un CD a música o grabando): espera a que termine")); });
            }
            continue;
        }
        juce::String err;
        auto progress = req.progress;
        const bool ok = readTrackNow (track,
            [progress, prefetch] (float f) { if (! prefetch && progress) juce::MessageManager::callAsync ([progress, f] { progress (f); }); },
            [this, prefetch]
            {
                if (! prefetch) return false;
                std::lock_guard<std::mutex> g (lock);
                return ! requests.empty();   // alguien pidió otra: se deja la adelantada
            }, err);
        driveMutex().unlock();
        if (ok)
        {
            std::lock_guard<std::mutex> g (lock);
            prefetchAfter = track.index;
        }
        if (! prefetch)
        {
            auto done = req.done;
            const bool usable = ok;
            juce::MessageManager::callAsync ([done, usable, err] { if (done) done (usable, err); });
        }
    }
}
} // namespace torna::cdsource
