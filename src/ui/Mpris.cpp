// TornaDJ — MPRIS (teclas multimedia) sobre libdbus cargada en tiempo de ejecución
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Mpris.h"
#if ! JUCE_LINUX
// MPRIS es de los escritorios Linux; en Windows las teclas multimedia llegan como teclas normales
namespace torna
{
Mpris::Mpris (Hooks h) : hooks (std::move (h)) {}
Mpris::~Mpris() {}
void Mpris::timerCallback() {}
void Mpris::handle (void*) {}
void Mpris::emitChanges (bool, bool) {}
} // namespace torna
#else
#include <dlfcn.h>
#include <unistd.h>
#include <cstring>

namespace torna
{
namespace
{
// --- lo mínimo de la API de libdbus (estable desde hace más de 15 años) ---
struct DBusError { const char* name; const char* message; unsigned int dummy; void* padding1; };
struct DBusMessageIter { void* d1; void* d2; uint32_t d3; int d4, d5, d6, d7, d8, d9, d10, d11; int pad1; void* pad2; void* pad3; void* spare[4]; };   // + reserva por si acaso
using dbus_bool_t = uint32_t;
enum { BUS_SESSION = 0, NAME_FLAG_DO_NOT_QUEUE = 4, MSG_METHOD_CALL = 1 };
enum { T_STRING = 's', T_OBJPATH = 'o', T_BOOL = 'b', T_DOUBLE = 'd', T_INT64 = 'x', T_VARIANT = 'v', T_ARRAY = 'a', T_DICT = 'e', T_INVALID = 0 };

struct Api
{
    void* lib = nullptr;
    void (*error_init) (DBusError*);
    void (*error_free) (DBusError*);
    void* (*bus_get_private) (int, DBusError*);
    void (*set_exit_on_disconnect) (void*, dbus_bool_t);
    int (*request_name) (void*, const char*, unsigned, DBusError*);
    dbus_bool_t (*read_write) (void*, int);
    void* (*pop_message) (void*);
    int (*msg_type) (void*);
    const char* (*msg_interface) (void*);
    const char* (*msg_member) (void*);
    void* (*new_method_return) (void*);
    void* (*new_error) (void*, const char*, const char*);
    void* (*new_signal) (const char*, const char*, const char*);
    dbus_bool_t (*iter_init) (void*, DBusMessageIter*);
    int (*iter_type) (DBusMessageIter*);
    void (*iter_basic) (DBusMessageIter*, void*);
    dbus_bool_t (*iter_next) (DBusMessageIter*);
    void (*iter_recurse) (DBusMessageIter*, DBusMessageIter*);
    void (*iter_init_append) (void*, DBusMessageIter*);
    dbus_bool_t (*append_basic) (DBusMessageIter*, int, const void*);
    dbus_bool_t (*open_container) (DBusMessageIter*, int, const char*, DBusMessageIter*);
    dbus_bool_t (*close_container) (DBusMessageIter*, DBusMessageIter*);
    dbus_bool_t (*send) (void*, void*, uint32_t*);
    void (*flush) (void*);
    void (*unref) (void*);
    void (*close) (void*);
    void (*conn_unref) (void*);

