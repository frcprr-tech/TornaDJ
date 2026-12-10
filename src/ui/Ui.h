#pragma once

#include <map>
#include <algorithm>
#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_gui_extra/juce_gui_extra.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include "engine/AudioEngine.h"

namespace torna
{
/** Texto con acentos: los literales del código fuente están en UTF-8. */
inline juce::String T (const char* utf8) { return juce::String::fromUTF8 (utf8); }

namespace colours
{
    // modificables: el tema claro/oscuro los cambia (ver applyPalette)
    inline juce::Colour bg       { 0xff131417 };
    inline juce::Colour panel    { 0xff1c1e22 };
    inline juce::Colour panel2   { 0xff26292e };
    inline juce::Colour well     { 0xff0f1012 };
    inline juce::Colour line     { 0xff34383f };
    inline juce::Colour text     { 0xffdde1e6 };
    inline juce::Colour dim      { 0xff8b929c };
    inline juce::Colour deckA    { 0xff29b0d4 };
    inline juce::Colour deckB    { 0xffe14b52 };
    inline juce::Colour cue      { 0xfff0a43a };
    inline juce::Colour hot      { 0xffffd34d };
    inline juce::Colour loop     { 0xff5bd17a };
    inline juce::Colour rec      { 0xffff3b3b };

    inline juce::Colour deckC    { 0xff3ddc97 };
    inline juce::Colour deckD    { 0xffb57cff };
    inline bool light = false;
    inline int generation = 0;   // sube con cada cambio de tema: las imágenes guardadas se vuelven a dibujar
    inline juce::Colour forDeck (int d) { switch (d) { case 0: return deckA; case 1: return deckB; case 2: return deckC; default: return deckD; } }

