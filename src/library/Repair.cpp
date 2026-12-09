// TornaDJ — «Intentar reparar» desde la salud de las canciones. AGPLv3.
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Repair.h"
#include "Processed.h"
#include "engine/Analyzer.h"
#include "engine/FFmpeg.h"
#include "engine/ToneEq.h"

namespace torna::repair
{
namespace { juce::String U (const char* s) { return juce::String::fromUTF8 (s); } }

Plan plan (const health::Report& r, const LibEntry& e)
{
    Plan p;
    auto addCan = [&p] (const juce::String& s) { p.can.addIfNotAlreadyThere (s); };
    auto addCannot = [&p] (const juce::String& s) { p.cannot.addIfNotAlreadyThere (s); };
    for (const auto& i : r.issues)
    {
        switch (i.kind)
        {
            case health::Issue::Clicks:
                p.declick = true;
                if (i.severity >= 2) { p.decrackle = true; p.clickSens = 60; }
                addCan (U ("Quitar los chasquidos") + (i.severity >= 2 ? U (" y el crepitado") : juce::String()));
                break;
            case health::Issue::Clipping:
                p.declip = true;
                addCan (U ("Reconstruir los picos saturados (ayuda si la saturación es leve; si es fuerte, mejora poco)"));
                break;
            case health::Issue::DcOffset:
                p.dc = true;
                addCan (U ("Quitar el desvío de corriente continua (ya se corregía al sonar; así queda corregido en el archivo)"));
                break;
            case health::Issue::ChannelInverted:
                p.invertRight = true;
                addCan (U ("Dar la vuelta al canal invertido (deja de sonar hueco)"));
                break;
            case health::Issue::ChannelMute:
                p.fillSilentChannel = true;
                addCan (U ("Copiar el canal que suena al que no suena (queda en mono, pero se oye por los dos lados)"));
                break;
            case health::Issue::Mojibake:
                p.tags = true;
                addCan (U ("Corregir las letras dañadas del título, artista, álbum y género"));
                break;
            case health::Issue::Decode:
                addCannot (U ("Errores al leer el archivo: el trozo dañado no se puede recuperar. Usa otra copia o apártala en «Para cambiar»."));
                break;
            case health::Issue::Truncated:
                addCannot (U ("Le falta el final: lo que no se descargó no existe. Hay que conseguirla otra vez."));
                break;
            case health::Issue::Dropout:
                addCannot (U ("Tiene cortes de silencio: falta sonido que no se puede inventar. Usa otra copia."));
                break;
            case health::Issue::LevelDrop:
                addCannot (U ("Bajones bruscos de volumen: pueden ser de la grabación o de la música; escúchalos antes de decidir."));
                break;
            case health::Issue::Skips:
                addCannot (U ("Salta como un CD rayado: los trozos repetidos sustituyen a la música que faltó. Hay que ripearla o conseguirla otra vez."));
                break;
            case health::Issue::LowQuality:
            case health::Issue::FakeLossless:
            case health::Issue::LowRate:
                addCannot (U ("Calidad baja de origen: los agudos que se perdieron al comprimir ya no existen (ningún programa los recupera). Busca una copia mejor."));
                break;
            case health::Issue::Changed:
                addCannot (U ("El archivo cambió solo (disco o memoria con fallos): recupéralo de tu copia de seguridad y revisa ese disco."));
                break;
            case health::Issue::Metadata:
                addCannot (U ("Datos incompletos: usa «Identificar…» para completarlos desde Internet."));
                break;
            case health::Issue::VideoHeavy:
            case health::Issue::VideoLowRes:
                addCannot (i.kind == health::Issue::VideoHeavy ? U ("Vídeo pesado: usa «Preparar a 720p».")
                                                               : U ("Vídeo de poca resolución: no se puede mejorar; busca una versión mejor."));
                break;
            default: break;
        }
    }
    // a veces el informe guardado no trae el aviso de letras (es solo un aviso): se mira en los datos
    if (! p.tags && fixedTags (e).size() > 0)
    {
        p.tags = true;
        addCan (U ("Corregir las letras dañadas del título, artista, álbum y género"));
    }
    return p;
}

restore::Settings settingsFor (const Plan& p)
{
    restore::Settings s;
    s.dc = p.dc;                  // solo si hace falta: lo que no tiene problema no se toca
    s.declick = p.declick || p.decrackle;
    s.clickSens = p.clickSens;
    s.decrackle = p.decrackle;
    s.crackle = p.crackle;
    s.declip = p.declip;
    s.clipLevel = 0;
    s.hum = s.rumble = s.denoise = s.wowFlutter = false;
    s.mono = 0;
    s.normalize = false;          // la canción conserva su volumen
    s.limiter = false;            // un limitador aplastaría los picos que se acaban de reconstruir
    return s;
}

bool apply (juce::AudioBuffer<float>& audio, double sr, const Plan& p, restore::Report& rep,
            juce::AudioBuffer<float>* removed, restore::Progress progress, restore::Cancel cancel)
{
    if (audio.getNumChannels() == 1)
    {
        juce::AudioBuffer<float> st (2, audio.getNumSamples());
        st.copyFrom (0, 0, audio, 0, 0, audio.getNumSamples());
        st.copyFrom (1, 0, audio, 0, 0, audio.getNumSamples());
        audio = std::move (st);
    }
    const int n = audio.getNumSamples();
    juce::AudioBuffer<float> before;
    if (removed != nullptr) before.makeCopyOf (audio);
    if (p.invertRight && audio.getNumChannels() > 1)
    {
        audio.applyGain (1, 0, n, -1.0f);
        rep.notes.add (U ("Canal derecho invertido de nuevo"));
    }
    if (p.fillSilentChannel && audio.getNumChannels() > 1)
    {
        const float l = audio.getRMSLevel (0, 0, n), r = audio.getRMSLevel (1, 0, n);
        const int src = l >= r ? 0 : 1;
        audio.copyFrom (1 - src, 0, audio, src, 0, n);
        rep.notes.add (src == 0 ? U ("El canal izquierdo se copió al derecho") : U ("El canal derecho se copió al izquierdo"));
    }
    auto s = settingsFor (p);
    restore::Report r2;
    // «lo quitado» lo calcula el taller solo con sus pasos; aquí se mide contra el original completo
    if (! restore::process (audio, sr, s, r2, nullptr, std::move (progress), std::move (cancel))) return false;
    r2.notes.addArray (rep.notes, 0);
    rep = r2;
    // los picos reconstruidos pueden pasar de 0 dB: se baja el volumen lo justo (sin limitador)
    const float tp = tone::truePeakDb (audio, sr);
    if (tp > -1.0f)
    {
        const float g = juce::Decibels::decibelsToGain (-1.0f - tp);
        audio.applyGain (g);
        rep.notes.add (U ("Volumen bajado ") + juce::String (-1.0f - tp, 1) + U (" dB para que los picos reconstruidos no saturen"));
    }
    if (removed != nullptr)
    {
        // lo quitado = original − reparada (con el mismo volumen; si se invirtió o copió un canal no tiene sentido)
        removed->setSize (2, n);
        removed->clear();
        if (! p.invertRight && ! p.fillSilentChannel && audio.getNumSamples() == n)
        {
            const float g = tp > -1.0f ? juce::Decibels::decibelsToGain (-1.0f - tp) : 1.0f;
            for (int c = 0; c < 2; ++c)
            {
                const auto* a = before.getReadPointer (juce::jmin (c, before.getNumChannels() - 1));
                const auto* b = audio.getReadPointer (c);
                auto* d = removed->getWritePointer (c);
                for (int i = 0; i < n; ++i) d[i] = a[i] * g - b[i];
            }
        }
    }
    return true;
}

juce::StringPairArray fixedTags (const LibEntry& e)
{
    juce::StringPairArray t;
    auto fix = [&t] (const juce::String& v, const char* key)
    {
        if (! health::looksMojibake (v)) return;
        const auto f = health::fixMojibake (v);
        if (f != v) t.set (key, f);
    };
    fix (e.title, "title"); fix (e.artist, "artist"); fix (e.album, "album"); fix (e.genre, "genre");
    return t;
}

juce::File destinationFor (const juce::File& source)
{
    const auto ext = processed::extensionFor (source, processed::Format::SameAsOriginal);
    auto base = source.getFileNameWithoutExtension();
    if (base.endsWith (U (" (reparada)"))) base = base.dropLastCharacters (11);
    auto d = source.getSiblingFile (base + U (" (reparada)") + ext);
    for (int i = 2; d.exists(); ++i) d = source.getSiblingFile (base + U (" (reparada ") + juce::String (i) + ")" + ext);
    return d;
}

juce::File originalsFolder() { return Library::dataDirectory().getChildFile (U ("originales antes de reparar")); }

namespace
{
juce::File recordsFile() { return originalsFolder().getChildFile ("reparadas.json"); }
juce::CriticalSection recLock;

void saveRecords (const std::vector<Record>& v)
{
    juce::Array<juce::var> arr;
    for (const auto& r : v)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("o", r.original); o->setProperty ("b", r.backup); o->setProperty ("r", r.repaired); o->setProperty ("w", r.when);
        arr.add (juce::var (o));
    }
    originalsFolder().createDirectory();
    recordsFile().replaceWithText (juce::JSON::toString (juce::var (arr)));
}

void applyTagsToEntry (LibEntry& e, const juce::StringPairArray& t)
{
    if (t.containsKey ("title")) e.title = t["title"];
    if (t.containsKey ("artist")) e.artist = t["artist"];
    if (t.containsKey ("album")) e.album = t["album"];
    if (t.containsKey ("genre")) e.genre = t["genre"];
}

/** Después de cambiar el archivo, la salud y la huella hay que volver a medirlas. */
void markForRecheck (Library& lib, const juce::String& path, const juce::StringPairArray& tags)
{
    LibEntry e;
    if (! lib.lookupFast (path, e)) return;
    applyTagsToEntry (e, tags);
    e.health = -1; e.healthInfo = {}; e.healthOk = false;
    e.checksum = {}; e.checksumSize = 0; e.checksumMtime = 0;
    lib.store (e);
}
} // namespace