    bool load()
    {
        for (auto n : { "libdbus-1.so.3", "libdbus-1.so" }) if ((lib = dlopen (n, RTLD_NOW | RTLD_LOCAL)) != nullptr) break;
        if (lib == nullptr) return false;
        bool ok = true;
        auto get = [&] (auto& fn, const char* sym) { fn = reinterpret_cast<std::remove_reference_t<decltype (fn)>> (dlsym (lib, sym)); ok = ok && fn != nullptr; };
        get (error_init, "dbus_error_init"); get (error_free, "dbus_error_free");
        get (bus_get_private, "dbus_bus_get_private"); get (set_exit_on_disconnect, "dbus_connection_set_exit_on_disconnect");
        get (request_name, "dbus_bus_request_name"); get (read_write, "dbus_connection_read_write");
        get (pop_message, "dbus_connection_pop_message"); get (msg_type, "dbus_message_get_type");
        get (msg_interface, "dbus_message_get_interface"); get (msg_member, "dbus_message_get_member");
        get (new_method_return, "dbus_message_new_method_return"); get (new_error, "dbus_message_new_error");
        get (new_signal, "dbus_message_new_signal");
        get (iter_init, "dbus_message_iter_init"); get (iter_type, "dbus_message_iter_get_arg_type");
        get (iter_basic, "dbus_message_iter_get_basic"); get (iter_next, "dbus_message_iter_next");
        get (iter_recurse, "dbus_message_iter_recurse");
        get (iter_init_append, "dbus_message_iter_init_append"); get (append_basic, "dbus_message_iter_append_basic");
        get (open_container, "dbus_message_iter_open_container"); get (close_container, "dbus_message_iter_close_container");
        get (send, "dbus_connection_send"); get (flush, "dbus_connection_flush");
        get (unref, "dbus_message_unref"); get (close, "dbus_connection_close"); get (conn_unref, "dbus_connection_unref");
        return ok;
    }
};
Api& api() { static Api a; static bool tried = false; if (! tried) { tried = true; if (! a.load()) a.lib = nullptr; } return a; }

const char* kPath = "/org/mpris/MediaPlayer2";
const char* kRoot = "org.mpris.MediaPlayer2";
const char* kPlayer = "org.mpris.MediaPlayer2.Player";
const char* kProps = "org.freedesktop.DBus.Properties";

const char* kIntrospect = R"X(<!DOCTYPE node PUBLIC "-//freedesktop//DTD D-BUS Object Introspection 1.0//EN" "http://www.freedesktop.org/standards/dbus/1.0/introspect.dtd">
<node>
 <interface name="org.freedesktop.DBus.Introspectable"><method name="Introspect"><arg name="data" type="s" direction="out"/></method></interface>
 <interface name="org.freedesktop.DBus.Properties">
  <method name="Get"><arg type="s" direction="in"/><arg type="s" direction="in"/><arg type="v" direction="out"/></method>
  <method name="GetAll"><arg type="s" direction="in"/><arg type="a{sv}" direction="out"/></method>
  <method name="Set"><arg type="s" direction="in"/><arg type="s" direction="in"/><arg type="v" direction="in"/></method>
  <signal name="PropertiesChanged"><arg type="s"/><arg type="a{sv}"/><arg type="as"/></signal>
 </interface>
 <interface name="org.mpris.MediaPlayer2">
  <method name="Raise"/><method name="Quit"/>
  <property name="CanQuit" type="b" access="read"/><property name="CanRaise" type="b" access="read"/>
  <property name="HasTrackList" type="b" access="read"/><property name="Identity" type="s" access="read"/>
  <property name="DesktopEntry" type="s" access="read"/>
  <property name="SupportedUriSchemes" type="as" access="read"/><property name="SupportedMimeTypes" type="as" access="read"/>
 </interface>
 <interface name="org.mpris.MediaPlayer2.Player">
  <method name="Next"/><method name="Previous"/><method name="Pause"/><method name="PlayPause"/><method name="Stop"/><method name="Play"/>
  <method name="Seek"><arg type="x" direction="in"/></method>
  <method name="SetPosition"><arg type="o" direction="in"/><arg type="x" direction="in"/></method>
  <method name="OpenUri"><arg type="s" direction="in"/></method>
  <signal name="Seeked"><arg type="x"/></signal>
  <property name="PlaybackStatus" type="s" access="read"/><property name="Rate" type="d" access="read"/>
  <property name="Metadata" type="a{sv}" access="read"/><property name="Volume" type="d" access="readwrite"/>
  <property name="Position" type="x" access="read"/><property name="MinimumRate" type="d" access="read"/>
  <property name="MaximumRate" type="d" access="read"/><property name="CanGoNext" type="b" access="read"/>
  <property name="CanGoPrevious" type="b" access="read"/><property name="CanPlay" type="b" access="read"/>
  <property name="CanPause" type="b" access="read"/><property name="CanSeek" type="b" access="read"/>
  <property name="CanControl" type="b" access="read"/>
 </interface>
</node>)X";

// --- escritura de valores ---
struct Writer
{
    Api& a;
    void str (DBusMessageIter* it, const juce::String& s) { const auto u = s.toStdString(); const char* p = u.c_str(); a.append_basic (it, T_STRING, &p); }
    void variantStr (DBusMessageIter* it, const juce::String& s) { DBusMessageIter v; a.open_container (it, T_VARIANT, "s", &v); str (&v, s); a.close_container (it, &v); }
    void variantBool (DBusMessageIter* it, bool b) { DBusMessageIter v; a.open_container (it, T_VARIANT, "b", &v); dbus_bool_t x = b ? 1 : 0; a.append_basic (&v, T_BOOL, &x); a.close_container (it, &v); }
    void variantDouble (DBusMessageIter* it, double d) { DBusMessageIter v; a.open_container (it, T_VARIANT, "d", &v); a.append_basic (&v, T_DOUBLE, &d); a.close_container (it, &v); }
    void variantInt64 (DBusMessageIter* it, int64_t x) { DBusMessageIter v; a.open_container (it, T_VARIANT, "x", &v); a.append_basic (&v, T_INT64, &x); a.close_container (it, &v); }
    void variantStrArray (DBusMessageIter* it, const juce::StringArray& arr)
    {
        DBusMessageIter v, ar; a.open_container (it, T_VARIANT, "as", &v); a.open_container (&v, T_ARRAY, "s", &ar);
        for (auto& s : arr) str (&ar, s);
        a.close_container (&v, &ar); a.close_container (it, &v);
    }
    void variantObjPath (DBusMessageIter* it, const char* path)
    { DBusMessageIter v; a.open_container (it, T_VARIANT, "o", &v); a.append_basic (&v, T_OBJPATH, &path); a.close_container (it, &v); }
    void dictEntry (DBusMessageIter* dict, const char* key, std::function<void (DBusMessageIter*)> value)
    {
        DBusMessageIter e; a.open_container (dict, T_DICT, nullptr, &e);
        a.append_basic (&e, T_STRING, &key);
        value (&e);
        a.close_container (dict, &e);
    }
};

void writeMetadata (Writer& w, DBusMessageIter* it, const Mpris::State& s)
{
    DBusMessageIter v, dict;
    w.a.open_container (it, T_VARIANT, "a{sv}", &v);
    w.a.open_container (&v, T_ARRAY, "{sv}", &dict);
    const auto track = "/org/tornadj/pista/" + juce::String (s.serial);
    const auto trackStd = track.toStdString();
    w.dictEntry (&dict, "mpris:trackid", [&] (DBusMessageIter* e) { w.variantObjPath (e, s.loaded ? trackStd.c_str() : "/org/mpris/MediaPlayer2/TrackList/NoTrack"); });
    if (s.loaded)
    {
        w.dictEntry (&dict, "xesam:title", [&] (DBusMessageIter* e) { w.variantStr (e, s.title); });
        w.dictEntry (&dict, "xesam:artist", [&] (DBusMessageIter* e) { w.variantStrArray (e, { s.artist }); });
        if (s.album.isNotEmpty()) w.dictEntry (&dict, "xesam:album", [&] (DBusMessageIter* e) { w.variantStr (e, s.album); });
        if (s.length > 0) w.dictEntry (&dict, "mpris:length", [&] (DBusMessageIter* e) { w.variantInt64 (e, (int64_t) (s.length * 1.0e6)); });
        if (s.artUrl.isNotEmpty()) w.dictEntry (&dict, "mpris:artUrl", [&] (DBusMessageIter* e) { w.variantStr (e, s.artUrl); });
    }
    w.a.close_container (&v, &dict);
    w.a.close_container (it, &v);
}

void writeProperty (Writer& w, DBusMessageIter* it, const juce::String& iface, const juce::String& prop, const Mpris::State& s)
{
    if (iface == kRoot)
    {
        if (prop == "CanQuit") w.variantBool (it, false);
        else if (prop == "CanRaise") w.variantBool (it, true);
        else if (prop == "HasTrackList") w.variantBool (it, false);
        else if (prop == "Identity") w.variantStr (it, "TornaDJ");
        else if (prop == "DesktopEntry") w.variantStr (it, "org.tornadj.TornaDJ");
        else w.variantStrArray (it, {});
        return;
    }
    if (prop == "PlaybackStatus") w.variantStr (it, s.playing ? "Playing" : (s.loaded ? "Paused" : "Stopped"));
    else if (prop == "Metadata") writeMetadata (w, it, s);
    else if (prop == "Rate" || prop == "MinimumRate" || prop == "MaximumRate") w.variantDouble (it, 1.0);
    else if (prop == "Volume") w.variantDouble (it, s.volume);
    else if (prop == "Position") w.variantInt64 (it, (int64_t) (s.position * 1.0e6));
    else if (prop == "CanSeek") w.variantBool (it, false);
    else w.variantBool (it, true);   // CanGoNext, CanGoPrevious, CanPlay, CanPause, CanControl
}

const juce::StringArray& propsOf (const juce::String& iface)
{
    static const juce::StringArray root { "CanQuit", "CanRaise", "HasTrackList", "Identity", "DesktopEntry", "SupportedUriSchemes", "SupportedMimeTypes" };
    static const juce::StringArray player { "PlaybackStatus", "Rate", "Metadata", "Volume", "Position", "MinimumRate", "MaximumRate",
                                            "CanGoNext", "CanGoPrevious", "CanPlay", "CanPause", "CanSeek", "CanControl" };
    return iface == kRoot ? root : player;
}
} // namespace