    /** Los 15 colores del tema, en el orden de arriba. */
    inline std::array<juce::Colour*, 15> all() { return { &bg, &panel, &panel2, &well, &line, &text, &dim, &deckA, &deckB, &cue, &hot, &loop, &rec, &deckC, &deckD }; }
    inline std::array<juce::uint32, 15> palette (bool isLight)
    {
        if (! isLight) return { 0xff131417, 0xff1c1e22, 0xff26292e, 0xff0f1012, 0xff34383f, 0xffdde1e6, 0xff8b929c,
                                0xff29b0d4, 0xffe14b52, 0xfff0a43a, 0xffffd34d, 0xff5bd17a, 0xffff3b3b, 0xff3ddc97, 0xffb57cff };
        // modo día, rediseñado pensando en la vista: sin blanco puro (encandila), fondo gris cálido de brillo medio,
        // texto casi negro (contraste 10–13:1), texto secundario ≥ 5:1 y acentos oscurecidos para que se lean
        // sobre el panel (≥ 4,5:1, el mínimo de WCAG para texto) y lleven texto blanco encima (≥ 6:1)
        return { 0xffd5d3ce, 0xffe4e2dd, 0xffd9d6d0, 0xffefede8, 0xffb3afa7, 0xff22252a, 0xff4f5560,
                 0xff075f78, 0xffb3262e, 0xff8a4f00, 0xff705600, 0xff12632d, 0xffc01818, 0xff0a6645, 0xff6f40b5 };
    }
    /** Cambia los colores; devuelve la correspondencia antiguo → nuevo (para recolorear lo ya creado). */
    inline std::map<juce::uint32, juce::uint32> applyPalette (bool isLight)
    {
        std::map<juce::uint32, juce::uint32> map;
        const auto p = palette (isLight);
        auto ptrs = all();
        for (size_t i = 0; i < ptrs.size(); ++i) { map[ptrs[i]->getARGB()] = p[i]; *ptrs[i] = juce::Colour (p[i]); }
        light = isLight;
        ++generation;
        return map;
    }
}

/** Color de cada parte de la canción (intro, estrofa, subida, coro, puente, outro). */
inline juce::Colour sectionColour (int kind)
{
    static const juce::uint32 c[] = { 0xff6c8ebf, 0xff8fa3b0, 0xfff0a43a, 0xffff5a7a, 0xff9b7cff, 0xff5b8f7a };
    return juce::Colour (c[juce::jlimit (0, 5, kind)]);
}

inline juce::Font uiFont (float h, bool bold = false)
{
    return juce::Font (juce::FontOptions (h, bold ? juce::Font::bold : juce::Font::plain));
}

/** Carpeta de las grabaciones (REC, vídeo y mezclas editadas). Por defecto Música/TornaDJ Grabaciones;
    el asistente o Ajustes la cambian (se guarda como «recFolder»). Solo se toca desde el hilo de la interfaz. */
inline juce::File& recordingsFolderRef()
{
    static juce::File f = juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("TornaDJ Grabaciones");
    return f;
}
inline juce::File recordingsFolder() { return recordingsFolderRef(); }
/**
    Ventanas de TornaDJ: título propio (minimizar, pantalla completa, cerrar) dibujado por TornaDJ, igual en
    Windows y Linux. Abren en su tamaño normal (el de la última vez, siempre dentro de la pantalla); el botón del
    medio o doble clic en el título las pone a pantalla completa de verdad (tapando la barra de tareas) y otra vez
    a su tamaño. Recuerdan tamaño, lugar y si estaban a pantalla completa. (Fullscreen.cpp)
*/
void setupToolWindow (juce::DocumentWindow& w);
/** ¿La ruedita del ratón mueve perillas, deslizadores y el plato? De fábrica no: al bajar por una ventana
    con la ruedita se movían sin querer y no se sabía en qué valor estaban. Ajuste «wheelControls». */
inline std::atomic<bool>& wheelMovesControls() { static std::atomic<bool> v { false }; return v; }
/** Aplica ese ajuste a todos los deslizadores y perillas de esa ventana (y sus hijos). */
inline void applyWheelSetting (juce::Component& c)
{
    if (auto* s = dynamic_cast<juce::Slider*> (&c)) if (s->isScrollWheelEnabled() != wheelMovesControls().load()) s->setScrollWheelEnabled (wheelMovesControls().load());
    for (auto* ch : c.getChildren()) applyWheelSetting (*ch);
}
struct AppContext;
/** Pasa al motor el ecualizador del master guardado en los ajustes (MasterEq.cpp). */
void loadMasterEq (AppContext& ctx);
/** Ventanita para elegir una canción de la biblioteca escribiendo parte del nombre (SongPicker.cpp). */
void pickLibrarySong (AppContext& ctx, juce::Component& near, std::function<void (const juce::String&)> picked, bool onlyAudio = true);
/**
    Envuelve una página o panel en una zona con barra de desplazamiento: si su contenido no cabe a lo alto (ventana
    pequeña, pantalla pequeña), aparece el scroll; si cabe, se ve igual que siempre. Sirve para cualquier panel que
    coloque sus controles en resized(): se mide dónde termina el último control visible.
*/
class ScrollWrap : public juce::Component
{
public:
    explicit ScrollWrap (juce::Component* owned) : inner (owned)
    {
        setName (owned != nullptr ? owned->getName() : juce::String());
        vp.setViewedComponent (inner.get(), false);
        vp.setScrollBarsShown (true, false);
        vp.setScrollBarThickness (12);
        addAndMakeVisible (vp);
    }
    juce::Component* content() const { return inner.get(); }
    void resized() override
    {
        vp.setBounds (getLocalBounds());
        if (inner == nullptr) return;
        const int w = juce::jmax (0, getWidth() - vp.getScrollBarThickness());
        const int h = getHeight();
        inner->setBounds (0, 0, w, h);
        int bottom = 0;
        for (auto* c : inner->getChildren())
            if (c->isVisible()) bottom = juce::jmax (bottom, c->getBottom());
        if (bottom + 12 > h) inner->setBounds (0, 0, w, bottom + 16);
    }
private:
    std::unique_ptr<juce::Component> inner;
    juce::Viewport vp;
};
inline void setAccent (juce::Component& c, juce::Colour col) { c.getProperties().set ("accent", (juce::int64) col.getARGB()); }
inline juce::Colour getAccent (const juce::Component& c, juce::Colour fallback)
{
    const auto v = c.getProperties()["accent"];
    return v.isVoid() ? fallback : juce::Colour ((juce::uint32) (juce::int64) v);
}

/** Slider enlazado a un parámetro atómico del motor (se sincroniza si lo cambia el MIDI). */
class BoundSlider : public juce::Slider
{
public:
    BoundSlider() { setVelocityBasedMode (false); }
    void bind (std::atomic<float>* p, double minV, double maxV, double def)
    {
        param = p;
        setRange (minV, maxV, 0.0);
        setDoubleClickReturnValue (true, def);
        setValue (p->load(), juce::dontSendNotification);
        onValueChange = [this] { if (param != nullptr) param->store ((float) getValue()); };
    }
    void refresh()
    {
        if (param == nullptr || isMouseButtonDown()) return;
        const double v = param->load();
        if (std::abs (v - getValue()) > 1.0e-4) setValue (v, juce::dontSendNotification);
    }
private:
    std::atomic<float>* param = nullptr;
};

/** Perilla rotatoria con etiqueta debajo. */
class Knob : public juce::Component
{
public:
    Knob (const juce::String& labelText, juce::Colour accent, bool bipolar = true) : label (labelText)
    {
        slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        slider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        slider.setRotaryParameters (juce::MathConstants<float>::pi * 1.25f, juce::MathConstants<float>::pi * 2.75f, true);
        slider.setMouseDragSensitivity (180);
        slider.getProperties().set ("bipolar", bipolar);
        setAccent (slider, accent);
        addAndMakeVisible (slider);
    }
    void paint (juce::Graphics& g) override
    {
        if (hideLabel) return;
        g.setColour (colours::dim);
        g.setFont (uiFont (10.0f));
        g.drawText (label, getLocalBounds().removeFromBottom (12), juce::Justification::centred, false);
    }
    void resized() override
    {
        auto r = getLocalBounds();
        if (label.isNotEmpty() && ! hideLabel) r.removeFromBottom (12);
        const int s = juce::jmin (r.getWidth(), r.getHeight());
        slider.setBounds (r.withSizeKeepingCentre (s, s));
    }
    BoundSlider slider;
    juce::String label;
    bool hideLabel = false;   // en espacios muy bajos (4 canales en poca altura) solo la perilla; el nombre sale en la ayuda
};

/** Botón que avisa al pulsar y al soltar (CUE, empujones de pitch) y admite clic derecho. */
class PressButton : public juce::TextButton
{
public:
    using juce::TextButton::TextButton;
    std::function<void()> onPress, onRelease, onSecondary;
    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu() || e.mods.isShiftDown()) { if (onSecondary) onSecondary(); return; }
        juce::TextButton::mouseDown (e);
        if (onPress) onPress();
    }
    void mouseUp (const juce::MouseEvent& e) override
    {
        juce::TextButton::mouseUp (e);
        if (! e.mods.isPopupMenu() && onRelease) onRelease();
    }
};

