// TornaDJ — papelera del sistema
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Trash.h"
#include "engine/Platform.h"

namespace torna::trash
{
static juce::String U (const char* s) { return juce::String::fromUTF8 (s); }

juce::Array<juce::File> companions (const juce::File& song, const juce::StringArray& alsoGoing)
{
    juce::Array<juce::File> out;
    const auto dir = song.getParentDirectory();
    const auto base = song.getFileNameWithoutExtension();
    // ¿otra canción con el mismo nombre que se queda? entonces portada y letra son también suyas
    for (const auto& f : dir.findChildFiles (juce::File::findFiles, false, base + ".*"))
    {
        if (f == song || f.getFileNameWithoutExtension() != base) continue;
        const auto ext = f.getFileExtension().toLowerCase();
        static const juce::StringArray audio { ".mp3", ".flac", ".wav", ".ogg", ".opus", ".m4a", ".aac", ".wma", ".aif", ".aiff", ".mp4", ".mkv", ".webm", ".avi", ".mov", ".m4v", ".mpg", ".cdg" };
        if (audio.contains (ext) && ! alsoGoing.contains (f.getFullPathName())) return out;
    }
    for (auto* ext : { ".jpg", ".jpeg", ".png", ".lrc", ".cue" })
        if (const auto c = song.withFileExtension (ext); c.existsAsFile()) out.add (c);
    if (const auto lic = song.withFileExtension ("licencia.txt"); lic.existsAsFile()) out.add (lic);
    return out;
}

bool hasTrash (const juce::File& f)
{
   #if JUCE_WINDOWS
    if (f.getFullPathName().startsWith ("\\\\")) return false;   // \\servidor\carpeta: unidad de red
    return f.isOnHardDisk();                                     // no es USB, tarjeta, CD ni red
   #else
    juce::ignoreUnused (f);
    return true;
   #endif
}

#if ! JUCE_WINDOWS
// «Path=» de la ficha .trashinfo: la ruta con los caracteres raros escritos como %XX (la «/» se queda)
static juce::String percentEncode (const juce::String& path)
{
    juce::String out;
    const char* hex = "0123456789ABCDEF";
    for (const char* p = path.toRawUTF8(); *p != 0; ++p)
    {
        const auto c = (unsigned char) *p;
        if (juce::CharacterFunctions::isLetterOrDigit ((char) c) && c < 128) out << (char) c;
        else if (c == '/' || c == '-' || c == '_' || c == '.' || c == '~') out << (char) c;
        else out << '%' << hex[c >> 4] << hex[c & 15];
    }
    return out;
}

// papelera estándar del escritorio (freedesktop.org) en tu carpeta personal
static bool homeTrash (const juce::File& f, juce::String& error)
{
    auto data = juce::SystemStats::getEnvironmentVariable ("XDG_DATA_HOME", {});
    const juce::File base = data.isNotEmpty() && juce::File::isAbsolutePath (data) ? juce::File (data)
                                                                                    : juce::File ("~/.local/share");
    const auto trash = base.getChildFile ("Trash");
    const auto files = trash.getChildFile ("files"), info = trash.getChildFile ("info");
    if (! files.createDirectory() || ! info.createDirectory()) { error = U ("no se pudo crear la papelera en ") + trash.getFullPathName(); return false; }
    auto name = f.getFileName();
    for (int i = 2; files.getChildFile (name).exists() || info.getChildFile (name + ".trashinfo").exists(); ++i)
        name = f.getFileNameWithoutExtension() + " (" + juce::String (i) + ")" + (f.isDirectory() ? juce::String() : f.getFileExtension());
    const auto ficha = info.getChildFile (name + ".trashinfo");
    if (! ficha.replaceWithText ("[Trash Info]\nPath=" + percentEncode (f.getFullPathName()) + "\nDeletionDate="
                                 + juce::Time::getCurrentTime().formatted ("%Y-%m-%dT%H:%M:%S") + "\n"))
    { error = U ("no se pudo escribir en la papelera"); return false; }
    if (! f.moveFileTo (files.getChildFile (name)))
    {
        ficha.deleteFile();
        error = f.isDirectory() ? U ("la carpeta está en otro disco y no se puede mover a la papelera de tu carpeta personal")
                                : U ("no se pudo mover a la papelera (¿permisos?)");
        return false;
    }
    return true;
}
#endif

bool moveToTrash (const juce::File& f, juce::String& error)
{
    if (! f.exists()) return true;
   #if JUCE_WINDOWS
    if (! hasTrash (f)) { error = U ("esta unidad no tiene papelera"); return false; }
    if (f.moveToTrash() && ! f.exists()) return true;   // Papelera de reciclaje (se puede restaurar desde ahí)
    error = U ("Windows no dejó moverlo a la papelera (¿está abierto en otro programa?)");
    return false;
   #else
    // la del escritorio (GNOME, KDE, Xfce…): «gio trash» sabe usar también la papelera de los discos externos
    if (juce::SystemStats::getEnvironmentVariable ("TORNADJ_TRASH_SIN_GIO", {}).isEmpty())
        if (const auto gio = platform::findProgram ("gio"); gio.existsAsFile())
        {
            juce::ChildProcess p;
            if (p.start (juce::StringArray { gio.getFullPathName(), "trash", "--", f.getFullPathName() }, juce::ChildProcess::wantStdErr))
            {
                const auto err = p.readAllProcessOutput();
                p.waitForProcessToFinish (30000);
                if (p.getExitCode() == 0 && ! f.exists()) return true;
                if (err.isNotEmpty()) error = err.trim();
            }
        }
    juce::String e2;
    if (homeTrash (f, e2)) return true;
    error = e2;
    return false;
   #endif
}

bool isInTrash (const juce::String& path)
{
    const auto p = path.replaceCharacter ('\\', '/');
    return p.contains ("/.local/share/Trash/") || p.contains ("/.Trash/") || p.contains ("/.Trash-")
           || p.containsIgnoreCase ("/$Recycle.Bin/") || p.containsIgnoreCase ("/RECYCLER/");
}

bool deleteForever (const juce::File& f)
{
    if (! f.exists()) return true;
    return f.isDirectory() ? f.deleteRecursively() : f.deleteFile();
}

bool isProtectedFolder (const juce::File& folder)
{
    using L = juce::File::SpecialLocationType;
    for (auto t : { L::userHomeDirectory, L::userMusicDirectory, L::userDesktopDirectory, L::userDocumentsDirectory,
                    L::userMoviesDirectory, L::userPicturesDirectory })
        if (folder == juce::File::getSpecialLocation (t)) return true;
    if (folder == juce::File::getSpecialLocation (L::userHomeDirectory).getChildFile ("Downloads")
        || folder == juce::File::getSpecialLocation (L::userHomeDirectory).getChildFile ("Descargas")) return true;
    return folder.getParentDirectory() == folder;   // la raíz de un disco («/», «D:\\»)
}
} // namespace torna::trash