Mpris::Mpris (Hooks h) : hooks (std::move (h))
{
    auto& a = api();
    if (a.lib == nullptr) return;
    DBusError err; a.error_init (&err);
    conn = a.bus_get_private (BUS_SESSION, &err);
    if (conn == nullptr) { a.error_free (&err); return; }
    a.set_exit_on_disconnect (conn, 0);
    // si ya hay otro TornaDJ, se usa un nombre con el número de proceso
    name = "org.mpris.MediaPlayer2.tornadj";
    if (a.request_name (conn, name.toRawUTF8(), NAME_FLAG_DO_NOT_QUEUE, &err) != 1)
    {
        a.error_free (&err); a.error_init (&err);
        name << ".instance" << (int) getpid();
        if (a.request_name (conn, name.toRawUTF8(), NAME_FLAG_DO_NOT_QUEUE, &err) != 1) { a.error_free (&err); a.close (conn); a.conn_unref (conn); conn = nullptr; return; }
    }
    a.error_free (&err);
    startTimer (40);
}

Mpris::~Mpris()
{
    stopTimer();
    if (conn != nullptr) { api().close (conn); api().conn_unref (conn); }
}

void Mpris::timerCallback()
{
    auto& a = api();
    a.read_write (conn, 0);
    for (int i = 0; i < 32; ++i)
    {
        void* msg = a.pop_message (conn);
        if (msg == nullptr) break;
        handle (msg);
        a.unref (msg);
    }
    if (hooks.state)
    {
        const auto s = hooks.state();
        const bool st = s.playing != last.playing || s.loaded != last.loaded;
        const bool meta = s.serial != last.serial || s.title != last.title || s.artUrl != last.artUrl;
        const bool vol = std::abs (s.volume - last.volume) > 0.005;
        last = s;
        if (st || meta || vol) emitChanges (st || vol, meta);
    }
}

