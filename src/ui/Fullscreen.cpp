// TornaDJ — pantalla completa de verdad en Linux. AGPLv3.
#include "Fullscreen.h"
#include <thread>
#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <shellapi.h>
#endif
#if JUCE_LINUX || JUCE_BSD
 #include <dlfcn.h>
 #include <X11/Xlib.h>
#endif

namespace torna
{
#if JUCE_LINUX || JUCE_BSD
namespace
{
// Xlib se abre en tiempo de ejecución (como hace JUCE): TornaDJ no queda enlazado a libX11
struct X11Fns
{
    void* lib = nullptr;
    Display* (*openDisplay) (const char*) = nullptr;
    Atom (*internAtom) (Display*, const char*, Bool) = nullptr;
    Status (*sendEvent) (Display*, Window, Bool, long, XEvent*) = nullptr;
    int (*flush) (Display*) = nullptr;
    Window (*defaultRoot) (Display*) = nullptr;
    X11Fns()
    {
        lib = dlopen ("libX11.so.6", RTLD_LAZY | RTLD_LOCAL);
        if (lib == nullptr) return;
        openDisplay = (decltype (openDisplay)) dlsym (lib, "XOpenDisplay");
        internAtom = (decltype (internAtom)) dlsym (lib, "XInternAtom");
        sendEvent = (decltype (sendEvent)) dlsym (lib, "XSendEvent");
        flush = (decltype (flush)) dlsym (lib, "XFlush");
        defaultRoot = (decltype (defaultRoot)) dlsym (lib, "XDefaultRootWindow");
    }
    bool ok() const { return openDisplay && internAtom && sendEvent && flush && defaultRoot; }
    Display* display()
    {
        // conexión propia (una sola): los mensajes al gestor de ventanas no dependen de la de JUCE
        static Display* d = ok() ? openDisplay (nullptr) : nullptr;
        return d;
    }
};
X11Fns& x11() { static X11Fns f; return f; }

void netWmFullscreen (juce::ResizableWindow& w, bool on)
{
    auto& x = x11();
    auto* peer = w.getPeer();
    auto* d = x.display();
    if (peer == nullptr || d == nullptr) return;
    XEvent e {};
    e.xclient.type = ClientMessage;
    e.xclient.window = (Window) (juce::pointer_sized_uint) peer->getNativeHandle();
    e.xclient.message_type = x.internAtom (d, "_NET_WM_STATE", False);
    e.xclient.format = 32;
    e.xclient.data.l[0] = on ? 1 : 0;   // añadir / quitar
    e.xclient.data.l[1] = (long) x.internAtom (d, "_NET_WM_STATE_FULLSCREEN", False);
    e.xclient.data.l[2] = 0;
    e.xclient.data.l[3] = 1;            // pedido por una aplicación normal
    x.sendEvent (d, x.defaultRoot (d), False, SubstructureRedirectMask | SubstructureNotifyMask, &e);
    x.flush (d);
}
}
#endif

bool isTrueFullScreen (juce::ResizableWindow& w)
{
   #if JUCE_WINDOWS
    return (bool) w.getProperties().getWithDefault ("tornaFull", false);
   #else
    return w.isFullScreen();
   #endif
}

void setTrueFullScreen (juce::ResizableWindow& w, bool on)
{
   #if JUCE_WINDOWS
    // Windows: «maximizar» deja la barra de tareas a la vista (la ventana se limita al área libre).
    // Aquí la ventana, sin bordes, ocupa el monitor ENTERO; Windows entonces pone la barra de tareas detrás
    // mientras TornaDJ está delante (como hacen los reproductores de vídeo y los juegos).
    auto& props = w.getProperties();
    if (on)
    {
        if (! (bool) props.getWithDefault ("tornaFull", false))
        {
            const bool wasMax = w.isFullScreen();
            if (wasMax) w.setFullScreen (false);   // primero sin maximizar, o Windows la recorta al área libre
            const auto* d0 = juce::Desktop::getInstance().getDisplays().getDisplayForRect (w.getScreenBounds());
            // al salir vuelve a como estaba; si ya ocupaba todo (estado guardado de la vez anterior), queda maximizada
            const bool coveredAll = d0 != nullptr && w.getBounds().getWidth() >= d0->totalArea.getWidth() - 2 && w.getBounds().getHeight() >= d0->userArea.getHeight() - 2;
            props.set ("tornaPrev", wasMax || coveredAll ? juce::String() : w.getBounds().toString());
        }
        const auto* disp = juce::Desktop::getInstance().getDisplays().getDisplayForRect (w.getScreenBounds());
        if (disp == nullptr) return;
        props.set ("tornaFull", true);
        w.setBounds (disp->totalArea);
        w.toFront (true);
    }
    else if ((bool) props.getWithDefault ("tornaFull", false))
    {
        props.set ("tornaFull", false);
        const auto prev = juce::Rectangle<int>::fromString (props["tornaPrev"].toString());
        if (! prev.isEmpty()) w.setBounds (prev);
        else w.setFullScreen (true);
    }
    return;
   #endif
    if (! on)
    {
       #if JUCE_LINUX || JUCE_BSD
        netWmFullscreen (w, false);
       #endif
        w.setFullScreen (false);
        return;
    }
    const auto* disp = juce::Desktop::getInstance().getDisplays().getDisplayForRect (w.getScreenBounds());
    w.setFullScreen (true);
    if (disp != nullptr) w.setBounds (disp->totalArea);   // la pantalla entera, no solo el área libre
   #if JUCE_LINUX || JUCE_BSD
    netWmFullscreen (w, true);
   #endif
}

namespace
{
juce::PropertiesFile* windowStore = nullptr;

juce::String geometryKey (juce::Component& c)
{
    auto n = c.getName().trim();
    if (n.isEmpty()) n = "ventana";
    return "winGeom." + juce::String::toHexString (n.hashCode64());
}

// la ventana se queda dentro de alguna pantalla (si la pantalla de antes ya no está, o es más pequeña)
juce::Rectangle<int> keepOnScreen (juce::Rectangle<int> r)
{
    auto& displays = juce::Desktop::getInstance().getDisplays();
    const auto* d = displays.getDisplayForRect (r);
    if (d == nullptr) d = displays.getPrimaryDisplay();
    if (d == nullptr) return r;
    const auto area = d->userArea;
    if (r.getWidth() > area.getWidth()) r.setWidth (area.getWidth());
    if (r.getHeight() > area.getHeight()) r.setHeight (area.getHeight());
    return r.constrainedWithin (area);
}

void saveGeometry (juce::DocumentWindow& w)
{
    if (windowStore == nullptr || ! w.isVisible() || w.isMinimised() || w.isFullScreen()) return;
    auto& p = w.getProperties();
    const bool full = (bool) p.getWithDefault ("tdjChildFull", false);
    const auto key = geometryKey (w);
    if (! full) windowStore->setValue (key, w.getBounds().toString());
    windowStore->setValue (key + ".full", full);
}

// pone o quita la pantalla completa de verdad (tapa la barra de tareas de Windows y la barra de GNOME)
void applyChildFull (juce::DocumentWindow& w, bool on)
{
    auto& p = w.getProperties();

    p.set ("tdjBusy", true);
    if (on)
    {
        // el tamaño normal al que volver: el último que tuvo sin estar a pantalla completa (el «maximizar» de JUCE
        // ya la agrandó antes de llegar aquí, así que su tamaño actual no sirve)
        if (! (bool) p.getWithDefault ("tdjChildFull", false))
        {
            const auto normal = juce::Rectangle<int>::fromString (p["tdjNormal"].toString());
            p.set ("tdjPrev", (normal.isEmpty() ? w.getBounds() : normal).toString());
        }
        if (w.isFullScreen()) w.setFullScreen (false);
        p.set ("tdjChildFull", true);
        auto& displays = juce::Desktop::getInstance().getDisplays();
        const auto* d = displays.getDisplayForRect (w.getScreenBounds());
        if (d == nullptr) d = displays.getPrimaryDisplay();
        if (d != nullptr) w.setBounds (d->totalArea);
       #if JUCE_LINUX || JUCE_BSD
        netWmFullscreen (w, true);
       #endif
        w.toFront (true);
    }
    else
    {
        p.set ("tdjChildFull", false);
       #if JUCE_LINUX || JUCE_BSD
        netWmFullscreen (w, false);
       #endif
        if (w.isFullScreen()) w.setFullScreen (false);
        auto prev = juce::Rectangle<int>::fromString (p["tdjPrev"].toString());
        if (prev.isEmpty())
        {
            const auto* d = juce::Desktop::getInstance().getDisplays().getDisplayForRect (w.getScreenBounds());
            prev = d != nullptr ? d->userArea.reduced (d->userArea.getWidth() / 8, d->userArea.getHeight() / 8) : w.getBounds();
        }
        const auto target = keepOnScreen (prev);
        w.setBounds (target);
        // Con el equipo muy ocupado, el gestor de ventanas puede atender el «salir de pantalla completa» después
        // de nuestro cambio de tamaño y devolverla a pantalla completa: se vuelve a poner el tamaño normal un poco
        // después si sigue ocupando la pantalla entera (y no se pidió otra vez pantalla completa).
        juce::Component::SafePointer<juce::DocumentWindow> safe (&w);
        for (int delay : { 250, 800, 2000 })
            juce::Timer::callAfterDelay (delay, [safe, target]
            {
                if (safe == nullptr || (bool) safe->getProperties().getWithDefault ("tdjChildFull", false)) return;
                const auto* d = juce::Desktop::getInstance().getDisplays().getDisplayForRect (safe->getScreenBounds());
                if (d != nullptr && safe->getBounds().getWidth() >= d->totalArea.getWidth() - 2 && safe->getBounds().getHeight() >= d->totalArea.getHeight() - 2)
                {
                    safe->getProperties().set ("tdjBusy", true);
                   #if JUCE_LINUX || JUCE_BSD
                    netWmFullscreen (*safe, false);
                   #endif
                    if (safe->isFullScreen()) safe->setFullScreen (false);
                    safe->setBounds (target);
                    safe->getProperties().set ("tdjBusy", false);
                }
            });
    }
    p.set ("tdjBusy", false);
    p.set ("tdjChildSince", juce::Time::getMillisecondCounterHiRes());
    if (windowStore != nullptr) windowStore->setValue (geometryKey (w) + ".full", on);
}
}

void setWindowStateStore (juce::PropertiesFile* store) { windowStore = store; }

namespace
{
/** Barra de desplazamiento para ventanas que no caben en la pantalla: el contenido nunca se encoge por debajo
    del tamaño mínimo para el que se diseñó (así nada queda cortado ni montado); si la ventana es más chica,
    aparecen barras para desplazarse. */
struct ScrollHost : juce::Component
{
    ScrollHost (juce::Component* c, int mw, int mh) : inner (c), minW (mw), minH (mh)
    {
        setName ("TornaDJ scroll");
        vp.setViewedComponent (inner.get(), false);
        vp.setScrollBarsShown (true, true, true, true);
        addAndMakeVisible (vp);
        setSize (c->getWidth(), c->getHeight());
    }
    ~ScrollHost() override { vp.setViewedComponent (nullptr, false); }
    void resized() override
    {
        vp.setBounds (getLocalBounds());
        const int sb = vp.getScrollBarThickness();
        const bool needV = getHeight() < minH, needH = getWidth() < minW;
        inner->setSize (juce::jmax (minW, getWidth() - (needV ? sb : 0)), juce::jmax (minH, getHeight() - (needH ? sb : 0)));
    }
    std::unique_ptr<juce::Component> inner;
    juce::Viewport vp;
    int minW, minH;
};

/** Barras de desplazamiento: en las ventanas que se pueden cambiar de tamaño, siempre (si se achican por debajo de
    su tamaño de diseño, aparece la barra); en las de tamaño fijo, solo si no caben en la pantalla (portátiles de
    1366×768, pantallas con escala). */
void addScrollIfTooBig (juce::DocumentWindow& w)
{
    auto* c = w.getContentComponent();
    if (c == nullptr || dynamic_cast<ScrollHost*> (c) != nullptr || dynamic_cast<juce::Viewport*> (c) != nullptr
        || (bool) w.getProperties().getWithDefault ("tdjNoScroll", false)) return;
    const auto* d = juce::Desktop::getInstance().getDisplays().getDisplayForRect (w.getScreenBounds());
    if (d == nullptr) d = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
    if (d == nullptr) return;
    const int frameW = juce::jmax (0, w.getWidth() - c->getWidth()), frameH = juce::jmax (0, w.getHeight() - c->getHeight());
    int minW = c->getWidth(), minH = c->getHeight();
    if (auto* k = w.getConstrainer(); k != nullptr && w.isResizable() && k->getMinimumWidth() > 200 && k->getMinimumHeight() > 150)
    {
        minW = k->getMinimumWidth() - frameW;
        minH = k->getMinimumHeight() - frameH;
    }
    const auto area = d->userArea;
    // Las que se pueden agrandar y achicar llevan siempre la zona con barras: si achicas la ventana por debajo
    // del tamaño para el que se diseñó, aparece la barra en vez de montarse o cortarse lo de dentro.
    // Las de tamaño fijo, solo si no caben en la pantalla.
    if (! w.isResizable() && minW + frameW <= area.getWidth() && minH + frameH <= area.getHeight()) return;
    w.setContentComponent (nullptr, false, false);   // se suelta sin borrar: ahora es de la zona con barras
    w.setContentOwned (new ScrollHost (c, minW, minH), false);
    if (auto* k = w.getConstrainer())
        w.setResizeLimits (juce::jmin (k->getMinimumWidth(), 360), juce::jmin (k->getMinimumHeight(), 260),
                           juce::jmax (k->getMaximumWidth(), area.getWidth()), juce::jmax (k->getMaximumHeight(), area.getHeight()));
    w.setBounds (keepOnScreen (w.getBounds()));
}
}

juce::Component* windowContent (juce::ResizableWindow& w)
{
    auto* c = w.getContentComponent();
    if (auto* h = dynamic_cast<ScrollHost*> (c)) return h->inner.get();
    return c;
}

void childFullScreen (juce::DocumentWindow& w, bool on)
{
    if (on == (bool) w.getProperties().getWithDefault ("tdjChildFull", false)) return;
    applyChildFull (w, on);
}

void setupToolWindow (juce::DocumentWindow& w)
{
    auto& p = w.getProperties();
    if ((bool) p.getWithDefault ("tdjSetup", false) || (bool) p.getWithDefault ("tornaFree", false)) return;
    p.set ("tdjSetup", true);

    // el título con minimizar, pantalla completa y cerrar lo dibuja TornaDJ dentro de la ventana (como en la
    // principal): igual en Windows y en Linux, sin la barra del sistema
    if (w.isUsingNativeTitleBar()) w.setUsingNativeTitleBar (false);
    w.setTitleBarHeight (30);

    struct Watch : juce::ComponentListener, juce::Timer
    {
        explicit Watch (juce::DocumentWindow& w) : win (&w)
        {
            // Botón «pantalla completa» propio, en el lugar del maximizar de JUCE: en Linux JUCE no sabe si una
            // ventana sin barra del sistema está maximizada (se lo pregunta al gestor de ventanas), así que el
            // maximizar de JUCE no servía para volver al tamaño normal. Este botón decide por sí mismo.
            if (w.isResizable() && w.getMaximiseButton() != nullptr)
            {
                full.reset (w.getLookAndFeel().createDocumentWindowButton (juce::DocumentWindow::maximiseButton));
                if (full != nullptr)
                {
                    full->setTooltip (juce::String::fromUTF8 ("Pantalla completa (tapa también la barra de tareas) / tamaño normal"));
                    full->onClick = [this] { if (win != nullptr) applyChildFull (*win, ! (bool) win->getProperties().getWithDefault ("tdjChildFull", false)); };
                    w.juce::Component::addAndMakeVisible (*full);
                }
            }
            place();
            startTimer (250);
        }
        ~Watch() override { stopTimer(); }
        juce::DocumentWindow* win;
        std::unique_ptr<juce::Button> full;
        bool shown = false;
        void place()
        {
            if (win == nullptr || full == nullptr) return;
            if (auto* m = win->getMaximiseButton())
            {
                if (m->isVisible()) m->setVisible (false);
                if (full->getBounds() != m->getBounds()) full->setBounds (m->getBounds());
                full->toFront (false);
            }
            else full->setVisible (false);
        }
        void timerCallback() override { place(); }   // la ventana rehace sus botones (tema, tamaño): se vuelve a poner
        void componentVisibilityChanged (juce::Component& c) override
        {
            if (shown || ! c.isVisible()) return;
            shown = true;
            juce::Component::SafePointer<juce::Component> sp (&c);
            juce::MessageManager::callAsync ([sp]
            {
                auto* dw = dynamic_cast<juce::DocumentWindow*> (sp.getComponent());
                if (dw == nullptr || ! dw->isVisible()) return;
                // abre en su tamaño normal: el que tenía la última vez (o el de fábrica), siempre dentro de la pantalla
                auto& pr = dw->getProperties();
                pr.set ("tdjBusy", true);
                addScrollIfTooBig (*dw);   // si no cabe en esta pantalla, con barras de desplazamiento
                bool wasFull = false;
                if (windowStore != nullptr && dw->isResizable())
                {
                    const auto key = geometryKey (*dw);
                    const auto saved = juce::Rectangle<int>::fromString (windowStore->getValue (key));
                    if (! saved.isEmpty() && saved.getWidth() >= 200 && saved.getHeight() >= 120) dw->setBounds (keepOnScreen (saved));
                    wasFull = windowStore->getBoolValue (key + ".full", false);
                }
                dw->setBounds (keepOnScreen (dw->getBounds()));
                pr.set ("tdjNormal", dw->getBounds().toString());
                pr.set ("tdjBusy", false);
                if (wasFull) applyChildFull (*dw, true);
            });
        }
        void componentMovedOrResized (juce::Component& c, bool, bool) override
        {
            place();
            auto* dw = dynamic_cast<juce::DocumentWindow*> (&c);
            if (dw == nullptr || ! shown || dw->isMinimised()) return;
            auto& p = dw->getProperties();
            if ((bool) p.getWithDefault ("tdjBusy", false) || dw->isFullScreen()) return;
            if (! (bool) p.getWithDefault ("tdjChildFull", false))
            {
                p.set ("tdjNormal", dw->getBounds().toString());
                saveGeometry (*dw);
            }
        }
        void componentBeingDeleted (juce::Component& c) override { stopTimer(); win = nullptr; full.reset(); c.removeComponentListener (this); delete this; }
    };
    auto* watch = new Watch (w);
    w.addComponentListener (watch);
    if (w.isVisible()) watch->componentVisibilityChanged (w);
}

void setupOpenToolWindows (juce::Component& mainWindow)
{
    auto& desk = juce::Desktop::getInstance();
    for (int i = desk.getNumComponents(); --i >= 0;)
    {
        auto* dw = dynamic_cast<juce::DocumentWindow*> (desk.getComponent (i));
        if (dw == nullptr || dw == &mainWindow) continue;
        auto& p = dw->getProperties();
        if ((bool) p.getWithDefault ("tdjSetup", false) || (bool) p.getWithDefault ("tornaFree", false)) continue;
        setupToolWindow (*dw);
    }
}

void keepToolWindowsAbove (juce::Component& mainWindow)
{
   #if JUCE_WINDOWS
    auto* mainPeer = mainWindow.getPeer();
    if (mainPeer == nullptr) return;
    const auto mainHwnd = (HWND) mainPeer->getNativeHandle();
    auto& desk = juce::Desktop::getInstance();
    for (int i = desk.getNumComponents(); --i >= 0;)
    {
        auto* c = desk.getComponent (i);
        if (c == nullptr || c == &mainWindow || ! c->isVisible()) continue;
        if ((bool) c->getProperties().getWithDefault ("tornaFree", false)) continue;
        auto* peer = c->getPeer();
        if (peer == nullptr || (peer->getStyleFlags() & juce::ComponentPeer::windowIsTemporary) != 0) continue;   // menús, globos
        if (c->isAlwaysOnTop()) continue;
        const auto h = (HWND) peer->getNativeHandle();
        if (h == nullptr || h == mainHwnd || GetWindow (h, GW_OWNER) == mainHwnd) continue;
        SetWindowLongPtrW (h, GWLP_HWNDPARENT, (LONG_PTR) mainHwnd);
        SetWindowPos (h, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
   #else
    juce::ignoreUnused (mainWindow);
   #endif
}

bool openExternal (const juce::String& target)
{
   #if JUCE_WINDOWS
    AllowSetForegroundWindow (ASFW_ANY);   // el navegador (u otro programa) puede ponerse delante de TornaDJ
    const auto r = (INT_PTR) ShellExecuteW (nullptr, L"open", target.toWideCharPointer(), nullptr, nullptr, SW_SHOWNORMAL);
    return r > 32;
   #else
    if (juce::File::isAbsolutePath (target)) return juce::File (target).startAsProcess();
    return juce::URL (target).launchInDefaultBrowser();
   #endif
}

void revealInFileManager (const juce::File& file)
{
   #if JUCE_WINDOWS
    AllowSetForegroundWindow (ASFW_ANY);   // el Explorador puede ponerse delante de TornaDJ
    file.revealToUser();
   #elif JUCE_LINUX || JUCE_BSD
    const auto f = file;
    std::thread ([f]
    {
        const auto uri = juce::URL (f).toString (false);
        juce::ChildProcess p;
        const bool started = p.start (juce::StringArray { "dbus-send", "--session", "--print-reply", "--dest=org.freedesktop.FileManager1",
                                                          "--type=method_call", "/org/freedesktop/FileManager1",
                                                          "org.freedesktop.FileManager1.ShowItems", "array:string:" + uri, "string:" }, 0);
        const bool ok = started && p.waitForProcessToFinish (5000) && p.getExitCode() == 0;
        if (! ok)
        {
            if (started) p.kill();
            juce::MessageManager::callAsync ([f] { f.revealToUser(); });   // abre la carpeta (sin seleccionar)
        }
    }).detach();
   #else
    file.revealToUser();
   #endif
}
}
