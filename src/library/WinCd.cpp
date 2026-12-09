// TornaDJ — CD en Windows (lectura con las órdenes de CD de Windows, grabación con IMAPI2)
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "WinCd.h"

#if JUCE_WINDOWS
#include <juce_audio_utils/juce_audio_utils.h>
#ifndef NOMINMAX
 #define NOMINMAX
#endif
#include <windows.h>
#include <winioctl.h>
#include <ntddcdrm.h>
#include <ole2.h>
#include <shlwapi.h>
#include <imapi2.h>
#include <imapi2error.h>
#include <imapi2fs.h>
#include <imapi2fserror.h>
#pragma comment (lib, "ole32.lib")
#pragma comment (lib, "oleaut32.lib")
#pragma comment (lib, "shlwapi.lib")

namespace torna::wincd
{
namespace
{
juce::String U (const char* s) { return juce::String::fromUTF8 (s); }

/** Puntero COM que se libera solo. */
template <class T> struct Com
{
    T* p = nullptr;
    Com() = default;
    Com (const Com&) = delete;
    Com& operator= (const Com&) = delete;
    ~Com() { if (p != nullptr) p->Release(); }
    T** put() { if (p != nullptr) { p->Release(); p = nullptr; } return &p; }
    T* operator->() const { return p; }
    T* get() const { return p; }
    explicit operator bool() const { return p != nullptr; }
};

struct ComInit
{
    HRESULT hr;
    ComInit() : hr (CoInitializeEx (nullptr, COINIT_MULTITHREADED)) {}
    ~ComInit() { if (SUCCEEDED (hr)) CoUninitialize(); }
};

struct Bstr
{
    BSTR b;
    explicit Bstr (const juce::String& s) : b (SysAllocString (s.toWideCharPointer())) {}
    ~Bstr() { SysFreeString (b); }
    operator BSTR() const { return b; }
};

juce::String explain (HRESULT hr)
{
    switch (hr)
    {
        case E_IMAPI_RECORDER_MEDIA_NO_MEDIA: return U ("No hay ningún disco en la grabadora.");
        case E_IMAPI_RECORDER_MEDIA_INCOMPATIBLE:
        case E_IMAPI_RECORDER_MEDIA_UPSIDE_DOWN:
        case E_IMAPI_RECORDER_MEDIA_FORMAT_IN_PROGRESS: return U ("El disco de la grabadora no sirve para grabar (¿es un CD-R/RW vacío?).");
        case E_IMAPI_RECORDER_MEDIA_BECOMING_READY: return U ("El disco todavía está girando: espera unos segundos y vuelve a intentarlo.");
        case E_IMAPI_RECORDER_MEDIA_WRITE_PROTECTED: return U ("El disco está protegido contra escritura o ya está cerrado.");
        case E_IMAPI_DF2DATA_MEDIA_NOT_BLANK:
        case E_IMAPI_DF2RAW_MEDIA_IS_NOT_BLANK:
        case E_IMAPI_DF2TAO_MEDIA_IS_NOT_BLANK: return U ("El disco no está vacío. Usa un CD-R nuevo (o borra el CD-RW desde el Explorador de Windows).");
        case E_IMAPI_DF2DATA_MEDIA_IS_NOT_SUPPORTED:
        case E_IMAPI_DF2RAW_MEDIA_IS_NOT_SUPPORTED:
        case E_IMAPI_DF2TAO_MEDIA_IS_NOT_SUPPORTED: return U ("Este tipo de disco no sirve (para un CD de audio hace falta un CD-R o CD-RW).");
        case E_IMAPI_DF2RAW_NOT_ENOUGH_SPACE:
        case E_IMAPI_DF2TAO_NOT_ENOUGH_SPACE:
        case IMAPI_E_IMAGE_SIZE_LIMIT: return U ("No cabe en el disco.");
        case E_IMAPI_RECORDER_LOCKED: return U ("Otro programa está usando la grabadora.");
        case E_IMAPI_LOSS_OF_STREAMING:
        case E_IMAPI_DF2DATA_STREAM_TOO_LARGE_FOR_CURRENT_MEDIA: return U ("La grabación se cortó (el equipo no dio los datos a tiempo o el disco es pequeño).");
        default: break;
    }
    return U ("Windows respondió con el código 0x") + juce::String::toHexString ((int) hr).toUpperCase() + ".";
}

/** La grabadora de la unidad pedida («E:»), o la primera si no se pide ninguna. */
bool openRecorder (const juce::String& drive, Com<IDiscRecorder2>& out, juce::String& error)
{
    Com<IDiscMaster2> master;
    if (FAILED (CoCreateInstance (__uuidof (MsftDiscMaster2), nullptr, CLSCTX_ALL, IID_PPV_ARGS (master.put()))))
    { error = U ("Windows no ofrece el servicio de grabación de discos (IMAPI2)."); return false; }
    VARIANT_BOOL supported = VARIANT_FALSE;
    master->get_IsSupportedEnvironment (&supported);
    LONG count = 0;
    master->get_Count (&count);
    if (supported == VARIANT_FALSE || count <= 0) { error = U ("No se encontró ninguna grabadora de CD/DVD."); return false; }
    const auto want = drive.trim().substring (0, 1).toUpperCase();
    for (LONG i = 0; i < count; ++i)
    {
        BSTR id = nullptr;
        if (FAILED (master->get_Item (i, &id))) continue;
        Com<IDiscRecorder2> rec;
        const bool made = SUCCEEDED (CoCreateInstance (__uuidof (MsftDiscRecorder2), nullptr, CLSCTX_ALL, IID_PPV_ARGS (rec.put())))
                          && SUCCEEDED (rec->InitializeDiscRecorder (id));
        SysFreeString (id);
        if (! made) continue;
        bool match = want.isEmpty();
        SAFEARRAY* paths = nullptr;
        if (! match && SUCCEEDED (rec->get_VolumePathNames (&paths)) && paths != nullptr)
        {
            LONG lo = 0, hi = -1;
            SafeArrayGetLBound (paths, 1, &lo); SafeArrayGetUBound (paths, 1, &hi);
            for (LONG k = lo; k <= hi && ! match; ++k)
            {
                VARIANT v; VariantInit (&v);
                if (SUCCEEDED (SafeArrayGetElement (paths, &k, &v)) && v.vt == VT_BSTR && v.bstrVal != nullptr)
                    match = juce::String (v.bstrVal).substring (0, 1).toUpperCase() == want;
                VariantClear (&v);
            }
            SafeArrayDestroy (paths);
        }
        if (match) { out.p = rec.p; rec.p = nullptr; return true; }
    }
    error = U ("La unidad ") + drive + U (" no es una grabadora.");
    return false;
}

/** Del WAV a audio de CD «crudo» (16 bits estéreo, sin cabecera), relleno hasta un sector entero (2352 bytes). */
bool rawPcm (const juce::File& wav, const juce::File& out)
{
    juce::AudioFormatManager fm; fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (wav));
    if (r == nullptr || (int) r->sampleRate != 44100) return false;
    out.deleteFile();
    juce::FileOutputStream os (out);
    if (! os.openedOk()) return false;
    const int block = 588 * 75;
    juce::AudioBuffer<float> buf (2, block);
    std::vector<juce::int16> inter ((size_t) block * 2);
    juce::int64 written = 0;
    for (juce::int64 pos = 0; pos < r->lengthInSamples; pos += block)
    {
        const int n = (int) juce::jmin ((juce::int64) block, r->lengthInSamples - pos);
        r->read (&buf, 0, n, pos, true, true);
        for (int i = 0; i < n; ++i)
            for (int c = 0; c < 2; ++c)
                inter[(size_t) i * 2 + (size_t) c] = (juce::int16) juce::jlimit (-32768, 32767, (int) std::lround (buf.getSample (juce::jmin (c, buf.getNumChannels() - 1), i) * 32767.0f));
        os.write (inter.data(), (size_t) n * 4);
        written += n;
    }
    const juce::int64 pad = (588 - written % 588) % 588;
    for (juce::int64 i = 0; i < pad; ++i) { const juce::int32 z = 0; os.write (&z, 4); }
    os.flush();
    return ! os.getStatus().failed();
}

bool streamOnFile (const juce::File& f, Com<IStream>& s)
{
    return SUCCEEDED (SHCreateStreamOnFileEx (f.getFullPathName().toWideCharPointer(), STGM_READ | STGM_SHARE_DENY_WRITE,
                                              FILE_ATTRIBUTE_NORMAL, FALSE, nullptr, s.put()));
}

// ---- Lectura del CD de audio con las órdenes normales de Windows para unidades de CD ------------------------------
// (IOCTL_CDROM_READ_TOC y IOCTL_CDROM_RAW_READ). Antes se usaba el lector de JUCE, que habla con la unidad por «SCSI
// pass-through» y además pide su dirección SCSI: muchas unidades (las USB y muchas SATA modernas) no la dan, y entonces
// JUCE no ve ninguna unidad, ni siquiera como administrador. Estas órdenes funcionan con cualquier unidad y sin ser
// administrador; son las que usan los reproductores de Windows.

constexpr int kSectorBytes = 2352;        // un sector de audio: 588 muestras estéreo de 16 bits
constexpr int kSectorsPerRead = 20;       // 47 KB por lectura (algunos controladores no aceptan más de 64 KB)

struct DriveHandle
{
    HANDLE h = INVALID_HANDLE_VALUE;
    DWORD lastError = 0;
    explicit DriveHandle (const juce::String& drive)
    {
        const juce::String path = "\\\\.\\" + drive.trim().substring (0, 1).toUpperCase() + ":";
        h = CreateFileW (path.toWideCharPointer(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) lastError = GetLastError();
    }
    ~DriveHandle() { if (h != INVALID_HANDLE_VALUE) CloseHandle (h); }
    DriveHandle (const DriveHandle&) = delete;
    DriveHandle& operator= (const DriveHandle&) = delete;
    bool ok() const { return h != INVALID_HANDLE_VALUE; }
};

juce::String windowsError (DWORD e)
{
    switch (e)
    {
        case ERROR_NOT_READY: return U ("la unidad no está lista (el disco todavía gira o no hay disco)");
        case ERROR_ACCESS_DENIED: return U ("Windows no deja leer la unidad (otro programa la tiene ocupada)");
        case ERROR_SHARING_VIOLATION: return U ("otro programa está usando la unidad");
        case ERROR_INVALID_FUNCTION:
        case ERROR_NOT_SUPPORTED: return U ("la unidad no acepta la lectura de audio directa");
        case ERROR_CRC: return U ("error de lectura del disco (rayado o sucio)");
        default: break;
    }
    return U ("código de Windows ") + juce::String ((int) e);
}

/** Índice completo del disco: pistas (LBA), si cada una es de audio, y dónde acaba el disco. */
struct RawToc
{
    std::vector<int> lba;          // sector de inicio de cada pista
    std::vector<bool> audio;
    int leadout = 0;               // final del disco
};

bool readRawToc (HANDLE h, RawToc& out, juce::String& error)
{
    CDROM_TOC t {};
    DWORD bytes = 0;
    if (! DeviceIoControl (h, IOCTL_CDROM_READ_TOC, nullptr, 0, &t, sizeof (t), &bytes, nullptr))
    { error = U ("No se pudo leer el índice del CD: ") + windowsError (GetLastError()) + "."; return false; }
    const int n = (int) t.LastTrack - (int) t.FirstTrack + 1;
    if (n <= 0 || n >= MAXIMUM_NUMBER_TRACKS) { error = U ("El índice del CD está vacío."); return false; }
    auto lbaOf = [] (const TRACK_DATA& d)   // dirección en minutos:segundos:sectores → sector (sin los 2 s iniciales)
    { return ((int) d.Address[1] * 60 + (int) d.Address[2]) * 75 + (int) d.Address[3] - 150; };
    out = {};
    for (int i = 0; i < n; ++i)
    {
        out.lba.push_back (lbaOf (t.TrackData[i]));
        out.audio.push_back ((t.TrackData[i].Control & 0x04) == 0);
    }
    out.leadout = lbaOf (t.TrackData[n]);   // la entrada que sigue a la última pista es el final del disco
    return true;
}

bool tocFromRaw (const RawToc& raw, cdrip::Toc& toc, juce::String& error)
{
    int audio = 0;
    while (audio < (int) raw.lba.size() && raw.audio[(size_t) audio]) ++audio;   // los CD «enhanced» llevan datos al final
    if (audio == 0) { error = U ("Este CD no tiene pistas de audio (es un CD de datos: cópialo como cualquier carpeta)."); return false; }
    toc = {};
    toc.first = 1;
    for (int i = 0; i < audio; ++i) toc.start.push_back (raw.lba[(size_t) i]);
    toc.leadout = audio < (int) raw.lba.size() ? raw.lba[(size_t) audio] - 11400   // entre el audio y la sesión de datos hay 152 s
                                               : raw.leadout;
    toc.last = audio;
    if (! toc.valid()) { error = U ("El índice del CD no es válido."); return false; }
    return true;
}

/** Lee 'count' sectores de audio a partir de 'lba'. Si la lectura grande falla, prueba sector a sector
    (los que no se pueden leer quedan en silencio y se cuentan en 'bad'). */
void readSectors (HANDLE h, int lba, int count, juce::int16* dest, int& bad)
{
    auto rawRead = [h] (int from, int n, void* buf) -> bool
    {
        RAW_READ_INFO info {};
        info.DiskOffset.QuadPart = (LONGLONG) from * 2048;   // la orden pide la posición en «sectores de datos» de 2048 bytes
        info.SectorCount = (ULONG) n;
        info.TrackMode = CDDA;
        DWORD bytes = 0;
        for (int attempt = 0; attempt < 3; ++attempt)
            if (DeviceIoControl (h, IOCTL_CDROM_RAW_READ, &info, sizeof (info), buf, (DWORD) (n * kSectorBytes), &bytes, nullptr)
                && bytes >= (DWORD) (n * kSectorBytes))
                return true;
        return false;
    };
    if (rawRead (lba, count, dest)) return;
    for (int i = 0; i < count; ++i)
    {
        auto* p = dest + (size_t) i * (kSectorBytes / 2);
        if (! rawRead (lba + i, 1, p)) { std::fill (p, p + kSectorBytes / 2, (juce::int16) 0); ++bad; }
    }
}

/** La unidad pedida, o si no se pide ninguna, la primera que tenga un CD de audio. */
juce::String pickDrive (const juce::String& drive)
{
    if (drive.trim().isNotEmpty()) return drive.trim().substring (0, 2);
    for (const auto& d : drives())
    {
        DriveHandle dh (d);
        RawToc raw; juce::String e;
        if (dh.ok() && readRawToc (dh.h, raw, e)) return d;
    }
    const auto all = drives();
    return all.isEmpty() ? juce::String() : all[0];
}
} // namespace

juce::StringArray drives()
{
    juce::StringArray out;
    const DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26; ++i)
    {
        if ((mask & (1u << i)) == 0) continue;
        const juce::String root = juce::String::charToString ((juce::juce_wchar) ('A' + i)) + ":\\";
        if (GetDriveTypeW (root.toWideCharPointer()) == DRIVE_CDROM) out.add (root.dropLastCharacters (1));
    }
    return out;
}