/** Medidor de nivel vertical u horizontal con caída suave. */
class LevelMeter : public juce::Component
{
public:
    explicit LevelMeter (bool horizontalLayout = false) : horizontal (horizontalLayout) {}
    void setLevel (float peak)
    {
        const float db = gainToDb (peak);
        const float v = juce::jlimit (0.0f, 1.0f, (db + 48.0f) / 48.0f);
        level = juce::jmax (v, level - 0.025f);
        repaint();
    }
    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat();
        g.setColour (juce::Colours::black);
        g.fillRoundedRectangle (r, 2.0f);
        const int segments = 16;
        for (int i = 0; i < segments; ++i)
        {
            const float f = (i + 0.5f) / segments;
            const auto col = f > 0.88f ? juce::Colour (0xffe8473f) : (f > 0.65f ? juce::Colour (0xffe8d84a) : juce::Colour (0xff3fcf72));
            juce::Rectangle<float> seg;
            if (horizontal) seg = { r.getX() + r.getWidth() * i / segments + 1, r.getY() + 1, r.getWidth() / segments - 2, r.getHeight() - 2 };
            else            seg = { r.getX() + 1, r.getBottom() - r.getHeight() * (i + 1) / segments + 1, r.getWidth() - 2, r.getHeight() / segments - 2 };
            g.setColour (f <= level ? col : col.withAlpha (0.10f));
            g.fillRect (seg);
        }
    }
