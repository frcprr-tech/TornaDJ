// TornaDJ — nombres de archivo con codificación antigua
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "FileNames.h"
#if ! JUCE_WINDOWS
 #include <dirent.h>
 #include <sys/stat.h>
#endif
#include <cstdio>
#include <cerrno>
#include <cstring>

namespace torna::filenames
{
static bool validUtf8 (const char* s)
{
    const auto* p = (const unsigned char*) s;
    while (*p)
    {
        int extra = 0;
        if (*p < 0x80) { ++p; continue; }
        if ((*p & 0xE0) == 0xC0) extra = 1;
        else if ((*p & 0xF0) == 0xE0) extra = 2;
        else if ((*p & 0xF8) == 0xF0) extra = 3;
        else return false;
        if (*p == 0xC0 || *p == 0xC1) return false;
        ++p;
        for (int i = 0; i < extra; ++i, ++p) if ((*p & 0xC0) != 0x80) return false;
    }
    return true;
}

// Windows-1252: 0x80-0x9F tienen caracteres propios (€, “, ”, –, …); el resto coincide con Latin-1
static const juce::juce_wchar cp1252[32] = { 0x20AC, 0xFFFD, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0xFFFD, 0x017D, 0xFFFD,
                                       0xFFFD, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0xFFFD, 0x017E, 0x0178 };

static juce::String fromCp1252 (const std::string& name)
{
    juce::String out;
    for (unsigned char c : name)
        out += (juce::juce_wchar) (c >= 0x80 && c < 0xA0 ? cp1252[c - 0x80] : c);
    return out;
}

juce::String readable (const std::string& raw)
{
    const auto slash = raw.find_last_of ('/');
    const auto dir = raw.substr (0, slash == std::string::npos ? 0 : slash);
    const auto name = raw.substr (slash == std::string::npos ? 0 : slash + 1);
    return (validUtf8 (dir.c_str()) ? juce::String::fromUTF8 (dir.c_str()) : fromCp1252 (dir)) + "/" + fromCp1252 (name);
}

#if JUCE_WINDOWS
// en Windows los nombres de archivo son siempre Unicode (UTF-16): no hay nombres «rotos» que reparar
std::vector<std::string> findBadNames (const juce::File&, bool, int) { return {}; }
int repair (const std::vector<std::string>&, juce::StringArray&) { return 0; }
#else
static void walk (const std::string& dir, bool recursive, std::vector<std::string>& out, int limit, int depth)
{
    if (depth > 40 || (int) out.size() >= limit) return;
    DIR* d = opendir (dir.c_str());
    if (d == nullptr) return;
    std::vector<std::string> subdirs;
    while (auto* e = readdir (d))
    {
        if (std::strcmp (e->d_name, ".") == 0 || std::strcmp (e->d_name, "..") == 0) continue;
        const std::string full = dir + "/" + e->d_name;
        if (! validUtf8 (e->d_name)) out.push_back (full);
        if (recursive)
        {
            struct stat st;
            if (lstat (full.c_str(), &st) == 0 && S_ISDIR (st.st_mode)) subdirs.push_back (full);
        }
    }
    closedir (d);
    for (auto& s : subdirs) walk (s, true, out, limit, depth + 1);
}

std::vector<std::string> findBadNames (const juce::File& folder, bool recursive, int limit)
{
    std::vector<std::string> out;
    walk (folder.getFullPathName().toStdString(), recursive, out, limit, 0);
    return out;
}

int repair (const std::vector<std::string>& raw, juce::StringArray& problems)
{
    int fixed = 0;
    // primero los más profundos, para que renombrar una carpeta no invalide las rutas de su interior
    auto sorted = raw;
    std::sort (sorted.begin(), sorted.end(), [] (const std::string& a, const std::string& b) { return a.size() > b.size(); });
    for (const auto& path : sorted)
    {
        const auto slash = path.find_last_of ('/');
        const std::string dir = path.substr (0, slash), name = path.substr (slash + 1);
        const std::string target = dir + "/" + fromCp1252 (name).toStdString();
        struct stat st;
        if (lstat (target.c_str(), &st) == 0) { problems.add (readable (path) + juce::String::fromUTF8 (": ya existe uno con el nombre corregido")); continue; }
        if (std::rename (path.c_str(), target.c_str()) == 0) ++fixed;
        else problems.add (readable (path) + ": " + juce::String::fromUTF8 (std::strerror (errno)));
    }
    return fixed;
}
#endif
} // namespace torna::filenames