std::vector<Record> records()
{
    const juce::ScopedLock sl (recLock);
    std::vector<Record> out;
    const auto v = juce::JSON::parse (recordsFile());
    if (auto* a = v.getArray())
        for (const auto& o : *a)
            out.push_back ({ o["o"].toString(), o["b"].toString(), o["r"].toString(), (juce::int64) o["w"] });
    return out;
}

bool findRecord (const juce::String& repairedPath, Record& out)
{
    for (const auto& r : records()) if (r.repaired == repairedPath) { out = r; return true; }
    return false;
}

bool commit (Library& lib, const LibEntry& e, const Plan& p, const juce::AudioBuffer<float>& repaired, double sr,
             juce::String& newPath, juce::String& error)
{
    const juce::File src (e.path);
    if (! src.existsAsFile()) { error = U ("el archivo ya no existe"); return false; }
    const auto tags = p.tags ? fixedTags (e) : juce::StringPairArray();
    if (! p.audio())
    {
        // solo etiquetas: en el mismo archivo (el sonido no se toca)
        if (tags.size() == 0) { error = U ("no hay nada que reparar"); return false; }
        if (! ffmpeg::available() || ! ffmpeg::writeTags (src, tags, error))
        {
            if (error.isEmpty()) error = U ("hace falta FFmpeg para escribir las etiquetas");
            return false;
        }
        LibEntry ne = e;
        applyTagsToEntry (ne, tags);
        lib.store (ne);
        newPath = e.path;
        return true;
    }
    const auto dest = destinationFor (src);
    if (! processed::write (repaired, sr, src, dest, error)) return false;
    if (tags.size() > 0)
    {
        juce::String tagErr;
        if (ffmpeg::available()) ffmpeg::writeTags (dest, tags, tagErr);
    }
    // el original se aparta (no se borra) fuera de las carpetas de música, para que no vuelva a entrar
    auto folder = originalsFolder();
    folder.createDirectory();
    auto backup = folder.getChildFile (src.getFileName());
    for (int i = 2; backup.exists(); ++i)
        backup = folder.getChildFile (src.getFileNameWithoutExtension() + " (" + juce::String (i) + ")" + src.getFileExtension());
    if (! src.moveFileTo (backup))
    {
        // (en Windows falla si otro programa lo tiene abierto: entonces no se cambia nada)
        dest.deleteFile();
        error = U ("no se pudo apartar el original (¿permisos o disco lleno?); no se cambió nada");
        return false;
    }
    // la cubierta suelta («canción.jpg») sigue sirviendo para la reparada
    const auto cover = src.withFileExtension (".jpg");
    if (cover.existsAsFile() && ! dest.withFileExtension (".jpg").exists()) cover.copyFileTo (dest.withFileExtension (".jpg"));

    lib.replacePath (e.path, dest.getFullPathName());
    markForRecheck (lib, dest.getFullPathName(), tags);
    {
        const juce::ScopedLock sl (recLock);
        auto all = records();
        all.push_back ({ e.path, backup.getFullPathName(), dest.getFullPathName(), juce::Time::currentTimeMillis() });
        saveRecords (all);
    }
    newPath = dest.getFullPathName();
    return true;
}