bool readToc (const juce::String& drive, cdrip::Toc& toc, juce::String& error)
{
    const auto d = pickDrive (drive);
    if (d.isEmpty()) { error = U ("Este equipo no tiene ninguna unidad de CD/DVD."); return false; }
    DriveHandle dh (d);
    if (! dh.ok()) { error = U ("No se pudo abrir la unidad ") + d + ": " + windowsError (dh.lastError) + "."; return false; }
    RawToc raw;
    if (! readRawToc (dh.h, raw, error)) return false;
    return tocFromRaw (raw, toc, error);
}

bool readTrack (const juce::String& drive, const cdrip::Toc& toc, int track, int offsetSamples, const juce::File& wav,
                std::function<void (float)> progress, std::function<bool()> cancelled, int& unreadable, juce::String& error)
{
    unreadable = 0;
    const auto d = pickDrive (drive);
    DriveHandle dh (d);
    if (! dh.ok()) { error = U ("No se pudo abrir el CD (¿lo sacaste?): ") + windowsError (dh.lastError) + "."; return false; }
    RawToc raw;
    if (! readRawToc (dh.h, raw, error)) return false;
    const juce::int64 start = (juce::int64) toc.start[(size_t) track] * 588 + offsetSamples;
    const juce::int64 length = (juce::int64) toc.sectors (track) * 588;
    wav.deleteFile();
    std::unique_ptr<juce::FileOutputStream> os (wav.createOutputStream());
    juce::WavAudioFormat wf;
    std::unique_ptr<juce::AudioFormatWriter> w (os != nullptr ? wf.createWriterFor (os.get(), 44100.0, 2, 16, {}, 0) : nullptr);
    if (w == nullptr) { error = U ("No se pudo crear el archivo temporal."); return false; }
    os.release();

    // se lee por sectores enteros; el desplazamiento del lector hace que una pista empiece a mitad de sector
    std::vector<juce::int16> sectors ((size_t) (kSectorsPerRead + 1) * (kSectorBytes / 2));
    std::vector<int> l ((size_t) (kSectorsPerRead * 588)), r ((size_t) (kSectorsPerRead * 588));
    for (juce::int64 done = 0; done < length;)
    {
        if (cancelled && cancelled()) { w.reset(); wav.deleteFile(); error = "Cancelado"; return false; }
        const int n = (int) juce::jmin ((juce::int64) kSectorsPerRead * 588, length - done);
        const juce::int64 pos = start + done;                       // primera muestra que se quiere
        const juce::int64 firstSector = pos >= 0 ? pos / 588 : -((-pos + 587) / 588);
        const int skip = (int) (pos - firstSector * 588);           // muestras sobrantes al principio del primer sector
        const int count = (skip + n + 587) / 588;                   // sectores que hacen falta
        std::fill (sectors.begin(), sectors.end(), (juce::int16) 0);
        // solo se lee lo que existe en el disco; antes del principio o después del final, silencio
        const juce::int64 a = juce::jmax ((juce::int64) 0, firstSector), b = juce::jmin ((juce::int64) raw.leadout, firstSector + count);
        if (b > a)
        {
            int bad = 0;
            readSectors (dh.h, (int) a, (int) (b - a), sectors.data() + (size_t) (a - firstSector) * (kSectorBytes / 2), bad);
            unreadable += bad;
        }
        for (int i = 0; i < n; ++i)
        {
            // WAV de 16 bits: JUCE espera enteros de 32 bits alineados arriba
            l[(size_t) i] = (int) sectors[(size_t) (skip + i) * 2] << 16;
            r[(size_t) i] = (int) sectors[(size_t) (skip + i) * 2 + 1] << 16;
        }
        const int* out[3] = { l.data(), r.data(), nullptr };
        if (! w->write (out, n)) { error = U ("No se pudo escribir el archivo temporal (¿disco lleno?)."); return false; }
        done += n;
        if (progress) progress ((float) ((double) done / (double) length));
    }
    return true;
}

