// TornaDJ — catálogos de música libre
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "free/FreeMusic.h"
#include "net/Http.h"
#include "library/FileNames.h"

namespace torna::freemusic
{
juce::String sourceName (Source s)
{
    switch (s)
    {
        case Source::Jamendo:  return "Jamendo";
        case Source::Archive:  return "Internet Archive";
        case Source::CcMixter: return "ccMixter";
        default: return {};
    }
}

bool Item::commercialOk() const
{
    const auto l = (license + " " + licenseUrl).toLowerCase();
    return ! (l.contains ("-nc") || l.contains (" nc") || l.contains ("noncommercial") || l.contains ("by-nc"));
}

juce::String licenseFromUrl (const juce::String& url)
{
    const auto u = url.toLowerCase();
    if (u.contains ("publicdomain/zero")) return "CC0";
    if (u.contains ("publicdomain/mark")) return juce::String::fromUTF8 ("Dominio público");
    const auto i = u.indexOf ("/licenses/");
    if (i < 0) return url.isEmpty() ? juce::String() : juce::String::fromUTF8 ("Ver licencia");
    auto parts = juce::StringArray::fromTokens (u.substring (i + 10), "/", "");
    parts.removeEmptyStrings();
    if (parts.isEmpty()) return "CC";
    juce::String s = "CC " + parts[0].toUpperCase();
    if (parts.size() > 1 && parts[1].containsOnly ("0123456789.")) s << " " << parts[1];
    return s;
}

juce::String jamendoUrl (const juce::String& q, const juce::String& clientId, int limit)
{
    return "https://api.jamendo.com/v3.0/tracks/?format=json&audiodownload_allowed=true&include=musicinfo+licenses&limit=" + juce::String (limit)
           + "&client_id=" + net::encode (clientId) + "&search=" + net::encode (q);
}
juce::String archiveSearchUrl (const juce::String& q, int limit)
{
    const auto query = "(" + q + ") AND mediatype:audio AND licenseurl:*creativecommons* AND (collection:netlabels OR collection:opensource_audio)";
    return "https://archive.org/advancedsearch.php?q=" + net::encode (query)
           + "&fl[]=identifier&fl[]=title&fl[]=creator&fl[]=licenseurl&fl[]=subject&rows=" + juce::String (limit) + "&output=json";
}
juce::String archiveFilesUrl (const juce::String& id) { return "https://archive.org/metadata/" + net::encode (id); }
juce::String ccMixterUrl (const juce::String& q, int limit)
{
    return "https://ccmixter.org/api/query?f=json&sort=rank&limit=" + juce::String (limit) + "&search=" + net::encode (q);
}

static juce::String str (const juce::var& v) { return v.isArray() ? (v.size() > 0 ? v[0].toString() : juce::String()) : v.toString(); }

std::vector<Item> parseJamendo (const juce::var& json, juce::String& error)
{
    std::vector<Item> out;
    if (auto* h = json["headers"].getDynamicObject())
        if (h->getProperty ("status").toString() != "success")
        {
            error = h->getProperty ("error_message").toString();
            if (error.containsIgnoreCase ("client")) error = juce::String::fromUTF8 ("Jamendo pide una clave (client_id) gratuita: créala en devportal.jamendo.com y pégala en esta ventana.");
            return out;
        }
    if (auto* arr = json["results"].getArray())
        for (auto& r : *arr)
        {
            Item it; it.source = Source::Jamendo;
            it.id = r["id"].toString(); it.title = r["name"].toString(); it.artist = r["artist_name"].toString();
            it.album = r["album_name"].toString(); it.duration = (double) r["duration"];
            it.licenseUrl = r["license_ccurl"].toString(); it.license = licenseFromUrl (it.licenseUrl);
            it.downloadUrl = r["audiodownload"].toString(); it.pageUrl = r["shareurl"].toString();
            if (auto* tags = r["musicinfo"]["tags"]["genres"].getArray()) if (! tags->isEmpty()) it.genre = (*tags)[0].toString();
            if (it.downloadUrl.isNotEmpty()) out.push_back (it);
        }
    return out;
}

std::vector<Item> parseArchiveSearch (const juce::var& json)
{
    std::vector<Item> out;
    if (auto* docs = json["response"]["docs"].getArray())
        for (auto& d : *docs)
        {
            Item it; it.source = Source::Archive; it.needsFiles = true;
            it.id = str (d["identifier"]); it.album = str (d["title"]); it.artist = str (d["creator"]);
            it.licenseUrl = str (d["licenseurl"]); it.license = licenseFromUrl (it.licenseUrl);
            it.genre = str (d["subject"]);
            it.pageUrl = "https://archive.org/details/" + it.id;
            if (it.id.isNotEmpty() && it.licenseUrl.isNotEmpty()) out.push_back (it);
        }
    return out;
}

std::vector<Item> parseArchiveFiles (const Item& album, const juce::var& json)
{
    std::vector<Item> out;
    const auto dir = json["dir"].toString(), server = json["server"].toString();
    juce::ignoreUnused (dir, server);
    if (auto* files = json["files"].getArray())
        for (auto& f : *files)
        {
            const auto fmt = f["format"].toString();
            const auto name = f["name"].toString();
            const bool mp3 = fmt.containsIgnoreCase ("MP3") && ! fmt.containsIgnoreCase ("64Kbps") && name.endsWithIgnoreCase (".mp3");
            const bool ogg = fmt.containsIgnoreCase ("Ogg") && name.endsWithIgnoreCase (".ogg");
            const bool flac = fmt.containsIgnoreCase ("Flac") && name.endsWithIgnoreCase (".flac");
            if (! mp3 && ! ogg && ! flac) continue;
            Item it = album; it.needsFiles = false;
            it.title = f["title"].toString().isNotEmpty() ? f["title"].toString() : juce::File (name).getFileNameWithoutExtension();
            if (f["artist"].toString().isNotEmpty()) it.artist = f["artist"].toString();
            if (f["album"].toString().isNotEmpty()) it.album = f["album"].toString();
            const auto len = f["length"].toString();
            if (len.contains (":")) { auto p = juce::StringArray::fromTokens (len, ":", ""); double v = 0; for (auto& x : p) v = v * 60 + x.getDoubleValue(); it.duration = v; }
            else it.duration = len.getDoubleValue();
            it.format = mp3 ? "mp3" : (ogg ? "ogg" : "flac");
            it.downloadUrl = "https://archive.org/download/" + net::encode (album.id) + "/" + net::encode (name).replace ("%2F", "/");
            it.id = album.id + "/" + name;
            out.push_back (it);
        }
    // si hay MP3 de una canción, no repetirla en OGG
    std::vector<Item> best;
    for (auto& it : out)
    {
        auto same = std::find_if (best.begin(), best.end(), [&] (const Item& b) { return b.title == it.title; });
        if (same == best.end()) best.push_back (it);
        else if (it.format == "mp3" && same->format != "mp3") *same = it;
    }
    return best;
}

std::vector<Item> parseCcMixter (const juce::var& json)
{
    std::vector<Item> out;
    if (auto* arr = json.getArray())
        for (auto& r : *arr)
        {
            Item it; it.source = Source::CcMixter;
            it.id = r["upload_id"].toString(); it.title = r["upload_name"].toString(); it.artist = r["user_name"].toString();
            it.licenseUrl = r["license_url"].toString();
            it.license = r["license_name"].toString().isNotEmpty() ? r["license_name"].toString() : licenseFromUrl (it.licenseUrl);
            if (! it.license.startsWithIgnoreCase ("CC") && it.licenseUrl.isNotEmpty()) it.license = licenseFromUrl (it.licenseUrl);
            it.pageUrl = r["file_page_url"].toString();
            it.bpm = (double) r["upload_extra"]["bpm"];
            if (auto* files = r["files"].getArray())
                for (auto& f : *files)
                {
                    const auto url = f["download_url"].toString();
                    const auto mime = f["file_format_info"]["mime_type"].toString();
                    if (url.endsWithIgnoreCase (".mp3") || mime == "audio/mpeg")
                    {
                        it.downloadUrl = url;
                        it.duration = juce::jmax (it.duration, (double) f["file_format_info"]["ps"].toString().upToFirstOccurrenceOf (":", false, false).getIntValue() * 60.0
                                                               + f["file_format_info"]["ps"].toString().fromFirstOccurrenceOf (":", false, false).getDoubleValue());
                        break;
                    }
                }
            if (it.downloadUrl.isNotEmpty()) out.push_back (it);
        }
    return out;
}

std::vector<Item> search (Source s, const juce::String& q, const juce::String& key, juce::String& error)
{
    std::vector<Item> out;
    if (q.trim().isEmpty()) { error = juce::String::fromUTF8 ("Escribe qué buscar (un género, un artista, un ambiente…)"); return out; }
    if (s == Source::Jamendo)
    {
        if (key.trim().isEmpty()) { error = juce::String::fromUTF8 ("Jamendo pide una clave (client_id) gratuita: créala en devportal.jamendo.com y pégala en esta ventana."); return out; }
        const auto r = net::get (jamendoUrl (q, key.trim()));
        if (! r.ok()) { error = r.error.isNotEmpty() ? r.error : "Jamendo: error " + juce::String (r.status); return out; }
        return parseJamendo (r.json(), error);
    }
    if (s == Source::CcMixter)
    {
        const auto r = net::get (ccMixterUrl (q));
        if (! r.ok()) { error = r.error.isNotEmpty() ? r.error : "ccMixter: error " + juce::String (r.status); return out; }
        return parseCcMixter (r.json());
    }
    const auto r = net::get (archiveSearchUrl (q, 12));
    if (! r.ok()) { error = r.error.isNotEmpty() ? r.error : "Internet Archive: error " + juce::String (r.status); return out; }
    for (auto& album : parseArchiveSearch (r.json()))
    {
        const auto m = net::get (archiveFilesUrl (album.id));
        if (! m.ok()) continue;
        for (auto& it : parseArchiveFiles (album, m.json())) out.push_back (it);
        if (out.size() > 80) break;
    }
    if (out.empty()) error = juce::String::fromUTF8 ("No se encontró nada con licencia libre para esa búsqueda");
    return out;
}

juce::File folderFor (Source s)
{
    return juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile (juce::String::fromUTF8 ("TornaDJ Música libre")).getChildFile (sourceName (s));
}

juce::File fileFor (const Item& it)
{
    auto name = (it.artist.isNotEmpty() ? it.artist + " - " : juce::String()) + (it.title.isNotEmpty() ? it.title : it.id);
    name = juce::File::createLegalFileName (name.replaceCharacters ("/\\", "--")).substring (0, 150).trim();
    return folderFor (it.source).getChildFile (name + "." + it.format);
}

juce::String attribution (const Item& it)
{
    juce::String s;
    s << "\"" << it.title << "\"" << (it.artist.isNotEmpty() ? " - " + it.artist : juce::String());
    s << " (" << sourceName (it.source) << (it.pageUrl.isNotEmpty() ? ", " + it.pageUrl : juce::String()) << ")";
    s << juce::String::fromUTF8 (" · Licencia: ") << (it.license.isNotEmpty() ? it.license : juce::String ("?"));
    if (it.licenseUrl.isNotEmpty()) s << " " << it.licenseUrl;
    return s;
}

bool download (const Item& it, juce::File& result, juce::String& error, std::function<bool()> cancelled)
{
    if (it.downloadUrl.isEmpty()) { error = juce::String::fromUTF8 ("Esta canción no se puede descargar"); return false; }
    result = fileFor (it);
    result.getParentDirectory().createDirectory();
    if (result.existsAsFile() && result.getSize() > 10000) return true;
    const auto tmp = result.withFileExtension (result.getFileExtension().substring (1) + ".part");
    const auto r = net::download (it.downloadUrl, tmp, 600, cancelled);
    if (! r.ok() || ! tmp.existsAsFile() || tmp.getSize() < 10000)
    {
        tmp.deleteFile();
        if (it.source == Source::CcMixter && (r.status == 403 || r.status == 401))
            error = juce::String::fromUTF8 ("ccMixter no deja descargar sus canciones desde programas, solo desde su página web (se abre en el navegador)");
        else
            error = r.error.isNotEmpty() ? r.error : juce::String::fromUTF8 ("La descarga falló (") + juce::String (r.status) + ")";
        return false;
    }
    tmp.moveFileTo (result);
    juce::String txt;
    txt << juce::String::fromUTF8 ("Descargada con TornaDJ desde ") << sourceName (it.source) << "\n\n"
        << attribution (it) << "\n\n"
        << (it.commercialOk() ? juce::String::fromUTF8 ("Esta licencia permite usarla en eventos pagados, citando al artista.")
                              : juce::String::fromUTF8 ("Licencia NO comercial (NC): no la uses en eventos pagados sin permiso del artista."))
        << "\n";
    result.withFileExtension ("licencia.txt").replaceWithText (txt, false, false, "\n");
    return true;
}
} // namespace torna::freemusic