bool repairFile (Library& lib, const LibEntry& e, const Plan& p, juce::String& newPath, juce::String& error,
                 restore::Report* rep, const std::atomic<bool>* cancel)
{
    if (! p.any()) { error = U ("no tiene nada que se pueda reparar"); return false; }
    juce::AudioBuffer<float> audio; double sr = 0;
    if (p.audio())
    {
        juce::AudioFormatManager formats; formats.registerBasicFormats();
        if (! analyzer::decodeFile (formats, juce::File (e.path), audio, sr, error, cancel)) return false;
        restore::Report r;
        auto cancelFn = [cancel] { return cancel != nullptr && cancel->load(); };
        if (! apply (audio, sr, p, r, nullptr, {}, cancelFn)) { error = U ("cancelada"); return false; }
        if (rep != nullptr) *rep = r;
    }
    return commit (lib, e, p, audio, sr, newPath, error);
}

bool undo (Library& lib, const juce::String& repairedPath, juce::String& restoredPath, juce::String& error)
{
    Record r;
    if (! findRecord (repairedPath, r)) { error = U ("no se encontró el original de esta canción"); return false; }
    const juce::File backup (r.backup), original (r.original), rep (r.repaired);
    if (! backup.existsAsFile()) { error = U ("el original apartado ya no está en ") + backup.getParentDirectory().getFullPathName(); return false; }
    auto target = original;
    for (int i = 2; target.exists(); ++i)
        target = original.getSiblingFile (original.getFileNameWithoutExtension() + " (" + juce::String (i) + ")" + original.getFileExtension());
    target.getParentDirectory().createDirectory();
    if (! backup.moveFileTo (target))
    { error = U ("no se pudo devolver el original a su carpeta"); return false; }
    lib.replacePath (repairedPath, target.getFullPathName());
    markForRecheck (lib, target.getFullPathName(), {});
    // la reparada va a la papelera; si el sistema no tiene papelera (sin escritorio, carpeta Trash sin crear)
    // se borra, para que no quede repetida junto al original devuelto (es un archivo que hizo TornaDJ)
    if (rep.existsAsFile() && ! rep.moveToTrash()) rep.deleteFile();
    {
        const juce::ScopedLock sl (recLock);
        auto all = records();
        all.erase (std::remove_if (all.begin(), all.end(), [&] (const Record& x) { return x.repaired == repairedPath; }), all.end());
        saveRecords (all);
    }
    restoredPath = target.getFullPathName();
    return true;
}
} // namespace torna::repair
