// TornaDJ — peticiones del público
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "RequestServer.h"
#include <set>

namespace torna
{
static juce::String U (const char* s) { return juce::String::fromUTF8 (s); }

static juce::String fold (const juce::String& s)
{
    // búsqueda sin tildes ni mayúsculas: «cancion» encuentra «Canción»
    juce::String out;
    const juce::String from = U ("áàäâéèëêíìïîóòöôúùüûñç"), to = "aaaaeeeeiiiioooouuuunc";
    for (auto ch : s.toLowerCase()) { const int k = from.indexOfChar (ch); out += k >= 0 ? to[k] : ch; }
    return out;
}

bool RequestServer::start (int p)
{
    stop();
    listener.close();
    if (! listener.createListener (p)) return false;
    port = p;
    startThread();
    return true;
}

void RequestServer::stop()
{
    signalThreadShouldExit();
    stopThread (3000);         // la espera de conexiones es corta (200 ms): termina sola
    listener.close();
}

juce::StringArray RequestServer::localAddresses()
{
    // primero las redes que crea el propio equipo o el celular para la fiesta, luego la Wi-Fi o el cable de casa;
    // al final las redes internas de máquinas virtuales y Docker (192.168.122.x, 172.17.x), que el celular no ve
    auto score = [] (const juce::String& s)
    {
        if (s.startsWith ("192.168.137.") || s.startsWith ("10.42.0.")) return 6;   // zona Wi-Fi de Windows / de Linux (NetworkManager)
        if (s.startsWith ("172.20.10.")) return 5;                                    // punto de acceso del iPhone
        if (s.startsWith ("192.168.122.")) return 1;                                  // libvirt (virbr0)
        if (s.startsWith ("192.168.")) return 4;
        if (s.startsWith ("10.")) return 3;
        if (s.startsWith ("172.")) { const int b = s.fromFirstOccurrenceOf (".", false, false).getIntValue(); return b >= 16 && b <= 31 ? (b == 17 || b == 18 ? 1 : 2) : 2; }
        return 2;
    };
    std::vector<std::pair<int, juce::String>> v;
    for (const auto& a : juce::IPAddress::getAllAddresses (false))
    {
        const auto s = a.toString();
        if (s.startsWith ("127.") || s.startsWith ("169.254.") || s == "0.0.0.0") continue;
        bool dup = false; for (auto& e : v) dup = dup || e.second == s;
        if (! dup) v.push_back ({ score (s), s });
    }
    std::stable_sort (v.begin(), v.end(), [] (const auto& x, const auto& y) { return x.first > y.first; });
    juce::StringArray out;
    for (auto& e : v) out.add (e.second);
    return out;
}

juce::String RequestServer::localAddress()
{
    const auto all = localAddresses();
    return all.isEmpty() ? juce::String ("127.0.0.1") : all[0];
}

juce::String RequestServer::url() const { return "http://" + localAddress() + ":" + juce::String (port) + "/"; }

void RequestServer::setLibrary (std::vector<Song> songs) { const juce::ScopedLock sl (lock); library = std::move (songs); }

void RequestServer::setStatus (int id, int status)
{
    const juce::ScopedLock sl (lock);
    for (auto& r : reqs) if (r.id == id) r.status = status;
    ++changes;
}

void RequestServer::clearHandled()
{
    const juce::ScopedLock sl (lock);
    reqs.erase (std::remove_if (reqs.begin(), reqs.end(), [] (const Request& r) { return r.status >= 2; }), reqs.end());
    ++changes;
}

void RequestServer::run()
{
    while (! threadShouldExit())
    {
        // espera corta y repetida: así el hilo se entera enseguida de que debe terminar
        if (listener.waitUntilReady (true, 200) != 1) continue;
        std::unique_ptr<juce::StreamingSocket> c (listener.waitForNextConnection());
        if (c == nullptr) { if (threadShouldExit()) break; juce::Thread::sleep (50); continue; }
        // al cerrar, en Windows JUCE se conecta a sí mismo para despertar la espera: esa conexión vacía no se
        // atiende (antes se esperaban sus cabeceras 3 s y la ventana se congelaba al apagar las peticiones)
        if (threadShouldExit()) break;
        // petición HTTP mínima: solo GET, cabeceras hasta la línea en blanco
        juce::MemoryBlock hdr;
        char ch;
        const auto t0 = juce::Time::getMillisecondCounter();
        while (hdr.getSize() < 8192 && juce::Time::getMillisecondCounter() - t0 < 3000)
        {
            if (c->waitUntilReady (true, 500) <= 0) break;
            if (c->read (&ch, 1, false) != 1) break;
            hdr.append (&ch, 1);
            if (hdr.getSize() >= 4 && hdr.toString().endsWith ("\r\n\r\n")) break;
        }
        const auto req = hdr.toString();
        const auto line = req.upToFirstOccurrenceOf ("\r\n", false, false);
        const auto method = line.upToFirstOccurrenceOf (" ", false, false);
        const auto target = line.fromFirstOccurrenceOf (" ", false, false).upToFirstOccurrenceOf (" ", false, false);
        juce::String type;
        const auto body = handle (method, target, c->getHostName(), type);
        const auto bytes = body.toStdString();
        juce::String head;
        head << (body.isEmpty() ? "HTTP/1.1 404 Not Found\r\n" : "HTTP/1.1 200 OK\r\n")
             << "Content-Type: " << type << "\r\nContent-Length: " << (int) bytes.size()
             << "\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n";
        const auto h = head.toStdString();
        c->write (h.data(), (int) h.size());
        if (! bytes.empty()) c->write (bytes.data(), (int) bytes.size());
        c->close();
    }
}

static juce::String json (const juce::var& v) { return juce::JSON::toString (v, true); }

juce::String RequestServer::handle (const juce::String& method, const juce::String& target, const juce::String& ip, juce::String& type)
{
    type = "application/json; charset=utf-8";
    if (method != "GET") return {};
    const auto path = target.upToFirstOccurrenceOf ("?", false, false);
    juce::StringPairArray q;
    for (const auto& kv : juce::StringArray::fromTokens (target.fromFirstOccurrenceOf ("?", false, false), "&", ""))
        q.set (juce::URL::removeEscapeChars (kv.upToFirstOccurrenceOf ("=", false, false).replace ("+", " ")),
               juce::URL::removeEscapeChars (kv.fromFirstOccurrenceOf ("=", false, false).replace ("+", " ")));

    if (extra && (path.startsWith ("/dj") || path.startsWith ("/api/dj/")))
    {
        auto r = extra (path, q, ip, type);
        if (r.isNotEmpty()) return r;
    }
    if (path == "/" || path == "/index.html")
    {
        type = "text/html; charset=utf-8";
        extern const char* requestPageHtml;
        return juce::String::fromUTF8 (requestPageHtml);
    }
    if (path == "/api/libre")
    {
        // música libre: los invitados también pueden pedir canciones que no están en la biblioteca del DJ
        auto fn = freeSearch;
        if (! fn || ! allowFree.load()) return "[]";
        {
            const juce::ScopedLock sl (lock);
            auto& last = freeLastAsk[ip];
            const auto now = juce::Time::currentTimeMillis();
            if (now - last < 4000) return "[]";
            last = now;
        }
        const auto found = fn (q["q"].substring (0, 80));
        juce::Array<juce::var> out;
        const juce::ScopedLock sl (lock);
        for (auto& s : found)
        {
            const auto id = "L" + juce::String::toHexString (s.path.hashCode64());
            freeSongs[id] = s;
            auto* x = new juce::DynamicObject();
            x->setProperty ("id", id); x->setProperty ("t", s.title); x->setProperty ("a", s.artist); x->setProperty ("d", (int) s.duration);
            out.add (juce::var (x));
            if (out.size() >= 25) break;
        }
        return json (out);
    }
    const juce::ScopedLock sl (lock);
    if (path == "/api/estado")
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("sonando", nowPlaying);
        o->setProperty ("evento", eventName);
        juce::Array<juce::var> list;
        auto sorted = reqs;
        std::stable_sort (sorted.begin(), sorted.end(), [] (auto& a, auto& b) { return a.votes > b.votes; });
        for (auto& r : sorted)
        {
            if (r.status == 2) continue;
            auto* x = new juce::DynamicObject();
            x->setProperty ("id", r.id); x->setProperty ("t", r.title); x->setProperty ("a", r.artist);
            x->setProperty ("v", r.votes); x->setProperty ("e", r.status); x->setProperty ("q", r.who);
            x->setProperty ("yo", r.voters.count (ip) > 0);
            list.add (juce::var (x));
        }
        o->setProperty ("peticiones", list);
        return json (juce::var (o));
    }
    if (path == "/api/buscar")
    {
        const auto words = juce::StringArray::fromTokens (fold (q["q"]), " ", "");
        juce::Array<juce::var> out;
        if (! words.isEmpty())
            for (int i = 0; i < (int) library.size() && out.size() < 40; ++i)
            {
                const auto hay = fold (library[(size_t) i].title + " " + library[(size_t) i].artist + " "
                                       + juce::File (library[(size_t) i].path).getFileNameWithoutExtension());
                bool all = true;
                for (auto& w : words) if (! hay.contains (w)) { all = false; break; }
                if (! all) continue;
                auto* x = new juce::DynamicObject();
                x->setProperty ("id", i); x->setProperty ("t", library[(size_t) i].title); x->setProperty ("a", library[(size_t) i].artist);
                x->setProperty ("d", (int) library[(size_t) i].duration);
                out.add (juce::var (x));
            }
        return json (out);
    }
    if (path == "/api/pedir")
    {
        const auto sid = q["id"];
        auto* o = new juce::DynamicObject();
        Song s;
        if (sid.startsWith ("L")) { auto it = freeSongs.find (sid); if (it != freeSongs.end()) s = it->second; }
        else if (sid.isNotEmpty() && sid.getIntValue() >= 0 && sid.getIntValue() < (int) library.size()) s = library[(size_t) sid.getIntValue()];
        // petición libre: el invitado escribe el nombre (el DJ la pone desde donde la tenga: TIDAL, Deezer, YouTube…)
        if (s.path.isEmpty() && q["texto"].trim().length() >= 3)
        {
            const auto txt = q["texto"].trim().substring (0, 120);
            s.path = "texto:" + txt.toLowerCase();
            s.title = txt;
        }
        if (s.path.isEmpty()) { o->setProperty ("ok", false); o->setProperty ("msg", U ("Canción no encontrada")); return json (juce::var (o)); }
        for (auto& r : reqs)
            if (r.path == s.path && r.status <= 1)
            {
                // ya la pidió alguien: cuenta como voto
                if (r.voters.insert (ip).second) ++r.votes;
                ++changes;
                o->setProperty ("ok", true); o->setProperty ("msg", U ("¡Ya estaba pedida! Sumaste tu voto."));
                return json (juce::var (o));
            }
        int mine = 0;
        for (auto& r : reqs) if (r.status == 0 && r.requester == ip) ++mine;
        if (mine >= maxPerPerson.load())
        {
            o->setProperty ("ok", false); o->setProperty ("msg", U ("Ya tienes varias peticiones esperando. Espera a que suenen 😉"));
            return json (juce::var (o));
        }
        Request r;
        r.id = nextId++; r.path = s.path; r.title = s.title; r.artist = s.artist;
        r.who = q["quien"].substring (0, 30).trim(); r.note = q["nota"].substring (0, 80).trim();
        r.when = juce::Time::currentTimeMillis();
        r.voters.insert (ip);
        r.requester = ip;
        reqs.push_back (r);
        ++changes;
        o->setProperty ("ok", true); o->setProperty ("msg", U ("¡Pedida! El DJ la verá en su pantalla."));
        return json (juce::var (o));
    }
    if (path == "/api/votar")
    {
        const int id = q["id"].getIntValue();
        auto* o = new juce::DynamicObject();
        bool ok = false;
        for (auto& r : reqs) if (r.id == id && r.status <= 1 && r.voters.insert (ip).second) { ++r.votes; ok = true; }
        ++changes;
        o->setProperty ("ok", ok);
        return json (juce::var (o));
    }
    return {};
}
} // namespace torna
