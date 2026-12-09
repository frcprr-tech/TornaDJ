#include "Components.h"
#include "Platform.h"
#include "../voice/VoiceEngine.h"
#include "../ai/AiTools.h"
#include "FFmpeg.h"
#include <juce_events/juce_events.h>

namespace torna::components
{
namespace
{
juce::String runAndRead (const juce::StringArray& args, int timeoutMs = 8000)
{
    juce::ChildProcess p;
    if (! p.start (args, juce::ChildProcess::wantStdOut | juce::ChildProcess::wantStdErr)) return {};
    auto out = p.readAllProcessOutput();
    p.waitForProcessToFinish (timeoutMs);
    return out;
}

juce::File findInPath (const juce::String& name)
{
    for (const auto& d : juce::StringArray::fromTokens (juce::SystemStats::getEnvironmentVariable ("PATH", "/usr/bin:/bin"),
                                                        juce::File::getSeparatorChar() == '\\' ? ";" : ":", ""))
        if (d.isNotEmpty())
            for (const auto& n : { name, name + ".exe" })
                if (auto f = juce::File (d).getChildFile (n); f.existsAsFile()) return f;
    return {};
}

/** Paquete del sistema dueño del FFmpeg que se usa: «ffmpeg» (RPM Fusion, Debian…), «ffmpeg-free» (Fedora)…
    Vacío si no lo instaló el gestor de paquetes (compilado a mano, /usr/local, Flatpak…). */
juce::String ffmpegOwnerPackage (const juce::String& pm, const juce::File& exe)
{
    if (! exe.existsAsFile()) return {};
    const auto real = exe.getLinkedTarget();
    const auto path = real.existsAsFile() ? real.getFullPathName() : exe.getFullPathName();
    juce::String out;
    if (pm == "dnf" || pm == "zypper")
    {
        const auto rpm = findInPath ("rpm");
        if (rpm.existsAsFile()) out = runAndRead ({ rpm.getFullPathName(), "-qf", "--qf", "%{NAME}\n", path }).trim();
        if (out.containsIgnoreCase ("not owned") || out.containsIgnoreCase ("no pertenece") || out.contains (" ")) out = {};
    }
    else if (pm == "apt-get")
    {
        const auto dpkg = findInPath ("dpkg");
        if (dpkg.existsAsFile()) out = runAndRead ({ dpkg.getFullPathName(), "-S", path }).upToFirstOccurrenceOf (":", false, false).trim();
        if (out.contains (" ")) out = {};
    }
    else if (pm == "pacman")
    {
        out = runAndRead ({ findInPath ("pacman").getFullPathName(), "-Qqo", path }).trim();
        if (out.contains (" ")) out = {};
    }
    return juce::StringArray::fromLines (out)[0].trim();
}

const char* kTorchIndex = "https://download.pytorch.org/whl/cpu";   // PyTorch solo CPU: mucho más ligero
} // namespace

juce::File demucsHome()
{
#if JUCE_WINDOWS
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("TornaDJ/demucs");
#else
   #if JUCE_WINDOWS
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("TornaDJ/demucs");
   #else
    return juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile (".local/share/TornaDJ/demucs");
   #endif
#endif
}

static juce::File venvBin (const juce::String& name)
{
#if JUCE_WINDOWS
    return demucsHome().getChildFile ("env/Scripts").getChildFile (name + ".exe");
#else
    auto f = demucsHome().getChildFile ("env/bin").getChildFile (name);
    if (! f.exists() && demucsHome().getChildFile ("bin").getChildFile (name).exists())   // instalaciones antiguas
        return demucsHome().getChildFile ("bin").getChildFile (name);
    return f;
#endif
}

static juce::File customPathFile() { return demucsHome().getSiblingFile ("demucs-ruta.txt"); }

bool useExistingDemucs (const juce::File& exe)
{
    if (! exe.existsAsFile()) return false;
    customPathFile().getParentDirectory().createDirectory();
    return customPathFile().replaceWithText (exe.getFullPathName());
}

void forgetExistingDemucs() { customPathFile().deleteFile(); }

/** Python dentro de un Python portátil descomprimido (carpeta «python») o de un entorno virtual. */
static juce::File standalonePython (const juce::File& parent)
{
   #if JUCE_WINDOWS
    return parent.getChildFile ("python/python.exe");
   #else
    return parent.getChildFile ("python/bin/python3");
   #endif
}
static juce::File envPythonIn (const juce::File& envDir)
{
   #if JUCE_WINDOWS
    return envDir.getChildFile ("Scripts/python.exe");
   #else
    return envDir.getChildFile ("bin/python3");
   #endif
}
/** «tar» del sistema (Windows 10 y 11 traen tar.exe y curl.exe en System32). */
static juce::String tarProgram() { const auto t = findInPath ("tar"); return t.existsAsFile() ? t.getFullPathName() : juce::String ("tar"); }

juce::String pythonStandaloneUrl()
{
#if JUCE_WINDOWS
    return "https://github.com/astral-sh/python-build-standalone/releases/download/20241016/cpython-3.12.7+20241016-x86_64-pc-windows-msvc-install_only.tar.gz";
#else
 #if defined (__aarch64__)
    const char* arch = "aarch64";
 #else
    const char* arch = "x86_64";
 #endif
    return juce::String ("https://github.com/astral-sh/python-build-standalone/releases/download/20241016/cpython-3.12.7+20241016-")
           + arch + "-unknown-linux-gnu-install_only.tar.gz";
#endif
}

juce::String manualInstructions()
{
    const auto h = demucsHome().getFullPathName();
    return juce::String::fromUTF8 ("Instalación manual de Demucs (copia y pega en una terminal):\n\n")
         + "mkdir -p \"" + h + "\" && cd \"" + h + "\"\n"
         + "curl -L -o python.tar.gz \"" + pythonStandaloneUrl() + "\"\n"
         + "tar xzf python.tar.gz && rm python.tar.gz\n"
         + "python/bin/python3 -m venv env\n"
         + "env/bin/python -m pip install --upgrade pip\n"
         + "env/bin/python -m pip install torch --index-url " + kTorchIndex + "\n"
         + "env/bin/python -m pip install demucs soundfile --extra-index-url " + kTorchIndex + "\n\n"
         + juce::String::fromUTF8 ("Si ya tienes Demucs instalado de otra forma (pipx, conda…), pulsa «Usar uno ya instalado» y elige el programa «demucs».");
}

juce::File demucsExecutable()
{
    if (const juce::File custom (customPathFile().loadFileAsString().trim()); custom.existsAsFile()) return custom;
    if (auto f = venvBin ("demucs"); f.existsAsFile()) return f;
    return findInPath ("demucs");
}

// Las versiones se averiguan ejecutando programas (pip, ffmpeg). En el hilo de la interfaz eso congelaba la
// ventana (en Windows, ~1 s cada vez): ahí se devuelve lo último conocido y se averigua en segundo plano.
namespace
{
juce::CriticalSection verLock;
juce::String cachedFf, cachedDm;
bool cacheValid = false, refreshing = false;
std::vector<std::function<void()>> waiting;
bool onUiThread() { auto* mm = juce::MessageManager::getInstanceWithoutCreating(); return mm != nullptr && mm->isThisTheMessageThread(); }
}
juce::String demucsVersionNow();
juce::String ffmpegVersionNow();

void refreshVersionsAsync (std::function<void()> done)
{
    {
        const juce::ScopedLock sl (verLock);
        if (done) waiting.push_back (std::move (done));
        if (refreshing) return;
        refreshing = true;
    }
    juce::Thread::launch ([]
    {
        const auto ff = ffmpegVersionNow(), dm = demucsVersionNow();
        std::vector<std::function<void()>> cbs;
        {
            const juce::ScopedLock sl (verLock);
            cachedFf = ff; cachedDm = dm; cacheValid = true; refreshing = false;
            cbs.swap (waiting);
        }
        juce::MessageManager::callAsync ([cbs] { for (auto& c : cbs) if (c) c(); });
    });
}

juce::String demucsVersion()
{
    if (onUiThread())
    {
        const juce::ScopedLock sl (verLock);
        if (! cacheValid && ! refreshing) { juce::MessageManager::callAsync ([] { refreshVersionsAsync ({}); }); }
        return cachedDm;
    }
    const auto v = demucsVersionNow();
    { const juce::ScopedLock sl (verLock); cachedDm = v; }
    return v;
}

juce::String ffmpegVersion()
{
    if (onUiThread())
    {
        const juce::ScopedLock sl (verLock);
        if (! cacheValid && ! refreshing) { juce::MessageManager::callAsync ([] { refreshVersionsAsync ({}); }); }
        return cachedFf;
    }
    const auto v = ffmpegVersionNow();
    { const juce::ScopedLock sl (verLock); cachedFf = v; }
    return v;
}

juce::String demucsVersionNow()
{
    const auto pip = venvBin ("pip");
    if (! pip.existsAsFile()) return demucsExecutable().existsAsFile() ? juce::String::fromUTF8 ("propio del usuario (") + demucsExecutable().getFullPathName() + ")" : juce::String();
    const auto out = runAndRead ({ pip.getFullPathName(), "show", "demucs" });
    for (const auto& line : juce::StringArray::fromLines (out))
        if (line.startsWith ("Version:")) return line.fromFirstOccurrenceOf (":", false, false).trim();
    return {};
}

juce::String ffmpegVersionNow()
{
    const auto exe = ffmpeg::tool ("ffmpeg");
    if (! exe.existsAsFile()) return {};
    const auto first = juce::StringArray::fromLines (runAndRead ({ exe.getFullPathName(), "-hide_banner", "-version" }))[0];
    return first.fromFirstOccurrenceOf ("version ", false, false).upToFirstOccurrenceOf (" ", false, false);
}

juce::String packageManager()
{
    for (auto pm : { "apt-get", "dnf", "zypper", "pacman" })
        if (findInPath (pm).existsAsFile()) return pm;
    return {};
}

static std::unique_ptr<Installer> shared;
Installer& sharedInstaller() { if (shared == nullptr) shared = std::make_unique<Installer>(); return *shared; }
void shutdown() { shared.reset(); }

// ------------------------------------------------------------------------------------------------
bool Installer::start (Task t, Log log, Done done)
{
    if (isThreadRunning()) return false;
    task = t; onLog = std::move (log); onDone = std::move (done);
    cancelled.store (false);
    startThread();
    return true;
}

void Installer::post (const juce::String& line)
{
    std::weak_ptr<bool> w = alive;
    auto cb = onLog;
    juce::MessageManager::callAsync ([w, cb, line] { if (w.lock() != nullptr && cb) cb (line); });
}

bool Installer::ensureSharedPython()
{
    if (aitools::sharedPython().existsAsFile()) return true;
#if JUCE_LINUX || JUCE_BSD || JUCE_WINDOWS
    const auto dir = aitools::home();
    dir.createDirectory();
    const auto archive = dir.getChildFile ("python.tar.gz");
    const auto curl = platform::findProgram ("curl");
    if (! curl.existsAsFile()) { failure = juce::String::fromUTF8 ("falta el programa curl"); return false; }
    if (! runCommand ({ curl.getFullPathName(), "-L", "--fail", "--retry", "3", "-o", archive.getFullPathName(), pythonStandaloneUrl() },
                      juce::String::fromUTF8 ("Descargando Python 3.12 propio de TornaDJ (unos 30 MB)…")))
    { failure = juce::String::fromUTF8 ("no se pudo descargar Python (revisa la conexión)"); return false; }
    const bool unpacked = runCommand ({ tarProgram(), "-xzf", archive.getFullPathName(), "-C", dir.getFullPathName() }, juce::String::fromUTF8 ("Descomprimiendo Python…"));
    archive.deleteFile();
    if (! unpacked) { failure = juce::String::fromUTF8 ("no se pudo descomprimir Python (programa tar)"); return false; }
    if (! aitools::sharedPython().existsAsFile())
    { failure = juce::String::fromUTF8 ("Python se descomprimió pero no está donde se esperaba: ") + aitools::sharedPython().getFullPathName(); return false; }
    post (juce::String::fromUTF8 ("  Python listo: ") + aitools::sharedPython().getFullPathName());
    return true;
#else
    return false;
#endif
}

bool Installer::makeEnv (const juce::File& envDir, const juce::StringArray& packages, const juce::String& what)
{
    failure = {};
    if (! ensureSharedPython()) return false;
    const auto py = envPythonIn (envDir);
    if (! py.existsAsFile()
        && ! runCommand ({ aitools::sharedPython().getFullPathName(), "-m", "venv", envDir.getFullPathName() },
                         juce::String::fromUTF8 ("Creando el entorno privado para ") + what + juce::String::fromUTF8 ("…")))
    { failure = juce::String::fromUTF8 ("no se pudo crear el entorno de Python"); return false; }
    // --prefer-binary: si la versión más nueva de un paquete solo viene como código fuente (p. ej. av 14.4 en Windows),
    // pip usa la anterior que sí viene ya compilada en vez de intentar compilarla (en Windows no hay compilador)
    juce::StringArray args { py.getFullPathName(), "-m", "pip", "install", "--upgrade", "--disable-pip-version-check", "--prefer-binary" };
    args.addArray (packages);
    if (! runCommand (args, juce::String::fromUTF8 ("Descargando ") + what + juce::String::fromUTF8 ("…")))
    { failure = juce::String::fromUTF8 ("pip no pudo instalar ") + packages.joinIntoString (", ") + juce::String::fromUTF8 (" (el detalle está arriba)"); return false; }
    return true;
}

juce::String ollamaPullError (const juce::String& output)
{
    auto U = [] (const char* t) { return juce::String::fromUTF8 (t); };
    if (output.containsIgnoreCase ("network is unreachable") && output.contains ("[2"))
        return U ("No se pudo descargar: Ollama intentó conectarse por IPv6 y tu red no tiene salida por IPv6. "
                  "Solución: en una terminal, sudo sysctl -w net.ipv6.conf.all.disable_ipv6=1, luego vuelve a pulsar «Descargar el modelo», "
                  "y al terminar sudo sysctl -w net.ipv6.conf.all.disable_ipv6=0 (también se deshace al reiniciar).");
    if (output.containsIgnoreCase ("no space left"))
        return U ("No se pudo descargar: no queda espacio en el disco donde Ollama guarda los modelos (hacen falta unos 2,5 GB libres).");
    if (output.containsIgnoreCase ("file does not exist") || output.containsIgnoreCase ("not found"))
        return U ("Ollama no conoce ese modelo. Revisa el nombre (por ejemplo qwen2.5:3b o llama3.2:3b).");
    if (output.containsIgnoreCase ("Connection refused") || output.containsIgnoreCase ("Failed to connect"))
       #if JUCE_WINDOWS
        return U ("Ollama no está funcionando. Ábrelo desde el menú Inicio (se queda junto al reloj) y vuelve a intentarlo.");
       #else
        return U ("Ollama no está funcionando. Arráncalo con: sudo systemctl start ollama");
       #endif
    const auto err = juce::JSON::parse (output.fromLastOccurrenceOf ("{", true, false))["error"].toString();
    return U ("No se pudo descargar el modelo. Ollama dijo: ") + (err.isNotEmpty() ? err : output.trim().getLastCharacters (200));
}

bool Installer::runCommand (const juce::StringArray& args, const juce::String& title)
{
    post (juce::String::fromUTF8 ("▶ ") + title);
    juce::ChildProcess p;
    if (! p.start (args, juce::ChildProcess::wantStdOut | juce::ChildProcess::wantStdErr))
    {
        post ("  No se pudo ejecutar: " + args[0]);
        return false;
    }
    juce::String pending;
    char buf[2048];
    while (p.isRunning() || true)
    {
        if (cancelled.load() || threadShouldExit()) { p.kill(); post ("  Cancelado."); return false; }
        const int n = p.readProcessOutput (buf, sizeof (buf));
        if (n <= 0) { if (! p.isRunning()) break; juce::Thread::sleep (20); continue; }
        pending += juce::String::fromUTF8 (buf, n);
        while (pending.containsAnyOf ("\r\n"))
        {
            const int i = pending.indexOfAnyOf ("\r\n");
            const auto line = pending.substring (0, i).trimEnd();
            pending = pending.substring (i + 1);
            if (line.isNotEmpty()) { post ("  " + line); tail = (tail + "\n" + line).getLastCharacters (6000); }
        }
    }
    if (pending.trim().isNotEmpty()) post ("  " + pending.trim());
    // el código de salida se lee YA: JUCE lo pisa con 0 si se vuelve a preguntar por un proceso ya recogido
    // (por eso la descarga del modelo de Ollama decía «listo» aunque había fallado)
    const auto code = p.getExitCode();
    if (code != 0) post (juce::String::fromUTF8 ("  Terminó con error (código ") + juce::String ((int) code) + ").");
    return code == 0;
}

void Installer::run()
{
    bool ok = false;
    juce::String summary;
    const auto home = demucsHome();
    const auto python = findInPath ("python3").existsAsFile() ? findInPath ("python3") : findInPath ("python");
    const auto pm = packageManager();
    const auto pkexec = findInPath ("pkexec");

    const auto envPython = [&] { return venvBin ("python").existsAsFile() ? venvBin ("python") : venvBin ("python3"); };
    auto pipInstall = [&] (bool upgrade)
    {
        juce::StringArray base { envPython().getFullPathName(), "-m", "pip", "install", "--disable-pip-version-check", "--prefer-binary", "--progress-bar", "off" };
        if (upgrade) base.add ("--upgrade");
        // torch y torchaudio < 2.9: desde la 2.9, torchaudio lee y guarda el audio con «torchcodec» (otra pieza más,
        // que en Windows además necesita las DLL de FFmpeg); Demucs 4 usa torchaudio.save y sin ella no escribía
        // los stems. La 2.8 guarda con soundfile, que sí se instala.
        auto torch = base; torch.addArray ({ "--index-url", kTorchIndex, "torch<2.9", "torchaudio<2.9" });
        auto rest = base; rest.addArray ({ "--extra-index-url", kTorchIndex, "demucs", "soundfile", "torch<2.9", "torchaudio<2.9" });
        return runCommand (torch, juce::String::fromUTF8 ("Descargando PyTorch (solo CPU, unos 200 MB)…"))
            && runCommand (rest, juce::String::fromUTF8 ("Descargando Demucs…"));
    };
    // explica la causa real a partir de lo que escribió el instalador
    auto explain = [&] () -> juce::String
    {
        const auto t = tail.toLowerCase();
        if (t.contains ("name or service not known") || t.contains ("failed to resolve") || t.contains ("could not resolve host")
            || t.contains ("connection refused") || t.contains ("network is unreachable") || t.contains ("timed out"))
            return juce::String::fromUTF8 ("No hay conexión con los servidores de descarga. Revisa internet y vuelve a intentarlo.");
        if (t.contains ("no space left")) return juce::String::fromUTF8 ("No queda espacio en el disco (hacen falta unos 3 GB libres).");
        if (t.contains ("failed building wheel") || t.contains ("subprocess-exited-with-error"))
            return juce::String::fromUTF8 ("Una pieza de Demucs no se pudo preparar para esta versión de Python. Pulsa «Reinstalar»: "
                                           "TornaDJ usa su propio Python 3.12 y evita este problema.");
        return juce::String::fromUTF8 ("La instalación no terminó. Mira el registro de arriba o usa la instalación manual.");
    };

    switch (task)
    {
        case Task::InstallDemucs:
        {
#if JUCE_LINUX || JUCE_BSD || JUCE_WINDOWS
            // Python propio (3.12) para no depender de la versión del sistema (p. ej. Python 3.15 en Fedora)
            home.deleteRecursively();
            home.createDirectory();
            const auto archive = home.getChildFile ("python.tar.gz");
            const auto curl = findInPath ("curl"), wget = findInPath ("wget");
            const bool got = curl.existsAsFile()
                ? runCommand ({ curl.getFullPathName(), "-L", "--fail", "--retry", "3", "-o", archive.getFullPathName(), pythonStandaloneUrl() },
                              juce::String::fromUTF8 ("Descargando Python 3.12 propio de TornaDJ (unos 30 MB)…"))
                : runCommand ({ wget.getFullPathName(), "-O", archive.getFullPathName(), pythonStandaloneUrl() },
                              juce::String::fromUTF8 ("Descargando Python 3.12 propio de TornaDJ (unos 30 MB)…"));
            ok = got && runCommand ({ tarProgram(), "-xzf", archive.getFullPathName(), "-C", home.getFullPathName() }, juce::String::fromUTF8 ("Descomprimiendo Python…"));
            archive.deleteFile();
            const auto py = standalonePython (home);
            ok = ok && py.existsAsFile()
                 && runCommand ({ py.getFullPathName(), "-m", "venv", home.getChildFile ("env").getFullPathName() },
                                juce::String::fromUTF8 ("Creando el entorno privado de Demucs…"))
                 && runCommand ({ envPython().getFullPathName(), "-m", "pip", "install", "--upgrade", "--disable-pip-version-check", "pip" },
                                juce::String::fromUTF8 ("Actualizando pip…"))
                 && pipInstall (false);
#else
            if (! python.existsAsFile()) { summary = juce::String::fromUTF8 ("Falta Python 3 en el sistema."); break; }
            ok = runCommand ({ python.getFullPathName(), "-m", "venv", "--clear", home.getChildFile ("env").getFullPathName() },
                             juce::String::fromUTF8 ("Creando el entorno privado de Demucs…")) && pipInstall (false);
#endif
            ok = ok && venvBin ("demucs").existsAsFile() && demucsVersion().isNotEmpty();   // comprobación real
            if (ok) forgetExistingDemucs();
            summary = ok ? juce::String::fromUTF8 ("Demucs ") + demucsVersion()
                               + juce::String::fromUTF8 (" instalado. La primera separación descargará el modelo (unos 80 MB).")
                         : juce::String::fromUTF8 ("No se pudo instalar Demucs. ") + explain();
            break;
        }
        case Task::UpdateDemucs:
            if (! venvBin ("pip").existsAsFile()) { summary = juce::String::fromUTF8 ("Demucs no está instalado desde TornaDJ."); break; }
            ok = pipInstall (true) && demucsVersion().isNotEmpty();
            summary = ok ? juce::String::fromUTF8 ("Demucs está al día (versión ") + demucsVersion() + ")."
                         : juce::String::fromUTF8 ("No se pudo actualizar Demucs. ") + explain();
            break;
        case Task::RemoveDemucs:
            post (juce::String::fromUTF8 ("▶ Borrando ") + home.getFullPathName());
            ok = ! home.exists() || home.deleteRecursively();
            summary = ok ? "Demucs desinstalado." : "No se pudo borrar la carpeta de Demucs.";
            break;
        case Task::InstallBurnTools:
        {
           #if JUCE_WINDOWS
            summary = juce::String::fromUTF8 ("En Windows esto no se instala desde TornaDJ (mira el manual, capítulo «TornaDJ en Windows»)."); break;
           #endif
            if (pm.isEmpty() || ! pkexec.existsAsFile()) { summary = juce::String::fromUTF8 ("No se encontró un gestor de paquetes compatible."); break; }
            juce::StringArray cmd { pkexec.getFullPathName(), pm };
            if (pm == "apt-get")     cmd.addArray ({ "install", "-y", "cdrskin", "xorriso" });
            else if (pm == "dnf")    cmd.addArray ({ "install", "-y", "cdrskin", "xorriso" });
            else if (pm == "zypper") cmd.addArray ({ "--non-interactive", "install", "cdrskin", "xorriso" });
            else                     cmd.addArray ({ "-S", "--noconfirm", "--needed", "libburn", "libisoburn" });
            ok = runCommand (cmd, juce::String::fromUTF8 ("Instalando las herramientas libres de grabación de CD (pedirá tu contraseña)…"));
            summary = ok ? juce::String::fromUTF8 ("Herramientas de grabación instaladas.") : juce::String::fromUTF8 ("No se pudieron instalar las herramientas de grabación.");
            break;
        }
        case Task::InstallSpeech:
        {
            // voz sintética libre para los saludos (espeak-ng, con voces en español)
           #if JUCE_WINDOWS
            summary = juce::String::fromUTF8 ("En Windows esto no se instala desde TornaDJ (mira el manual, capítulo «TornaDJ en Windows»)."); break;
           #endif
            if (pm.isEmpty() || ! pkexec.existsAsFile()) { summary = juce::String::fromUTF8 ("No se encontró un gestor de paquetes compatible."); break; }
            juce::StringArray cmd { pkexec.getFullPathName(), pm };
            if (pm == "zypper") cmd.addArray ({ "--non-interactive", "install", "espeak-ng" });
            else if (pm == "pacman") cmd.addArray ({ "-S", "--noconfirm", "--needed", "espeak-ng" });
            else cmd.addArray ({ "install", "-y", "espeak-ng" });
            ok = runCommand (cmd, juce::String::fromUTF8 ("Instalando la voz para los saludos (pedirá tu contraseña)…"));
            summary = ok ? juce::String::fromUTF8 ("Voz instalada.") : juce::String::fromUTF8 ("No se pudo instalar la voz.");
            break;
        }
        case Task::InstallFingerprint:
        {
            // fpcalc (Chromaprint): huella del sonido para identificar canciones con AcoustID
           #if JUCE_WINDOWS
            // en Windows fpcalc.exe viene con el instalador de TornaDJ (desde la 5.0.5)
            ok = platform::findProgram ("fpcalc").existsAsFile();
            summary = ok ? juce::String::fromUTF8 ("fpcalc ya está instalado (viene con TornaDJ).")
                         : juce::String::fromUTF8 ("Falta fpcalc.exe junto a TornaDJ.exe: vuelve a ejecutar el instalador de TornaDJ 5.0.5 o posterior.");
            break;
           #endif
            if (pm.isEmpty() || ! pkexec.existsAsFile()) { summary = juce::String::fromUTF8 ("No se encontró un gestor de paquetes compatible."); break; }
            juce::StringArray cmd { pkexec.getFullPathName(), pm };
            if (pm == "apt-get")     cmd.addArray ({ "install", "-y", "libchromaprint-tools" });
            else if (pm == "dnf")    cmd.addArray ({ "install", "-y", "chromaprint-tools" });
            else if (pm == "zypper") cmd.addArray ({ "--non-interactive", "install", "chromaprint-fpcalc" });
            else                     cmd.addArray ({ "-S", "--noconfirm", "--needed", "chromaprint" });
            ok = runCommand (cmd, juce::String::fromUTF8 ("Instalando fpcalc (Chromaprint) para identificar canciones por el sonido (pedirá tu contraseña)…"));
            summary = ok ? juce::String::fromUTF8 ("fpcalc instalado.") : juce::String::fromUTF8 ("No se pudo instalar fpcalc.");
            break;
        }
        case Task::InstallVoice:
        {
            // reconocimiento de voz libre y sin Internet: Vosk en un entorno de Python privado + modelo en español
            const auto dir = voice::home();
            dir.createDirectory();
            // Python 3.12 propio: los paquetes de IA aún no siempre existen para el Python más nuevo del sistema
            ok = voice::pythonProgram().existsAsFile()
                 || (ensureSharedPython() && runCommand ({ aitools::sharedPython().getFullPathName(), "-m", "venv", dir.getChildFile ("venv").getFullPathName() },
                                                         juce::String::fromUTF8 ("Creando el entorno privado de Python…")));
            if (! ok) { summary = juce::String::fromUTF8 ("No se pudo crear el entorno de Python."); break; }
            ok = runCommand ({ voice::pythonProgram().getFullPathName(), "-m", "pip", "install", "--upgrade", "--prefer-binary", "vosk" },
                             juce::String::fromUTF8 ("Descargando el reconocedor Vosk…"));
            if (! ok) { summary = juce::String::fromUTF8 ("No se pudo descargar Vosk (¿hay Internet?)."); break; }
            if (! voice::modelDirectory().getChildFile ("am").isDirectory())
            {
                const auto zip = dir.getChildFile ("modelo.zip");
                const auto curl = findInPath ("curl");
                ok = curl.existsAsFile()
                     && runCommand ({ curl.getFullPathName(), "-L", "--fail", "--retry", "3", "-o", zip.getFullPathName(), voice::modelUrl() },
                                    juce::String::fromUTF8 ("Descargando el modelo de voz en español (unos 40 MB)…"));
                if (ok) ok = runCommand ({ voice::pythonProgram().getFullPathName(), "-m", "zipfile", "-e", zip.getFullPathName(), dir.getFullPathName() },
                                        juce::String::fromUTF8 ("Descomprimiendo el modelo…"));
                if (ok)
                {
                    for (const auto& it : juce::RangedDirectoryIterator (dir, false, "vosk-model*", juce::File::findDirectories))
                    { voice::modelDirectory().deleteRecursively(); it.getFile().moveFileTo (voice::modelDirectory()); break; }
                    zip.deleteFile();
                    ok = voice::modelDirectory().getChildFile ("am").isDirectory();
                }
                if (! ok) { summary = juce::String::fromUTF8 ("No se pudo descargar el modelo de voz."); break; }
            }
            voice::writeHelper();
            summary = juce::String::fromUTF8 ("Control por voz instalado.");
            break;
        }
        case Task::InstallLyricsAi:
            ok = makeEnv (aitools::home().getChildFile ("letras"), { "faster-whisper", "av<15" }, juce::String::fromUTF8 ("Whisper (letras con IA)"));
            if (ok) { aitools::home().getChildFile ("letras/.listo").replaceWithText ("ok"); aitools::writeHelpers(); }
            summary = ok ? juce::String::fromUTF8 ("Letras con IA instaladas. La primera letra descargará el modelo de Whisper (unos 500 MB).")
                         : juce::String::fromUTF8 ("No se pudieron instalar las letras con IA: ") + (failure.isNotEmpty() ? failure : juce::String::fromUTF8 ("mira el detalle arriba")) + ".";
            break;
        case Task::RemoveLyricsAi:
            ok = aitools::home().getChildFile ("letras").deleteRecursively();
            summary = ok ? juce::String::fromUTF8 ("Letras con IA desinstaladas.") : juce::String::fromUTF8 ("No se pudo borrar.");
            break;
        case Task::InstallPiper:
        {
            ok = makeEnv (aitools::home().getChildFile ("voces"), { "piper-tts", "kokoro-onnx", "soundfile" }, juce::String::fromUTF8 ("Piper y Kokoro (voces naturales)"));
            if (ok) { aitools::home().getChildFile ("voces/.listo").replaceWithText ("ok"); aitools::writeHelpers(); }
            juce::String err;
            if (ok && ! aitools::voiceInstalled (voiceToDownload))
            {
                post (juce::String::fromUTF8 ("▶ Descargando la voz ") + voiceToDownload + (aitools::isKokoro (voiceToDownload) ? juce::String::fromUTF8 (" (unos 330 MB la primera vez; las otras voces Kokoro ya no descargan nada)…") : juce::String::fromUTF8 (" (unos 60 MB)…")));
                ok = aitools::downloadVoice (voiceToDownload, err);
            }
            summary = ok ? juce::String::fromUTF8 ("Voces naturales instaladas.")
                         : juce::String::fromUTF8 ("No se pudieron instalar las voces naturales: ") + (err.isNotEmpty() ? err : failure.isNotEmpty() ? failure : juce::String::fromUTF8 ("mira el detalle arriba")) + ".";
            break;
        }
        case Task::RemovePiper:
            ok = aitools::home().getChildFile ("voces").deleteRecursively();
            aitools::home().getChildFile ("voces-modelos").deleteRecursively();
            summary = ok ? juce::String::fromUTF8 ("Voces naturales desinstaladas.") : juce::String::fromUTF8 ("No se pudo borrar.");
            break;
        case Task::DownloadVoice:
        {
            juce::String err;
            post (juce::String::fromUTF8 ("▶ Descargando la voz ") + voiceToDownload + (aitools::isKokoro (voiceToDownload) ? juce::String::fromUTF8 (" (unos 330 MB la primera vez; las otras voces Kokoro ya no descargan nada)…") : juce::String::fromUTF8 (" (unos 60 MB)…")));
            ok = aitools::downloadVoice (voiceToDownload, err);
            summary = ok ? juce::String::fromUTF8 ("Voz descargada.") : juce::String::fromUTF8 ("No se pudo descargar la voz: ") + err;
            break;
        }
        case Task::InstallOllama:
        {
            // IA local para el asistente: Ollama (MIT) desde el gestor de paquetes
           #if JUCE_WINDOWS
            summary = juce::String::fromUTF8 ("En Windows, instala Ollama desde https://ollama.com/download (instalador de Windows); "
                                              "luego vuelve aquí y pulsa «Descargar el modelo»."); break;
           #endif
            if (pm.isEmpty() || ! pkexec.existsAsFile()) { summary = juce::String::fromUTF8 ("No se encontró un gestor de paquetes compatible. Instálalo con: curl -fsSL https://ollama.com/install.sh | sh"); break; }
            juce::StringArray cmd { pkexec.getFullPathName(), "sh", "-c" };
            if (pm == "dnf") cmd.add ("dnf install -y ollama && systemctl enable --now ollama");
            else if (pm == "pacman") cmd.add ("pacman -S --noconfirm --needed ollama && systemctl enable --now ollama");
            else if (pm == "zypper") cmd.add ("zypper --non-interactive install ollama && systemctl enable --now ollama");
            else cmd.add ("command -v ollama >/dev/null || (curl -fsSL https://ollama.com/install.sh | sh)");
            ok = runCommand (cmd, juce::String::fromUTF8 ("Instalando Ollama (pedirá tu contraseña)…"));
            summary = ok ? juce::String::fromUTF8 ("Ollama instalado. Ahora descarga un modelo.")
                         : juce::String::fromUTF8 ("No se pudo instalar Ollama. Prueba en una terminal: curl -fsSL https://ollama.com/install.sh | sh");
            break;
        }
        case Task::PullOllamaModel:
        {
            const auto curl = findInPath ("curl");
            tail.clear();
            // sin --fail: así llega el mensaje de Ollama ({"error": "..."}) y se puede explicar
            runCommand ({ curl.getFullPathName(), "-sS", "--max-time", "7200", "http://127.0.0.1:11434/api/pull",
                          "-d", "{\"name\":\"" + ollamaModel + "\",\"stream\":false}" },
                        juce::String::fromUTF8 ("Descargando el modelo ") + ollamaModel + juce::String::fromUTF8 (" (unos 2 GB, puede tardar)…"));
            // la única prueba de verdad: que Ollama lo tenga en su lista
            juce::ChildProcess tags;
            juce::String list;
            if (curl.existsAsFile() && tags.start ({ curl.getFullPathName(), "-sS", "--max-time", "10", "http://127.0.0.1:11434/api/tags" })) list = tags.readAllProcessOutput();
            ok = list.contains ("\"" + ollamaModel + "\"") || list.contains ("\"" + ollamaModel + ":latest\"");
            summary = ok ? juce::String::fromUTF8 ("Modelo ") + ollamaModel + juce::String::fromUTF8 (" listo: el Asistente DJ ya puede usarlo.")
                         : ollamaPullError (tail);
            break;
        }
        case Task::RemoveVoice:
            ok = voice::home().deleteRecursively();
            summary = ok ? juce::String::fromUTF8 ("Control por voz desinstalado.") : juce::String::fromUTF8 ("No se pudo borrar la carpeta del control por voz.");
            break;
        case Task::InstallFfmpeg:
        case Task::UpdateFfmpeg:
        {
           #if JUCE_WINDOWS
            summary = juce::String::fromUTF8 ("En Windows, FFmpeg viene incluido con TornaDJ (junto a TornaDJ.exe). Para actualizarlo, instala la versión nueva de TornaDJ."); break;
           #endif
            if (pm.isEmpty() || ! pkexec.existsAsFile()) { summary = juce::String::fromUTF8 ("No se encontró un gestor de paquetes compatible (apt, dnf, zypper o pacman)."); break; }
            const bool upd = task == Task::UpdateFfmpeg;
            // al actualizar, el paquete que de verdad lo instaló (con RPM Fusion es «ffmpeg», no «ffmpeg-free»:
            // pedir «ffmpeg-free» chocaba con el que ya había)
            juce::String pkg = pm == "dnf" ? "ffmpeg-free" : "ffmpeg";
            if (upd)
            {
                const auto exe = ffmpeg::tool ("ffmpeg");
                const auto owner = ffmpegOwnerPackage (pm, exe);
                if (owner.isEmpty())
                {
                    summary = juce::String::fromUTF8 ("Tu FFmpeg (") + exe.getFullPathName()
                              + juce::String::fromUTF8 (") no lo instaló el gestor de paquetes del sistema: actualízalo de la misma forma en que lo instalaste.");
                    break;
                }
                pkg = owner;
            }
            juce::StringArray cmd { pkexec.getFullPathName(), pm };
            if (pm == "apt-get")     cmd.addArray (upd ? juce::StringArray { "install", "-y", "--only-upgrade", pkg } : juce::StringArray { "install", "-y", pkg });
            else if (pm == "dnf")    cmd.addArray (upd ? juce::StringArray { "upgrade", "-y", pkg } : juce::StringArray { "install", "-y", pkg });
            else if (pm == "zypper") cmd.addArray (upd ? juce::StringArray { "--non-interactive", "update", pkg } : juce::StringArray { "--non-interactive", "install", pkg });
            else                     cmd.addArray ({ "-S", "--noconfirm", "--needed", pkg });
            ok = runCommand (cmd, upd ? juce::String::fromUTF8 ("Actualizando FFmpeg con el gestor de paquetes (pedirá tu contraseña)…")
                                      : juce::String::fromUTF8 ("Instalando FFmpeg con el gestor de paquetes (pedirá tu contraseña)…"));
            summary = ok ? "FFmpeg " + ffmpegVersion() + " listo." : juce::String::fromUTF8 ("No se pudo completar la operación con FFmpeg.");
            break;
        }
    }
    std::weak_ptr<bool> w = alive;
    auto cb = onDone;
    juce::MessageManager::callAsync ([w, cb, ok, summary] { if (w.lock() != nullptr && cb) cb (ok, summary); });
}
} // namespace torna::components