static bool trayControl (const juce::String& drive, DWORD code)
{
    auto d = drive.trim();
    if (d.isEmpty()) { const auto all = drives(); if (all.isEmpty()) return false; d = all[0]; }
    const juce::String path = "\\\\.\\" + d.substring (0, 1) + ":";
    HANDLE h = CreateFileW (path.toWideCharPointer(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD bytes = 0;
    const BOOL ok = DeviceIoControl (h, code, nullptr, 0, nullptr, 0, &bytes, nullptr);
    CloseHandle (h);
    return ok != FALSE;
}

bool closeTray (const juce::String& drive) { return trayControl (drive, IOCTL_STORAGE_LOAD_MEDIA); }

bool eject (const juce::String& drive)
{
    auto d = drive.trim();
    if (d.isEmpty()) { const auto all = drives(); if (all.isEmpty()) return false; d = all[0]; }
    const juce::String path = "\\\\.\\" + d.substring (0, 1) + ":";
    HANDLE h = CreateFileW (path.toWideCharPointer(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD bytes = 0;
    const BOOL ok = DeviceIoControl (h, IOCTL_STORAGE_EJECT_MEDIA, nullptr, 0, nullptr, 0, &bytes, nullptr);
    CloseHandle (h);
    return ok != FALSE;
}

bool burnAudio (const juce::String& drive, const juce::StringArray& wavs, Progress progress, juce::String& error)
{
    ComInit com;
    Com<IDiscRecorder2> rec;
    if (! openRecorder (drive, rec, error)) return false;
    // audio «crudo» de cada pista
    const auto tmp = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tornadj-cd-crudo");
    tmp.deleteRecursively(); tmp.createDirectory();
    const juce::ScopeGuard cleanup { [tmp] { tmp.deleteRecursively(); } };
    juce::Array<juce::File> raws;
    for (int i = 0; i < wavs.size(); ++i)
    {
        if (progress) progress (U ("Preparando la pista ") + juce::String (i + 1) + "/" + juce::String (wavs.size()) + U ("…"));
        const auto f = tmp.getChildFile (juce::String (i + 1) + ".pcm");
        if (! rawPcm (juce::File (wavs[i]), f)) { error = U ("No se pudo preparar la pista ") + juce::String (i + 1) + "."; return false; }
        raws.add (f);
    }
    const Bstr client ("TornaDJ");
    // 1) sin silencios entre pistas (disco entero de una vez, como «-dao» en Linux)
    {
        Com<IDiscFormat2RawCD> raw;
        VARIANT_BOOL ok = VARIANT_FALSE;
        if (SUCCEEDED (CoCreateInstance (__uuidof (MsftDiscFormat2RawCD), nullptr, CLSCTX_ALL, IID_PPV_ARGS (raw.put())))
            && SUCCEEDED (raw->IsRecorderSupported (rec.get(), &ok)) && ok != VARIANT_FALSE)
        {
            Com<IRawCDImageCreator> image;
            if (FAILED (CoCreateInstance (__uuidof (MsftRawCDImageCreator), nullptr, CLSCTX_ALL, IID_PPV_ARGS (image.put()))))
            { error = U ("Windows no ofrece la creación de CD de audio (IMAPI2)."); return false; }
            image->put_ResultingImageType (IMAPI_FORMAT2_RAW_CD_SUBCODE_IS_RAW);
            for (auto& f : raws)
            {
                Com<IStream> s;
                LONG index = 0;
                if (! streamOnFile (f, s)) { error = U ("No se pudo leer una pista preparada."); return false; }
                const HRESULT hr = image->AddTrack (IMAPI_CD_SECTOR_AUDIO, s.get(), &index);
                if (FAILED (hr)) { error = U ("No se pudo añadir una pista: ") + explain (hr); return false; }
            }
            Com<IStream> result;
            HRESULT hr = image->CreateResultImage (result.put());
            if (FAILED (hr)) { error = U ("No se pudo armar el disco: ") + explain (hr); return false; }
            raw->put_Recorder (rec.get());
            raw->put_ClientName (client);
            hr = raw->PrepareMedia();
            if (FAILED (hr)) { error = explain (hr); return false; }
            raw->put_RequestedSectorType (IMAPI_FORMAT2_RAW_CD_SUBCODE_IS_RAW);
            if (progress) progress (U ("Grabando el CD de audio (unos minutos; no saques el disco)…"));
            hr = raw->WriteMedia (result.get());
            raw->ReleaseMedia();
            if (FAILED (hr)) { error = U ("La grabación falló: ") + explain (hr); return false; }
            rec->EjectMedia();
            return true;
        }
    }
    // 2) grabadoras que no lo permiten: pista a pista (con la pausa normal de 2 s entre canciones)
    Com<IDiscFormat2TrackAtOnce> tao;
    if (FAILED (CoCreateInstance (__uuidof (MsftDiscFormat2TrackAtOnce), nullptr, CLSCTX_ALL, IID_PPV_ARGS (tao.put()))))
    { error = U ("Windows no ofrece la grabación de CD de audio (IMAPI2)."); return false; }
    tao->put_Recorder (rec.get());
    tao->put_ClientName (client);
    HRESULT hr = tao->PrepareMedia();
    if (FAILED (hr)) { error = explain (hr); return false; }
    for (int i = 0; i < raws.size(); ++i)
    {
        if (progress) progress (U ("Grabando la pista ") + juce::String (i + 1) + "/" + juce::String (raws.size()) + U (" (no saques el disco)…"));
        Com<IStream> s;
        if (! streamOnFile (raws[i], s)) { tao->ReleaseMedia(); error = U ("No se pudo leer una pista preparada."); return false; }
        hr = tao->AddAudioTrack (s.get());
        if (FAILED (hr)) { tao->ReleaseMedia(); error = U ("La grabación falló en la pista ") + juce::String (i + 1) + ": " + explain (hr); return false; }
    }
    hr = tao->ReleaseMedia();
    if (FAILED (hr)) { error = U ("No se pudo cerrar el disco: ") + explain (hr); return false; }
    rec->EjectMedia();
    return true;
}

bool burnData (const juce::String& drive, const juce::String& volumeName,
               const std::vector<std::pair<juce::File, juce::String>>& files, Progress progress, juce::String& error)
{
    ComInit com;
    Com<IDiscRecorder2> rec;
    if (! openRecorder (drive, rec, error)) return false;
    Com<IDiscFormat2Data> data;
    if (FAILED (CoCreateInstance (__uuidof (MsftDiscFormat2Data), nullptr, CLSCTX_ALL, IID_PPV_ARGS (data.put()))))
    { error = U ("Windows no ofrece la grabación de discos de datos (IMAPI2)."); return false; }
    VARIANT_BOOL ok = VARIANT_FALSE;
    data->IsRecorderSupported (rec.get(), &ok);
    if (ok == VARIANT_FALSE) { error = U ("Esta unidad no puede grabar discos de datos."); return false; }
    ok = VARIANT_FALSE;
    data->IsCurrentMediaSupported (rec.get(), &ok);
    if (ok == VARIANT_FALSE) { error = U ("No hay un disco grabable en la unidad (mete un CD-R/RW o DVD±R vacío)."); return false; }
    const Bstr client ("TornaDJ");
    data->put_Recorder (rec.get());
    data->put_ClientName (client);
    Com<IFileSystemImage> fs;
    if (FAILED (CoCreateInstance (__uuidof (MsftFileSystemImage), nullptr, CLSCTX_ALL, IID_PPV_ARGS (fs.put()))))
    { error = U ("Windows no ofrece la creación de discos de datos (IMAPI2FS)."); return false; }
    fs->ChooseImageDefaults (rec.get());
    // ISO 9660 + Joliet (coches y equipos de sonido) + UDF (nombres largos en los equipos modernos)
    fs->put_FileSystemsToCreate ((FsiFileSystems) (FsiFileSystemISO9660 | FsiFileSystemJoliet | FsiFileSystemUDF));
    { const Bstr vol (volumeName.isEmpty() ? juce::String ("TORNADJ") : volumeName.substring (0, 16)); fs->put_VolumeName (vol); }
    Com<IFsiDirectoryItem> root;
    if (FAILED (fs->get_Root (root.put()))) { error = U ("No se pudo preparar el disco."); return false; }
    int k = 0;
    for (auto& [file, name] : files)
    {
        ++k;
        if (progress) progress (U ("Añadiendo ") + juce::String (k) + "/" + juce::String ((int) files.size()) + U ("…"));
        Com<IStream> s;
        if (! streamOnFile (file, s)) continue;
        // Joliet admite 64 letras por nombre: se acorta conservando la extensión
        auto nm = name;
        if (nm.length() > 60) nm = nm.substring (0, 60 - file.getFileExtension().length()).trimEnd() + file.getFileExtension();
        const Bstr b (nm);
        const HRESULT hr = root->AddFile (b, s.get());
        if (FAILED (hr)) { error = U ("No se pudo añadir «") + name + U ("»: ") + explain (hr); return false; }
    }
    Com<IFileSystemImageResult> result;
    HRESULT hr = fs->CreateResultImage (result.put());
    if (FAILED (hr)) { error = U ("No se pudo armar el disco: ") + explain (hr); return false; }
    Com<IStream> image;
    if (FAILED (result->get_ImageStream (image.put()))) { error = U ("No se pudo armar el disco."); return false; }
    if (progress) progress (U ("Grabando el disco (unos minutos; no lo saques)…"));
    hr = data->Write (image.get());
    if (FAILED (hr)) { error = U ("La grabación falló: ") + explain (hr); return false; }
    rec->EjectMedia();
    return true;
}
} // namespace torna::wincd

#else
namespace torna::wincd
{
juce::StringArray drives() { return {}; }
bool readToc (const juce::String&, cdrip::Toc&, juce::String& e) { e = "solo en Windows"; return false; }
bool readTrack (const juce::String&, const cdrip::Toc&, int, int, const juce::File&, std::function<void (float)>, std::function<bool()>, int&, juce::String& e)
{ e = "solo en Windows"; return false; }
bool eject (const juce::String&) { return false; }
bool closeTray (const juce::String&) { return false; }
bool burnAudio (const juce::String&, const juce::StringArray&, Progress, juce::String& e) { e = "solo en Windows"; return false; }
bool burnData (const juce::String&, const juce::String&, const std::vector<std::pair<juce::File, juce::String>>&, Progress, juce::String& e)
{ e = "solo en Windows"; return false; }
} // namespace torna::wincd
#endif