private:
    bool horizontal;
    float level = 0.0f;
};

/** Suaviza la posición publicada por el motor para que las ondas se desplacen sin saltos. */
struct PositionSmoother
{
    double lastRaw = -1.0, rawTime = 0.0, display = 0.0;
    double update (const DeckState& s)
    {
        const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
        const double raw = s.position.load();
        if (raw != lastRaw) { lastRaw = raw; rawTime = now; }
        const bool playing = s.playing.load();
        const double predicted = playing ? raw + juce::jmin (0.1, now - rawTime) * s.tempo.load() : raw;
        // persecución suave para absorber el desfase entre bloques de audio
        display = (playing && std::abs (predicted - display) < 0.25) ? display + (predicted - display) * 0.35 : predicted;
        return display;
    }
};

class Library;
class TrackLoader;
class MidiMapper;
class HidBridge;

/** Mayúsculas que también cambian las vocales con tilde (toUpperCase de JUCE no lo hace). */
inline juce::String upperEs (const juce::String& s)
{
    auto r = s.toUpperCase();
    const char* lo[] = { "á", "é", "í", "ó", "ú", "ñ", "ü" }; const char* up[] = { "Á", "É", "Í", "Ó", "Ú", "Ñ", "Ü" };
    for (int i = 0; i < 7; ++i) r = r.replace (juce::String::fromUTF8 (lo[i]), juce::String::fromUTF8 (up[i]));
    return r;
}

/** Marcas de cada canción en las listas: si ya tiene letra y si ya tiene stems de IA (se miran una vez y se guardan). */
class MediaMarks
{
public:
    enum { Lyrics = 1, HqStems = 2 };
    int get (const juce::String& path);
    void invalidate (const juce::String& path) { const juce::ScopedLock sl (lock); cache.erase (path); }
    void clear() { const juce::ScopedLock sl (lock); cache.clear(); }
    /** Colores: letra = ámbar, stems IA = violeta, las dos (lista para karaoke) = rosa. */
    static juce::Colour colourFor (int marks, juce::Colour normal);
    static void drawBadges (juce::Graphics& g, int marks, juce::Rectangle<int> area);
private:
    juce::CriticalSection lock;
    std::map<juce::String, int> cache;
};

/** Tareas en segundo plano (análisis, stems, letras, descargas…) en un solo sitio, con progreso y cancelar. Segura entre hilos. */
class TaskCenter
{
public:
    struct Task { int id = 0; juce::String title, detail; float progress = -1.0f; bool done = false, failed = false; double ended = 0; std::function<void()> cancel; };
    int begin (const juce::String& title, std::function<void()> cancel = {})
    {
        const juce::ScopedLock sl (lock);
        Task t; t.id = ++nextId; t.title = title; t.cancel = std::move (cancel);
        tasks.push_back (t);
        trim();
        return t.id;
    }
    void progress (int id, float p, const juce::String& detail = {})
    {
        const juce::ScopedLock sl (lock);
        for (auto& t : tasks) if (t.id == id) { t.progress = p; if (detail.isNotEmpty()) t.detail = detail; }
    }
    void end (int id, const juce::String& result, bool failed = false)
    {
        const juce::ScopedLock sl (lock);
        for (auto& t : tasks) if (t.id == id) { t.done = true; t.failed = failed; t.progress = 1.0f; t.detail = result; t.cancel = nullptr; t.ended = juce::Time::getMillisecondCounterHiRes() * 0.001; }
    }
    void cancel (int id)
    {
        std::function<void()> c;
        { const juce::ScopedLock sl (lock); for (auto& t : tasks) if (t.id == id) c = t.cancel; }
        if (c) c();
    }
    std::vector<Task> snapshot() const { const juce::ScopedLock sl (lock); return tasks; }
    int running() const { const juce::ScopedLock sl (lock); int n = 0; for (auto& t : tasks) n += t.done ? 0 : 1; return n; }
    void clearDone() { const juce::ScopedLock sl (lock); tasks.erase (std::remove_if (tasks.begin(), tasks.end(), [] (const Task& t) { return t.done; }), tasks.end()); }
private:
    void trim() { while (tasks.size() > 40) { auto it = std::find_if (tasks.begin(), tasks.end(), [] (const Task& t) { return t.done; }); if (it == tasks.end()) break; tasks.erase (it); } }
    mutable juce::CriticalSection lock;
    std::vector<Task> tasks;
    int nextId = 0;
};

