// TornaDJ — funciones que dependen del sistema operativo
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Platform.h"
#if JUCE_LINUX || JUCE_BSD
 #include <execinfo.h>
 #include <dlfcn.h>
 #include <signal.h>
 #include <pthread.h>
 #include <cerrno>
#endif
#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <process.h>
 #include <psapi.h>
 #include <dxgi.h>
#else
 #include <sys/resource.h>
 #include <unistd.h>
#endif

namespace torna::platform
{
int processId()
{
   #if JUCE_WINDOWS
    return (int) _getpid();
   #else
    return (int) getpid();
   #endif
}

void lowerThreadPriority (int niceLevel)
{
   #if JUCE_WINDOWS
    SetThreadPriority (GetCurrentThread(), niceLevel >= 15 ? THREAD_PRIORITY_LOWEST : THREAD_PRIORITY_BELOW_NORMAL);
   #else
    juce::ignoreUnused (niceLevel);   // en Linux lo hace backgroundPriority (nice por hilo)
   #endif
}

double processCpuSeconds()
{
   #if JUCE_WINDOWS
    FILETIME c, e, k, u;
    if (! GetProcessTimes (GetCurrentProcess(), &c, &e, &k, &u)) return 0.0;
    auto secs = [] (const FILETIME& f) { return ((double) f.dwHighDateTime * 4294967296.0 + (double) f.dwLowDateTime) * 1.0e-7; };
    return secs (k) + secs (u);
   #else
    rusage r {};
    getrusage (RUSAGE_SELF, &r);
    return (double) r.ru_utime.tv_sec + r.ru_utime.tv_usec * 1e-6 + (double) r.ru_stime.tv_sec + r.ru_stime.tv_usec * 1e-6;
   #endif
}

juce::int64 processMemoryKb()
{
   #if JUCE_WINDOWS
    PROCESS_MEMORY_COUNTERS pmc {};
    if (K32GetProcessMemoryInfo (GetCurrentProcess(), &pmc, sizeof (pmc))) return (juce::int64) (pmc.WorkingSetSize / 1024);
    return 0;
   #else
    for (auto& l : juce::StringArray::fromLines (juce::File ("/proc/self/status").loadFileAsString()))
        if (l.startsWith ("VmRSS")) return l.fromFirstOccurrenceOf (":", false, false).trim().getLargeIntValue();
    return 0;
   #endif
}

#if JUCE_WINDOWS
static MEMORYSTATUSEX memStatus() { MEMORYSTATUSEX m {}; m.dwLength = sizeof (m); GlobalMemoryStatusEx (&m); return m; }
#else
static juce::int64 meminfo (const char* key)
{
    for (auto& l : juce::StringArray::fromLines (juce::File ("/proc/meminfo").loadFileAsString()))
        if (l.startsWith (key)) return l.fromFirstOccurrenceOf (":", false, false).trim().getLargeIntValue();
    return 0;
}
#endif

juce::int64 totalMemoryKb()
{
   #if JUCE_WINDOWS
    return (juce::int64) (memStatus().ullTotalPhys / 1024);
   #else
    return meminfo ("MemTotal");
   #endif
}

juce::int64 availableMemoryKb()
{
   #if JUCE_WINDOWS
    return (juce::int64) (memStatus().ullAvailPhys / 1024);
   #else
    return meminfo ("MemAvailable");
   #endif
}
juce::File findProgram (const juce::String& name, const juce::StringArray& extraWindowsDirs)
{
   #if JUCE_WINDOWS
    const auto exeName = name.endsWithIgnoreCase (".exe") ? name : name + ".exe";
    juce::Array<juce::File> dirs;
    dirs.add (juce::File::getSpecialLocation (juce::File::currentExecutableFile).getParentDirectory());
    const auto sysRoot = juce::SystemStats::getEnvironmentVariable ("SystemRoot", "C:\\Windows");
    dirs.add (juce::File (sysRoot).getChildFile ("System32"));
    for (auto& d : extraWindowsDirs)
    {
        dirs.add (juce::File (juce::SystemStats::getEnvironmentVariable ("ProgramFiles", "C:\\Program Files")).getChildFile (d));
        dirs.add (juce::File (juce::SystemStats::getEnvironmentVariable ("ProgramFiles(x86)", "C:\\Program Files (x86)")).getChildFile (d));
    }
    for (auto& d : dirs) if (auto f = d.getChildFile (exeName); f.existsAsFile()) return f;
    for (const auto& d : juce::StringArray::fromTokens (juce::SystemStats::getEnvironmentVariable ("PATH", {}), ";", "\""))
        if (d.isNotEmpty()) if (auto f = juce::File (d.trim()).getChildFile (exeName); f.existsAsFile()) return f;
    return {};
   #else
    juce::ignoreUnused (extraWindowsDirs);
    for (auto* d : { "/usr/bin/", "/bin/", "/usr/local/bin/" })
        if (auto f = juce::File (juce::String (d) + name); f.existsAsFile()) return f;
    for (const auto& d : juce::StringArray::fromTokens (juce::SystemStats::getEnvironmentVariable ("PATH", {}), ":", {}))
        if (d.isNotEmpty() && juce::File::isAbsolutePath (d)) if (auto f = juce::File (d).getChildFile (name); f.existsAsFile()) return f;
    return {};
   #endif
}

void prepareChildEnvironment()
{
   #if JUCE_WINDOWS
    const auto dir = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getParentDirectory().getFullPathName();
    const auto path = juce::SystemStats::getEnvironmentVariable ("PATH", {});
    if (! path.containsIgnoreCase (dir)) SetEnvironmentVariableW (L"PATH", (dir + ";" + path).toWideCharPointer());
    SetEnvironmentVariableW (L"PYTHONUTF8", L"1");
    SetEnvironmentVariableW (L"PYTHONIOENCODING", L"utf-8");
    SetEnvironmentVariableW (L"HF_HUB_DISABLE_SYMLINKS_WARNING", L"1");
    const auto threads = juce::String (juce::jmax (1, juce::SystemStats::getNumCpus() - 1));
    if (juce::SystemStats::getEnvironmentVariable ("OMP_NUM_THREADS", {}).isEmpty()) SetEnvironmentVariableW (L"OMP_NUM_THREADS", threads.toWideCharPointer());
    if (juce::SystemStats::getEnvironmentVariable ("MKL_NUM_THREADS", {}).isEmpty()) SetEnvironmentVariableW (L"MKL_NUM_THREADS", threads.toWideCharPointer());
   #endif
}

juce::StringArray graphicsAdapters (bool& softwareOnly)
{
    juce::StringArray out;
    softwareOnly = false;
   #if JUCE_WINDOWS
    using CreateFn = HRESULT (WINAPI*) (REFIID, void**);
    auto* lib = LoadLibraryW (L"dxgi.dll");
    if (lib == nullptr) return out;
    auto create = (CreateFn) (void*) GetProcAddress (lib, "CreateDXGIFactory1");
    IDXGIFactory1* f = nullptr;
    if (create != nullptr && SUCCEEDED (create (__uuidof (IDXGIFactory1), (void**) &f)) && f != nullptr)
    {
        bool anyHardware = false;
        IDXGIAdapter1* a = nullptr;
        for (UINT i = 0; f->EnumAdapters1 (i, &a) != DXGI_ERROR_NOT_FOUND; ++i)
        {
            DXGI_ADAPTER_DESC1 d {};
            if (SUCCEEDED (a->GetDesc1 (&d)))
            {
                const bool sw = (d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0 || (d.VendorId == 0x1414 && d.DeviceId == 0x8c);
                out.add (juce::String (d.Description).trim() + (sw ? juce::String::fromUTF8 (" (sin aceleración)") : juce::String()));
                if (! sw) anyHardware = true;
            }
            a->Release();
        }
        f->Release();
        softwareOnly = ! anyHardware;
    }
    FreeLibrary (lib);
   #endif
    return out;
}

#if JUCE_LINUX || JUCE_BSD
// Linux: la pila del hilo de la interfaz se toma con una señal (SIGUSR2) que ese hilo atiende llamando a
// backtrace(); el vigilante la espera y la convierte en «módulo+desplazamiento» (como en Windows), para poder
// saber con el archivo de símbolos en qué función estaba congelado (el «congelón» de varios segundos en Linux).
namespace
{
void* gTrace[40];
std::atomic<int> gTraceN { 0 };
std::atomic<bool> gTraceDone { false };
void onTraceSignal (int)
{
    const int saved = errno;
    gTraceN.store (backtrace (gTrace, 40));
    gTraceDone.store (true);
    errno = saved;
}
void installTraceHandler()
{
    static bool done = false;
    if (done) return;
    done = true;
    void* warm[2]; backtrace (warm, 2);   // la primera llamada carga libgcc: que no pase dentro de la señal
    struct sigaction sa {};
    sa.sa_handler = onTraceSignal;
    sigemptyset (&sa.sa_mask);
    sa.sa_flags = SA_RESTART;
    sigaction (SIGUSR2, &sa, nullptr);
}
}
#endif

void* captureCurrentThread()
{
   #if JUCE_LINUX || JUCE_BSD
    installTraceHandler();
    return new pthread_t (pthread_self());
   #elif JUCE_WINDOWS
    HANDLE h = nullptr;
    DuplicateHandle (GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &h,
                     THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, 0);
    return h;
   #else
    return nullptr;
   #endif
}

juce::String sampleThreadStack (void* thread)
{
   #if JUCE_WINDOWS
    if (thread == nullptr) return {};
    HANDLE th = (HANDLE) thread;
    DWORD64 pcs[32]; int n = 0;
    // mientras el hilo está parado no se reserva memoria (podría tener tomado el candado del montón)
    if (SuspendThread (th) == (DWORD) -1) return {};
    CONTEXT c {}; c.ContextFlags = CONTEXT_FULL;
    if (GetThreadContext (th, &c))
    {
        for (; n < 32 && c.Rip != 0; ++n)
        {
            pcs[n] = c.Rip;
            DWORD64 base = 0;
            auto* fe = RtlLookupFunctionEntry (c.Rip, &base, nullptr);
            if (fe == nullptr) { c.Rip = *(DWORD64*) c.Rsp; c.Rsp += 8; }   // función hoja
            else
            {
                void* handlerData = nullptr; DWORD64 frame = 0;
                RtlVirtualUnwind (UNW_FLAG_NHANDLER, base, c.Rip, fe, &c, &handlerData, &frame, nullptr);
            }
        }
    }
    ResumeThread (th);
    juce::String out;
    for (int i = 0; i < n; ++i)
    {
        HMODULE mod = nullptr;
        wchar_t name[MAX_PATH] = {};
        if (GetModuleHandleExW (GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR) pcs[i], &mod))
            GetModuleFileNameW (mod, name, MAX_PATH);
        out << juce::File (juce::String (name)).getFileName() << "+0x" << juce::String::toHexString ((juce::int64) (pcs[i] - (DWORD64) mod)) << " ";
    }
    return out.trim();
   #elif JUCE_LINUX || JUCE_BSD
    if (thread == nullptr) return {};
    gTraceDone.store (false);
    if (pthread_kill (*(pthread_t*) thread, SIGUSR2) != 0) return {};
    for (int i = 0; i < 40 && ! gTraceDone.load(); ++i) juce::Thread::sleep (5);
    if (! gTraceDone.load()) return {};
    juce::String out;
    const int n = gTraceN.load();
    for (int i = 2; i < n; ++i)   // las dos primeras son el manejador de la señal
    {
        Dl_info info {};
        if (dladdr (gTrace[i], &info) != 0 && info.dli_fname != nullptr)
            out << juce::File (juce::String (info.dli_fname)).getFileName() << "+0x"
                << juce::String::toHexString ((juce::int64) ((char*) gTrace[i] - (char*) info.dli_fbase)) << " ";
        else out << "0x" << juce::String::toHexString ((juce::int64) gTrace[i]) << " ";
    }
    return out.trim();
   #else
    juce::ignoreUnused (thread);
    return {};
   #endif
}
} // namespace torna::platform