void Mpris::handle (void* msg)
{
    auto& a = api();
    if (a.msg_type (msg) != MSG_METHOD_CALL) return;
    const juce::String iface (a.msg_interface (msg) != nullptr ? a.msg_interface (msg) : "");
    const juce::String member (a.msg_member (msg) != nullptr ? a.msg_member (msg) : "");
    Writer w { a };
    // argumentos de texto (Get / GetAll / Set)
    juce::StringArray args;
    double setValue = -1;
    {
        DBusMessageIter it;
        if (a.iter_init (msg, &it))
            do
            {
                const int t = a.iter_type (&it);
                if (t == T_STRING) { const char* s = nullptr; a.iter_basic (&it, &s); args.add (juce::String::fromUTF8 (s)); }
                else if (t == T_VARIANT) { DBusMessageIter v; a.iter_recurse (&it, &v); if (a.iter_type (&v) == T_DOUBLE) a.iter_basic (&v, &setValue); }
            } while (a.iter_next (&it));
    }
    void* reply = nullptr;
    const auto st = hooks.state ? hooks.state() : State();
    if (iface == "org.freedesktop.DBus.Introspectable" && member == "Introspect")
    {
        reply = a.new_method_return (msg);
        DBusMessageIter it; a.iter_init_append (reply, &it);
        a.append_basic (&it, T_STRING, &kIntrospect);
    }
    else if (iface == kProps && member == "Get" && args.size() >= 2)
    {
        if (! propsOf (args[0]).contains (args[1])) reply = a.new_error (msg, "org.freedesktop.DBus.Error.UnknownProperty", "propiedad desconocida");
        else
        {
            reply = a.new_method_return (msg);
            DBusMessageIter it; a.iter_init_append (reply, &it);
            writeProperty (w, &it, args[0], args[1], st);
        }
    }
    else if (iface == kProps && member == "GetAll" && args.size() >= 1)
    {
        reply = a.new_method_return (msg);
        DBusMessageIter it, dict; a.iter_init_append (reply, &it);
        a.open_container (&it, T_ARRAY, "{sv}", &dict);
        for (auto& p : propsOf (args[0]))
        {
            const auto key = p.toStdString();
            w.dictEntry (&dict, key.c_str(), [&] (DBusMessageIter* e) { writeProperty (w, e, args[0], p, st); });
        }
        a.close_container (&it, &dict);
    }
    else if (iface == kProps && member == "Set")
    {
        if (args.size() >= 2 && args[1] == "Volume" && setValue >= 0 && hooks.setVolume) hooks.setVolume (juce::jlimit (0.0, 1.5, setValue));
        reply = a.new_method_return (msg);
    }
    else if (iface == kRoot || iface == kPlayer || iface.isEmpty())
    {
        juce::MessageManager::callAsync ([this, member]
        {
            if (member == "PlayPause" && hooks.playPause) hooks.playPause();
            else if (member == "Play" && hooks.play) hooks.play();
            else if (member == "Pause" && hooks.pause) hooks.pause();
            else if (member == "Stop" && hooks.stop) hooks.stop();
            else if (member == "Next" && hooks.next) hooks.next();
            else if (member == "Previous" && hooks.previous) hooks.previous();
            else if (member == "Raise" && hooks.raise) hooks.raise();
        });
        reply = a.new_method_return (msg);
    }
    else reply = a.new_error (msg, "org.freedesktop.DBus.Error.UnknownMethod", "método desconocido");
    if (reply != nullptr) { a.send (conn, reply, nullptr); a.unref (reply); a.flush (conn); }
}

void Mpris::emitChanges (bool status, bool meta)
{
    auto& a = api();
    void* sig = a.new_signal (kPath, kProps, "PropertiesChanged");
    if (sig == nullptr) return;
    Writer w { a };
    DBusMessageIter it, dict, inval;
    a.iter_init_append (sig, &it);
    a.append_basic (&it, T_STRING, &kPlayer);
    a.open_container (&it, T_ARRAY, "{sv}", &dict);
    if (status)
    {
        w.dictEntry (&dict, "PlaybackStatus", [&] (DBusMessageIter* e) { writeProperty (w, e, kPlayer, "PlaybackStatus", last); });
        w.dictEntry (&dict, "Volume", [&] (DBusMessageIter* e) { writeProperty (w, e, kPlayer, "Volume", last); });
    }
    if (meta) w.dictEntry (&dict, "Metadata", [&] (DBusMessageIter* e) { writeMetadata (w, e, last); });
    a.close_container (&it, &dict);
    a.open_container (&it, T_ARRAY, "s", &inval);
    a.close_container (&it, &inval);
    a.send (conn, sig, nullptr);
    a.unref (sig);
    a.flush (conn);
}
} // namespace torna
#endif