/** Historial de avisos (lo que sale un momento abajo queda guardado aquí). */
class NoticeLog
{
public:
    struct Notice { juce::Time when; juce::String text; };
    void add (const juce::String& t) { const juce::ScopedLock sl (lock); items.push_back ({ juce::Time::getCurrentTime(), t }); if (items.size() > 200) items.erase (items.begin()); ++unread; }
    std::vector<Notice> all() const { const juce::ScopedLock sl (lock); return items; }
    int unread = 0;
private:
    mutable juce::CriticalSection lock;
    std::vector<Notice> items;
};

/** Referencias compartidas por todas las vistas. */
class Broadcaster;
namespace cdsource { class Player; }
namespace eqcurves { class Book; }

struct AppContext
{
    AudioEngine& engine;
    Library& library;
    juce::AudioDeviceManager& devices;
    juce::ApplicationProperties& props;
    MidiMapper& midi;
    std::function<void (int deck, const juce::File&)> loadFile;
    std::function<void (const juce::String&)> notify;
    std::function<void (const juce::String&)> notifyImportant;   // aviso que dura más y no lo tapan otros (resúmenes)
    /** Aviso de «tarea larga terminada»: dentro de TornaDJ y, si la ventana no está delante, también en el escritorio. */
    std::function<void (const juce::String&)> notifyDone;
    std::array<PositionSmoother, kNumDecks> smoothers;
    std::array<double, kNumDecks> displayPos {};
    std::array<juce::String, kNumDecks> stemStatus;
    Broadcaster* broadcaster = nullptr;
    HidBridge* hid = nullptr;
    cdsource::Player* cd = nullptr;   // el CD de la unidad (para que suene directamente)
    eqcurves::Book* curves = nullptr; // curvas de ecualización por género («Sonido parejo»)
    std::function<void()> curvesChanged;   // volver a aplicar las curvas a lo que suena
    std::function<void (const juce::StringArray& paths)> openSoundLab;   // curvas, comparar antes y después, guardar procesadas
    std::function<void (const juce::StringArray& paths)> openRestore;    // taller de restauración
    std::function<void (const juce::StringArray& paths)> openConverter;  // convertidor de audio (MP3, FLAC, WAV…)
    std::function<void()> lockApp;         // modo bar: bloquear con clave
    MediaMarks marks;
    TaskCenter tasks;
    NoticeLog notices;
    /** Busca en Internet (LRCLIB) la letra de varias canciones, en segundo plano. */
    std::function<void (const juce::StringArray& paths)> fetchLyrics;
    /** Menú «USB / CD de audio / CD de MP3 / disco de datos» para cualquier grupo de canciones. */
    std::function<juce::PopupMenu (const juce::String& title, const juce::StringArray& paths)> exportMenu;
    /** Revisar la salud de unas canciones (en segundo plano) y ver el informe. */
    std::function<void (const juce::StringArray& paths, const juce::String& title)> checkHealth;
    std::function<void()> healthReport;
    std::function<void (const juce::File& folder)> addLibraryFolder;
    std::function<void()> listsChanged;
    std::function<void()> libraryChanged;   // volvieron canciones a la biblioteca: refrescar la vista y el árbol y buscar las nuevas
    std::function<void (const juce::String& path)> revealInLibrary;   // «Ver en la biblioteca»
    std::function<void (const juce::String& path)> showHealthOf;      // informe de salud de una canción   // se crearon listas o cambiaron: repintar el árbol   // a «Carpetas de música», sin cambiar la vista
    std::function<void()> marksChanged;   // repintar las listas
    std::function<void (int deck)> wantHqStems;   // pide stems de IA (Demucs) para un plato, si no los tiene   // controladora HID conectada (sin MIDI)
    bool karaoke = false;
    std::function<void (bool on)> setKaraoke;
    std::function<void (const juce::StringArray& paths)> prepareStems;   // stems de IA por adelantado (biblioteca, cola del automix)   // encender/apagar el karaoke de verdad (botón, cantantes, menú: lo mismo)
    std::function<void()> openRequests;
    std::function<void()> openEnergy;     // mapa de energía
    std::function<void (const juce::File&)> karaokeSignUp;   // apuntar un cantante con esta canción
    std::function<void()> openKaraoke;    // cola de cantantes   // ventana de peticiones del público   // modo karaoke: letras en el vídeo y voz silenciada (si hay stems)
    std::function<void()> toggleBroadcast;
    /** Ejecuta la primera acción de la paleta (Ctrl+K) que coincide con el texto (lo usan los Ajustes). */
    std::function<void (const juce::String&)> runCommand;
    std::function<void()> settingsChanged;   // algo cambió en los Ajustes: vuelve a leerlo (vídeo, letra…)
    /** Puntos del automix de la canción cargada en cada plato (s, -1 = automático) y cómo cambiarlos. */
    std::array<double, kNumDecks> mixIn { -1, -1, -1, -1 }, mixOut { -1, -1, -1, -1 };
    std::function<void (int deck, double mixIn, double mixOut)> setMixPoints;

