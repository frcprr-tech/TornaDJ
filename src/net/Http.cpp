#include "Http.h"
#include "engine/Platform.h"

namespace torna::net
{
namespace
{
juce::File curlProgram()
{
    // Linux: /usr/bin/curl; Windows 10 y 11: C:\Windows\System32\curl.exe (viene con el sistema)
    static const juce::File found = platform::findProgram ("curl");
    return found.existsAsFile() ? found : platform::findProgram ("curl");
}

Response run (juce::StringArray args, const juce::File& out, int timeoutSeconds, std::function<bool()> cancelled = {})
{
    Response r;
    const auto curl = curlProgram();
    if (! curl.existsAsFile())
    {
       #if JUCE_WINDOWS
        r.error = juce::String::fromUTF8 ("falta curl.exe (viene con Windows 10 y 11 en C:\\Windows\\System32; actualiza Windows)");
       #else
        r.error = juce::String::fromUTF8 ("falta el programa curl (instálalo: sudo dnf install curl)");
       #endif
        return r;
    }
    juce::TemporaryFile tmp;
    const auto dest = out == juce::File() ? tmp.getFile() : out;
    args.insert (0, curl.getFullPathName());
    args.addArray ({ "-sS", "-L", "--compressed", "--max-time", juce::String (timeoutSeconds), "--connect-timeout", "10",
                     "-A", kUserAgent, "-o", dest.getFullPathName(), "-w", "%{http_code}" });
    juce::ChildProcess p;
    if (! p.start (args, juce::ChildProcess::wantStdOut | juce::ChildProcess::wantStdErr))
    {
        r.error = juce::String::fromUTF8 ("no se pudo ejecutar curl");
        return r;
    }
    juce::String outText;
    const auto t0 = juce::Time::getMillisecondCounter();
    while (p.isRunning())
    {
        char buf[512];
        const int n = p.readProcessOutput (buf, sizeof (buf));
        if (n > 0) outText += juce::String::fromUTF8 (buf, n);
        if (cancelled && cancelled()) { p.kill(); r.error = juce::String::fromUTF8 ("cancelado"); return r; }
        if (juce::Time::getMillisecondCounter() - t0 > (juce::uint32) (timeoutSeconds + 15) * 1000u) { p.kill(); break; }
        if (n <= 0) juce::Thread::sleep (5);
    }
    outText += p.readAllProcessOutput();
    p.waitForProcessToFinish (5000);
    const auto lines = juce::StringArray::fromLines (outText.trim());
    const auto last = lines.isEmpty() ? juce::String() : lines[lines.size() - 1].trim();
    r.status = last.containsOnly ("0123456789") ? last.getIntValue() : 0;
    if (r.status == 0)
    {
        auto msg = outText.trim();
        if (msg.containsIgnoreCase ("resolve host")) r.error = juce::String::fromUTF8 ("sin conexión a Internet (no se encuentra el servidor)");
        else if (msg.containsIgnoreCase ("timed out")) r.error = juce::String::fromUTF8 ("el servidor no respondió a tiempo");
        else if (msg.containsIgnoreCase ("connect")) r.error = juce::String::fromUTF8 ("no se pudo conectar con el servidor");
        else r.error = msg.isNotEmpty() ? msg.upToFirstOccurrenceOf ("\n", false, false) : juce::String::fromUTF8 ("sin conexión");
    }
    else if (r.status >= 400) r.error = juce::String::fromUTF8 ("el servidor respondió ") + juce::String (r.status);
    if (out == juce::File()) dest.loadFileAsData (r.body);
    return r;
}
} // namespace

bool available() { return curlProgram().existsAsFile(); }

juce::String encode (const juce::String& s) { return juce::URL::addEscapeChars (s, true); }

Response get (const juce::String& url, const juce::StringArray& headers, int timeoutSeconds)
{
    juce::StringArray a;
    for (auto& h : headers) a.addArray ({ "-H", h });
    a.add (url);
    return run (a, {}, timeoutSeconds);
}

Response postForm (const juce::String& url, const juce::StringPairArray& fields, int timeoutSeconds)
{
    juce::StringArray a;
    for (int i = 0; i < fields.size(); ++i)
        a.addArray ({ "--data-urlencode", fields.getAllKeys()[i] + "=" + fields.getAllValues()[i] });
    a.add (url);
    return run (a, {}, timeoutSeconds);
}

Response download (const juce::String& url, const juce::File& dest, int timeoutSeconds, std::function<bool()> cancelled)
{
    dest.getParentDirectory().createDirectory();
    auto r = run ({ "--fail", url }, dest, timeoutSeconds, cancelled);
    if (! r.ok()) dest.deleteFile();
    return r;
}
} // namespace torna::net