    // --- 4 platos: a cada lado se ve uno de dos «pisos» (izquierda A o C, derecha B o D) ---
    bool fourDecks = false;
    /** Vista esencial: sin la pestaña VÍDEO, sin EN VIVO y sin los pads de STEMS (todo sigue en los menús). */
    bool essentialView = false;
    bool fourVisible = true;   // con 4 platos: los cuatro a la vista (compactos) en vez de por pisos A/C y B/D
    std::array<int, 2> layer { 0, 1 };
    bool isVisibleDeck (int d) const { return (fourDecks && fourVisible) || layer[(size_t) (d % 2)] == d; }
    std::function<void (int deck)> showDeck;
    /** SYNC con «deshacer»: pulsarlo otra vez antes de 3 s devuelve el tempo que tenía el plato. */
    std::function<void (int deck)> syncDeck;          // cambia el piso para que se vea ese plato
    /** Plato con el que se compara (SYNC, tonalidad): el que más suena de los demás; con 2 platos, el otro. */
    int partnerDeck (int d) const
    {
        int best = d ^ 1; float bestScore = -1.0f;
        for (int o = 0; o < (fourDecks ? kNumDecks : 2); ++o)
        {
            if (o == d || engine.getTrack (o) == nullptr) continue;
            auto& st = const_cast<AudioEngine&> (engine).state (o);
            auto& pp = const_cast<AudioEngine&> (engine).params (o);
            float score = (st.playing.load() ? 10.0f : 0.0f) + pp.volume.load() + (o == (d ^ 1) ? 0.5f : 0.0f);
            if (score > bestScore) { bestScore = score; best = o; }
        }
        return best;
    }
    // ventanas de la tanda 3
    std::function<void()> openRadios, openImport, openPlugins, openVoice;
    // tanda 4
    std::function<void()> openControllers, openVinyl;
    // tanda 5
    std::function<void()> openAssistant, openAi;
    std::function<void (const juce::File&)> makeLyrics;     // letra con IA para una canción
    std::function<void (const juce::File&)> editLyrics;     // escribir, corregir o quitar la letra a mano
    // tanda 6
    std::function<void()> openRemote, openLights, openSync, openSchool, openMixEditor, openFreeMusic, openRipCd;
    bool hideBpm = false;      // escuela DJ: entrenar el oído sin ver el BPM
    bool noSync = false;       // escuela DJ: SYNC desactivado durante el ejercicio
    /** Abre las entradas de la tarjeta (micrófono, vinilos): al menos «channels» canales. */
    std::function<bool (int channels)> enableInputs;
};

/** Tonalidad efectiva de un plato (con cambio de tono y, sin key lock, la variación por velocidad). -1 si se desconoce. */
inline int effectiveKey (AudioEngine& e, int deck)
{
    auto t = e.getTrack (deck);
    if (t == nullptr || t->analysis.key < 0) return -1;
    auto& p = e.params (deck);
    int semis = (int) std::lround (p.keyShift.load());
    if (! p.keylock.load()) semis += (int) std::lround (12.0 * std::log2 (juce::jmax (0.1, e.state (deck).tempo.load())));
    const int k = t->analysis.key;
    return (k >= 12 ? 12 : 0) + (((k % 12) + semis) % 12 + 12) % 12;
}

juce::String formatTime (double seconds, bool tenths = true);

/** Reloj de 24 h (14:05) o de 12 h (2:05 p. m.), según Ajustes → Mezcla. */
inline std::atomic<bool>& clock12h() { static std::atomic<bool> v { false }; return v; }
inline juce::String clockText (const juce::Time& t, bool seconds = false)
{
    if (! clock12h().load()) return t.formatted (seconds ? "%H:%M:%S" : "%H:%M");
    int h = t.getHours() % 12; if (h == 0) h = 12;
    return juce::String (h) + t.formatted (seconds ? ":%M:%S" : ":%M") + (t.getHours() < 12 ? " a. m." : " p. m.");
}
inline juce::String dateTimeText (const juce::Time& t) { return t.formatted ("%d/%m/%Y") + "  " + clockText (t); }
/** Muestra un aviso solo cuando no hay otro aviso modal abierto (así nunca se tapan dos a la vez). */
inline void showWhenNoModal (std::function<void()> show, int triesLeft = 600)
{
    if (juce::Component::getCurrentlyModalComponent() == nullptr || triesLeft <= 0) { show(); return; }
    juce::Timer::callAfterDelay (500, [show = std::move (show), triesLeft] () mutable { showWhenNoModal (std::move (show), triesLeft - 1); });
}

/** Las ventanas de diálogo grandes (editores, listas) llevan minimizar, maximizar y cerrar como las demás.
    No se usa en los avisos pequeños de confirmación (AlertWindow), que no tienen barra de título. */
class ToolDialog : public juce::DialogWindow
{
public:
    explicit ToolDialog (juce::DialogWindow::LaunchOptions& o, bool canMinimise = true)
        : juce::DialogWindow (o.dialogTitle, o.dialogBackgroundColour, o.escapeKeyTriggersCloseButton, true)
    {
        if (o.content.willDeleteObject()) setContentOwned (o.content.release(), true);
        else setContentNonOwned (o.content.release(), true);
        centreAroundComponent (o.componentToCentreAround, getWidth(), getHeight());
        setResizable (o.resizable, o.useBottomRightCornerResizer);
        setUsingNativeTitleBar (o.useNativeTitleBar);
        // antes de mostrarla (cambiarlos con la ventana abierta la vuelve a crear)
        setTitleBarButtonsRequired (canMinimise ? juce::DocumentWindow::allButtons
                                                : (juce::DocumentWindow::maximiseButton | juce::DocumentWindow::closeButton), false);
    }
    void closeButtonPressed() override { closeLater (this); }
    /** Cierra (y borra) la ventana que contiene a 'inside'. */
    static void closeLater (juce::Component* inside)
    {
        auto* w = inside == nullptr ? nullptr : (dynamic_cast<ToolDialog*> (inside) != nullptr ? inside : inside->findParentComponentOfClass<ToolDialog>());
        if (w == nullptr) return;
        if (w->isCurrentlyModal()) { w->exitModalState (0); return; }   // JUCE la borra al salir
        w->setVisible (false);
        juce::Component::SafePointer<juce::Component> sp (w);
        juce::MessageManager::callAsync ([sp] { delete sp.getComponent(); });
    }
};

/** Ventana de diálogo grande (editor, lista) con minimizar, maximizar y cerrar, que funcionan.
    No es «modal»: con JUCE, un cuadro modal que se minimiza (o que deja de verse un instante, como pasaba en
    Windows al ponerle los botones con la ventana ya abierta) se cierra solo; por eso Mi marca, Identificar y
    Emitir el vídeo se dibujaban un momento y desaparecían. */
inline juce::DialogWindow* launchWithAllButtons (juce::DialogWindow::LaunchOptions& o)
{
    // Si se abre desde otro cuadro que espera respuesta (p. ej. Identificar desde «Editar etiquetas»), tiene que
    // esperar respuesta también: si no, JUCE no deja hacer clic en ella. Entonces no lleva «minimizar».
    if (juce::Component::getCurrentlyModalComponent() != nullptr)
    {
        auto* m = new ToolDialog (o, false);
        m->enterModalState (true, nullptr, true);
        return m;
    }
    auto* w = new ToolDialog (o);
    w->setVisible (true);
    w->toFront (true);
    return w;
}

/** Casilla de búsqueda con una ✕ a la derecha que aparece cuando hay texto: un clic la vacía
    (y avisa con onTextChange, como si el usuario la hubiera borrado). Esc también la vacía. */
class SearchBox : public juce::TextEditor
{
public:
    SearchBox()
    {
        clearX.setTooltip (juce::String::fromUTF8 ("Borrar la búsqueda"));
        addAndMakeVisible (clearX);
        setBorder ({ 1, 1, 1, 26 });   // el texto no pasa por debajo de la ✕
    }
    void clearSearch()
    {
        if (isEmpty()) return;
        clear();
        if (onTextChange) onTextChange();
        grabKeyboardFocus();
        repaint();
    }
    void resized() override
    {
        juce::TextEditor::resized();
        const int sz = juce::jmin (22, getHeight() - 4);
        clearX.setBounds (getWidth() - sz - 4, (getHeight() - sz) / 2, sz, sz);
    }
private:
    struct ClearX : juce::Component, juce::SettableTooltipClient
    {
        explicit ClearX (SearchBox& o) : owner (o) { setMouseCursor (juce::MouseCursor::PointingHandCursor); }
        bool hitTest (int, int) override { return ! owner.isEmpty(); }
        void paint (juce::Graphics& g) override
        {
            if (owner.isEmpty()) return;
            auto r = getLocalBounds().toFloat().reduced (2.0f);
            g.setColour ((isMouseOver() ? colours::text : colours::dim).withAlpha (isMouseOver() ? 0.95f : 0.8f));
            g.fillEllipse (r);
            g.setColour (colours::well);
            const auto c = r.reduced (r.getWidth() * 0.3f);
            g.drawLine ({ c.getTopLeft(), c.getBottomRight() }, 1.8f);
            g.drawLine ({ c.getTopRight(), c.getBottomLeft() }, 1.8f);
        }
        void mouseEnter (const juce::MouseEvent&) override { repaint(); }
        void mouseExit (const juce::MouseEvent&) override { repaint(); }
        void mouseUp (const juce::MouseEvent& e) override { if (getLocalBounds().contains (e.getPosition())) owner.clearSearch(); }
        SearchBox& owner;
    };
    ClearX clearX { *this };
};

} // namespace torna
