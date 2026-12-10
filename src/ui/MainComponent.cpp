#include <thread>
#include "MainComponent.h"
#include "../engine/Platform.h"
#include "video/VideoSources.h"
#include "Theme.h"
#include "Shortcuts.h"
#ifndef _WIN32
 #include <unistd.h>
#endif
#include "engine/Broadcast.h"
#include "engine/TagReader.h"
#include "engine/FFmpeg.h"
#include "video/Cover.h"
#include "engine/Structure.h"
#include "IdentifyPanel.h"
#include "engine/Lyrics.h"
#include "Fullscreen.h"
#include "LyricsEditor.h"
#include "Watchdog.h"
#include "HealthWindow.h"
#include "engine/Analyzer.h"
#include "ai/AiTools.h"
#include "SettingsWindow.h"
#include "midi/MidiMapper.h"
#include "BinaryData.h"

namespace torna
{
/** Hay una escritura de la sesión en curso (se hace en segundo plano). */
static std::atomic<bool>& sessionWriting() { static std::atomic<bool> w { false }; return w; }

// Registro del automix: siempre se guarda en ~/.local/share/TornaDJ/automix-registro.txt (máx. ~1 MB),
// para poder enviarlo si algo falla sin necesidad de abrir una terminal. Con TORNADJ_AUTOMIX_LOG=1 sale también en pantalla.
static void amLog (const juce::String& s)
{
    static const bool console = juce::SystemStats::getEnvironmentVariable ("TORNADJ_AUTOMIX_LOG", {}).isNotEmpty();
    const auto line = "[" + juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H:%M:%S") + "] " + s;
    if (console) std::cout << line.toStdString() << std::endl;
    static const juce::File file = Library::dataDirectory().getChildFile ("automix-registro.txt");
    if (file.getSize() > 1024 * 1024) { file.getSiblingFile ("automix-registro-anterior.txt").deleteFile(); file.moveFileTo (file.getSiblingFile ("automix-registro-anterior.txt")); }
    file.appendText (line + "\n", false, false, "\n");
}

// ================================================================================================
class MainComponent::Toast : public juce::Component
{
public:
    // dura según lo largo que sea (para que dé tiempo a leerlo: unos 15 caracteres por segundo, de 4 a 16 s);
    // con el ratón encima no se va; un clic lo cierra. Todos quedan en AJUSTES ▾ › Actividad.
    // Un aviso «importante» (por ejemplo el resumen de la biblioteca al abrir) dura más (25 s) y los que llegan
    // mientras tanto esperan su turno en vez de taparlo: antes el resumen desaparecía antes de poder leerlo.
    void show (const juce::String& m, bool important = false)
    {
        const auto now = juce::Time::getMillisecondCounter();
        if (isVisible() && currentImportant && now < until)
        {
            if (waiting.size() < 6) waiting.add (m);
            return;
        }
        text = m;
        currentImportant = important;
        until = now + (juce::uint32) (important ? 25000 : juce::jlimit (4000, 16000, 1500 + m.length() * 65));
        setVisible (true); repaint();
    }
    void tick()
    {
        if (! isVisible()) return;
        if (isMouseOver (true)) { until = juce::jmax (until, juce::Time::getMillisecondCounter() + 1500); return; }
        if (juce::Time::getMillisecondCounter() > until) next();
    }
    void next()
    {
        currentImportant = false;
        if (waiting.isEmpty()) { setVisible (false); return; }
        const auto m = waiting[0];
        waiting.remove (0);
        show (m);
    }
    void mouseDown (const juce::MouseEvent&) override { next(); }
    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat().reduced (1);
        g.setColour (colours::light ? colours::panel.withAlpha (0.96f) : juce::Colour (0xf02f333a));
        g.fillRoundedRectangle (r, 8.0f);
        g.setColour (colours::light ? colours::line : juce::Colour (0xff4a505a));
        g.drawRoundedRectangle (r, 8.0f, 1.0f);
        g.setColour (colours::text);
        g.setFont (uiFont (14.0f));
        g.drawFittedText (text, getLocalBounds().reduced (14, 4), juce::Justification::centred, 3);
    }
    juce::String text;
    juce::uint32 until = 0;
    bool currentImportant = false;
    juce::StringArray waiting;
};

class MainComponent::HelpOverlay : public juce::Component
{
public:
    HelpOverlay() { setVisible (false); }
    void mouseDown (const juce::MouseEvent&) override { setVisible (false); }
    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colours::black.withAlpha (0.65f));
        auto box = getLocalBounds().withSizeKeepingCentre (juce::jmin (1180, getWidth() - 40), juce::jmin (760, getHeight() - 40));
        g.setColour (colours::panel);
        g.fillRoundedRectangle (box.toFloat(), 10.0f);
        g.setColour (colours::line);
        g.drawRoundedRectangle (box.toFloat(), 10.0f, 1.0f);
        auto r = box.reduced (28, 20);
        g.setColour (colours::text);
        g.setFont (uiFont (22.0f, true));
        g.drawText (T ("Cómo usar TornaDJ"), r.removeFromTop (32), juce::Justification::centredLeft);
        g.setFont (uiFont (13.5f));
        const auto text = T (
            "CARGAR: arrastra una canción a un plato, botones A/B, doble clic o Ctrl+← / Ctrl+→.   PLAY ▶ reproduce. CUE: parado marca el punto (mantenlo para escuchar).\n"
            "SYNC iguala tempo y golpes.   PITCH cambia la velocidad (KEY mantiene el tono).   DISCO: arrástralo para scratch.   HOT CUES: clic guarda / salta, clic derecho borra.\n"
            "LOOP: el número es el largo en tiempos (‹ › lo cambian).   MEZCLADOR: GAIN, EQ, FILTRO y CUE para auriculares.   REC graba en Música/TornaDJ Grabaciones (o la carpeta que elijas en el asistente).\n"
            "AUTOMIX: arrastra canciones a la pestaña AUTOMIX y pulsa ▶ (Siguiente ⏭ salta).   AJUSTES ▾: ajustes, buscar, actividad, mini reproductor y manual.");
        g.drawFittedText (text, r.removeFromTop (78), juce::Justification::topLeft, 6, 1.0f);
        r.removeFromTop (8);
        g.setColour (colours::deckB);
        g.setFont (uiFont (15.0f, true));
        g.drawText (T ("ATAJOS DE TECLADO  (las letras solas no actúan mientras escribes en un buscador)"), r.removeFromTop (24), juce::Justification::centredLeft);
        r.removeFromTop (4);
        // tres columnas, por grupos, sacadas de la misma tabla que el manual y Ctrl+K
        const auto& list = shortcuts();
        const int colW = r.getWidth() / 3, lineH = 19;
        int col = 0, y = r.getY();
        juce::String lastGroup;
        const int perCol = ((int) list.size() + 6 * 2) / 3 + 1;
        int used = 0;
        for (const auto& sc : list)
        {
            const juce::String group (sc.group);
            const bool newGroup = group != lastGroup;
            if (used >= perCol && newGroup && col < 2) { ++col; y = r.getY(); used = 0; }
            const int x = r.getX() + col * colW;
            if (newGroup)
            {
                if (y != r.getY()) y += 4;
                g.setColour (colours::dim); g.setFont (uiFont (12.0f, true));
                g.drawText (upperEs (T (sc.group)), x, y, colW - 10, lineH, juce::Justification::centredLeft);
                y += lineH; ++used; lastGroup = group;
            }
            g.setColour (colours::text); g.setFont (uiFont (12.5f, true));
            g.drawText (juce::String::fromUTF8 (sc.keys), x, y, 118, lineH, juce::Justification::centredLeft);
            g.setColour (colours::text.withAlpha (0.85f)); g.setFont (uiFont (12.5f));
            g.drawFittedText (juce::String::fromUTF8 (sc.what), x + 120, y, colW - 130, lineH, juce::Justification::centredLeft, 1, 0.8f);
            y += lineH; ++used;
        }
        g.setColour (colours::dim); g.setFont (uiFont (12.0f));
        g.drawText (T ("Haz clic en cualquier sitio (o Esc) para cerrar.  La lista completa, explicada, está en el manual: capítulo «Atajos de teclado»."),
                    box.reduced (28, 10).removeFromBottom (20), juce::Justification::centredLeft);
    }
};

// ================================================================================================
class MainComponent::Header : public juce::Component
{
public:
    Header (MainComponent& o) : owner (o), ctx (o.ctx)
    {
        logo = juce::ImageCache::getFromMemory (BinaryData::icon256_png, BinaryData::icon256_pngSize);
        masterKnob.slider.bind (&ctx.engine.global().master, 0.0, 1.5, 1.0);
        masterKnob.slider.setTooltip ("Volumen master");
        addAndMakeVisible (masterKnob);
        addAndMakeVisible (meterL); addAndMakeVisible (meterR);

        auto setup = [this] (juce::TextButton& b, const juce::String& text, const juce::String& tip)
        {
            b.setButtonText (text); b.setTooltip (tip); b.setWantsKeyboardFocus (false);
            b.getProperties().set ("bold", true);
            addAndMakeVisible (b);
        };
        setup (quantize, "Q", T ("Cuantizar: hot cues y loops caen en el golpe"));
        quantize.onClick = [this]
        {
            const bool v = ! ctx.engine.global().quantize.load();
            ctx.engine.global().quantize.store (v);
            ctx.props.getUserSettings()->setValue ("quantize", v);
        };
        setup (rec, "REC", T ("Grabar la mezcla en un archivo WAV   ·   Ctrl+R"));
        setAccent (rec, colours::rec);
        rec.onClick = [this] { owner.toggleRecording(); };
        setup (settings, T ("AJUSTES ▾"), T ("Ajustes, buscar (Ctrl+K), actividad y avisos, mini reproductor, rendimiento, copias de seguridad y componentes"));
        settings.onClick = [this] { showSettingsMenu(); };
        setup (viewBtn, T ("VISTA ▾"), T ("Vistas: Clásica, Pro (ondas grandes), Karaoke, Escenario (botones grandes), Táctil y Mi vista   ·   Ctrl+1 … Ctrl+6;  editor: Ctrl+E"));
        viewBtn.onClick = [this] { owner.showSkinMenu (&viewBtn); };

        integrated = ! ctx.props.getUserSettings()->getBoolValue ("nativeTitleBar", false);
        if (integrated)
        {
            setup (winMin, T ("—"), "Minimizar");
            setup (winMax, T ("▢"), T ("Maximizar / restaurar (o doble clic en la barra)"));
            setup (winClose, T ("✕"), "Cerrar TornaDJ");
            setAccent (winClose, colours::rec);
            winMin.onClick = [this] { if (auto* w = window()) w->setMinimised (true); };
            winMax.onClick = [this] { if (auto* w = window()) { if (isTrueFullScreen (*w)) { setTrueFullScreen (*w, false); w->setFullScreen (true); } else w->setFullScreen (! w->isFullScreen()); } };
            winClose.onClick = [] { juce::JUCEApplication::getInstance()->systemRequestedQuit(); };
        }
        setup (live, T ("EN VIVO"), T ("Emitir la mezcla en directo por Internet (configúralo en Ajustes > Emisión)"));
        setAccent (live, colours::rec);
        live.onClick = [this] { if (ctx.toggleBroadcast) ctx.toggleBroadcast(); };
        setup (moreBtn, T ("MENÚ ▾"), T ("Música, fiesta, equipo y ayuda (en pantallas anchas son cuatro botones)"));
        moreBtn.onClick = [this] { owner.showMoreMenu (&moreBtn, 0); };
        setup (musicBtn, T ("MÚSICA ▾"), T ("Pasar un CD, música libre, radios, importar, convertir, restaurar vinilos, sonido parejo"));
        musicBtn.onClick = [this] { owner.showMoreMenu (&musicBtn, 1); };
        setup (partyBtn, T ("FIESTA ▾"), T ("Peticiones, control remoto, karaoke, jingles, energía, luces, emitir, lista de comprobación, bloquear"));
        partyBtn.onClick = [this] { owner.showMoreMenu (&partyBtn, 2); };
        setup (gearBtn, T ("EQUIPO ▾"), T ("4 platos, controladoras, vinilo de control, plugins, sonido de otra aplicación, sincronía, ecualizador"));
        gearBtn.onClick = [this] { owner.showMoreMenu (&gearBtn, 3); };
        setup (helpBtn, T ("AYUDA ▾"), T ("Manual, atajos, escuela DJ, asistente DJ, inteligencia artificial y control por voz"));
        helpBtn.onClick = [this] { owner.showMoreMenu (&helpBtn, 4); };
    }

    /** El botón AJUSTES abre un menú: así la cabecera queda despejada (buscar, actividad, mini y ayuda viven aquí). */
    void showSettingsMenu()
    {
        juce::PopupMenu menu;
        menu.addSectionHeader (T ("AJUSTES"));
        menu.addItem (T ("Ajustes…"), [this] { showSettingsWindow (ctx, &owner); });
        menu.addItem (T ("Buscar una canción o una acción…   Ctrl+K"), [this] { owner.openPalette(); });
        const int run = ctx.tasks.running(), unread = ctx.notices.unread;
        menu.addItem (T ("Actividad: tareas y avisos")
                      + (run > 0 ? T ("   (") + juce::String (run) + T (" en marcha)") : unread > 0 ? T ("   (") + juce::String (unread) + T (" avisos nuevos)") : juce::String()),
                      [this] { owner.showActivity (&settings); });
        menu.addItem (T ("Mini reproductor (barra flotante)"), [this] { owner.showMiniPlayer(); });
        {
            // consumo arriba a la derecha: por defecto solo aparece cuando hay un problema (y en rojo)
            juce::PopupMenu sm;
            const int cur = ctx.props.getUserSettings()->getIntValue ("statsMode", 0);
            const char* names[] = { "Solo si hay un problema (CPU alta, poca memoria, disco casi lleno)", "Siempre", "Nunca" };
            for (int k = 0; k < 3; ++k)
                sm.addItem (T (names[k]), true, cur == k, [this, k] { ctx.props.getUserSettings()->setValue ("statsMode", k); repaint(); });
            menu.addSubMenu (T ("Consumo arriba (CPU, memoria y disco)"), sm);
            const bool ai = ctx.props.getUserSettings()->getBoolValue ("audioInfo", true);
            menu.addItem (T ("Mostrar arriba la salida de audio (tarjeta, frecuencia y latencia)"), true, ai,
                          [this, ai] { ctx.props.getUserSettings()->setValue ("audioInfo", ! ai); repaint(); });
        }
        menu.addItem (T ("Modo ahorro de CPU (animaciones a 30 fotogramas/s)"), true, ctx.props.getUserSettings()->getBoolValue ("uiEco", false),
                      [this] { owner.setEcoMode (! ctx.props.getUserSettings()->getBoolValue ("uiEco", false)); });
       #if JUCE_WINDOWS
        {
            // Windows: Direct2D usa la tarjeta gráfica; sin su controlador, el dibujo «por software» es más rápido
            juce::PopupMenu r;
            const int cur = ctx.props.getUserSettings()->getIntValue ("winRenderer", 0);
            const char* names[] = { "Automático (recomendado)", "Con la tarjeta gráfica (Direct2D)", "Con el procesador (software)" };
            for (int k = 0; k < 3; ++k)
                r.addItem (T (names[k]), true, cur == k, [this, k] { ctx.props.getUserSettings()->setValue ("winRenderer", k); ctx.props.getUserSettings()->removeValue ("winRendererAutoSoftware"); owner.applyRenderer (true); });
            menu.addSubMenu (T ("Cómo se dibuja la ventana"), r);
        }
       #endif
        menu.addItem (T ("Asistente de configuración (Esencial, Profesional o Personalizado)…"), [this] { owner.showFirstRunWizard(); });
        menu.addItem (T ("Cambiar la clave del bloqueo…"), owner.ctx.props.getUserSettings()->getValue ("lockPin").isNotEmpty(), false, [this]
        {
            owner.ctx.props.getUserSettings()->removeValue ("lockPin");
            owner.ctx.props.getUserSettings()->removeValue ("lockRecovery");
            owner.notify (T ("Clave borrada: al bloquear de nuevo eliges una nueva"));
        });
        menu.addItem (T ("Registro de rendimiento (bloqueos, cortes de audio, memoria)…"), [this] { owner.openPerformanceLog(); });
        menu.addItem (T ("Copias de seguridad de la biblioteca (si algo se dañó o se borró)…"), [this] { owner.library.showBackups(); });
        {
            const bool on = wheelMovesControls().load();
            menu.addItem (T ("La ruedita del ratón mueve perillas, deslizadores y el plato"), true, on, [this, on]
            {
                wheelMovesControls().store (! on);
                ctx.props.getUserSettings()->setValue ("wheelControls", ! on);
                owner.notify (! on ? T ("La ruedita mueve los controles (al pasar por encima)") : T ("La ruedita ya no mueve los controles: solo desplaza ventanas y listas"));
            });
        }
        owner.addProfilesMenu (menu);
        menu.addSeparator();
        menu.addItem (T ("Componentes y actualizaciones…"), [this] { showSettingsWindow (ctx, &owner, 3); });
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&settings));
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::light ? colours::panel2 : juce::Colour (0xff0c0d0f));
        g.setColour (colours::line);
        g.fillRect (0, getHeight() - 1, getWidth(), 1);
        g.drawImageWithin (logo, 10, 6, 28, 28, juce::RectanglePlacement::centred);
        g.setFont (uiFont (17.0f, true));
        g.setColour (colours::text);
        g.drawText ("TORNA", 44, 0, 70, getHeight(), juce::Justification::centredLeft);
        g.setColour (colours::deckB);
        g.drawText ("DJ", 104, 0, 40, getHeight(), juce::Justification::centredLeft);

        // consumo arriba a la derecha: según AJUSTES › Consumo arriba (por defecto, solo cuando hay un problema)
        const int statsMode = ctx.props.getUserSettings()->getIntValue ("statsMode", 0);
        const bool problem = cpuHigh || ramLow || diskLow;
        const bool showStats = statsMode == 1 || (statsMode == 0 && problem);
        // la salida de audio (tarjeta, frecuencia, latencia) a la izquierda: usa también el sitio del consumo
        // cuando el consumo no se muestra. Un problema de audio se muestra siempre, aunque esté apagada.
        const bool showAudio = ctx.props.getUserSettings()->getBoolValue ("audioInfo", true) || ! audioOk;
        auto st = showStats ? statusArea : statusArea.withRight (cpuArea.getRight());
        // el perfil activo: «Perfil: Boda» o «Perfil: Estándar (con cambios sin guardar)». Clic: el menú de perfiles
        // En dos líneas (arriba el perfil, abajo la salida de audio), cada una con todo el ancho: en la 5.0.14
        // compartían una sola línea y el perfil salía cortado («Perfil:...»).
        {
            const auto pt = owner.profileLabel();
            auto top = showAudio && st.getWidth() > 80 ? st.removeFromTop (st.getHeight() / 2) : st;
            g.setFont (uiFont (12.0f, true));
            const int pw = juce::jmin (top.getWidth(), juce::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), pt) + 6);
            profileArea = top.withWidth (pw);
            g.setColour (pt.contains (T ("sin guardar")) ? colours::cue : colours::dim);
            g.drawFittedText (pt, profileArea, showAudio ? juce::Justification::bottomLeft : juce::Justification::centredLeft, 1, 0.85f);
        }
        g.setFont (uiFont (11.5f));
        g.setColour (audioOk ? colours::dim : colours::cue);
        if (showAudio && st.getWidth() > 80) g.drawText (statusText, st, juce::Justification::topLeft, true);

        g.setColour (colours::dim);
        g.setFont (uiFont (11.0f, true));
        g.drawText ("MASTER", masterLabel, juce::Justification::centredRight);
        g.setColour (limiting ? colours::rec : colours::line);
        g.fillRoundedRectangle (limArea.toFloat(), 3.0f);
        g.setColour (limiting ? juce::Colours::white : colours::dim);
        g.setFont (uiFont (9.5f, true));
        g.drawText ("LIM", limArea, juce::Justification::centred);

        // consumo en dos líneas: CPU de TornaDJ (y carga del audio) · RAM usada (y libre)
        if (showStats)
        {
            auto a = cpuArea;
            g.setFont (uiFont (11.0f, true));
            g.setColour (cpuHigh ? colours::rec : colours::dim);
            g.drawText (cpuText, a.removeFromTop (a.getHeight() / 2), juce::Justification::bottomRight, true);
            g.setColour (ramLow || diskLow ? colours::rec : colours::dim);
            g.drawText (diskLow && ! ramLow ? diskText : ramText, a, juce::Justification::topRight, true);
        }
        g.setColour (colours::text);
        g.setFont (uiFont (13.0f, true));
        g.drawText (clockText (juce::Time::getCurrentTime(), ! clock12h().load()), clockArea, juce::Justification::centredRight);
        if (midiFlash > 0)
        {
            g.setColour (colours::loop.withAlpha (midiFlash / 10.0f));
            g.fillEllipse (midiArea.toFloat().reduced (2));
        }
        g.setColour (colours::dim);
        g.setFont (uiFont (9.0f, true));
        g.drawText ("MIDI", midiArea.translated (-26, 0).withWidth (26), juce::Justification::centredRight);
    }

    juce::DocumentWindow* window() { return dynamic_cast<juce::DocumentWindow*> (getTopLevelComponent()); }
    // con la barra integrada, la cabecera mueve la ventana (arrastrar) y la maximiza (doble clic)
    void mouseDown (const juce::MouseEvent& e) override
    {
        if (profileArea.contains (e.getPosition())) { owner.showProfilesMenu (this); return; }
        if (auto* w = window(); integrated && w != nullptr && ! w->isFullScreen() && ! isTrueFullScreen (*w)) dragger.startDraggingComponent (w, e.getEventRelativeTo (w));
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (auto* w = window(); integrated && w != nullptr && ! w->isFullScreen() && ! isTrueFullScreen (*w)) dragger.dragComponent (w, e.getEventRelativeTo (w), nullptr);
    }
    void mouseDoubleClick (const juce::MouseEvent&) override
    {
        if (auto* w = window(); integrated && w != nullptr) { if (isTrueFullScreen (*w)) { setTrueFullScreen (*w, false); w->setFullScreen (true); } else w->setFullScreen (! w->isFullScreen()); }
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (8, 5);
        if (integrated)
        {
            winClose.setBounds (r.removeFromRight (38)); r.removeFromRight (4);
            winMax.setBounds (r.removeFromRight (38)); r.removeFromRight (4);
            winMin.setBounds (r.removeFromRight (38)); r.removeFromRight (12);
        }
        r.removeFromLeft (150);
        clockArea = r.removeFromRight (clock12h().load() ? 84 : 70);
        r.removeFromRight (8);
        settings.setBounds (r.removeFromRight (104));
        r.removeFromRight (6);
        viewBtn.setBounds (r.removeFromRight (128));
        r.removeFromRight (6);
        // pantallas anchas: MÚSICA · FIESTA · EQUIPO · AYUDA; estrechas (portátil de 1366): un solo «MENÚ ▾»
        const bool wide = r.getWidth() >= 1200;   // con la ventana maximizada en 1920 caben; en 1366/1600 no (el estado de arriba se cortaría)
        moreBtn.setVisible (! wide);
        for (auto* b : { &musicBtn, &partyBtn, &gearBtn, &helpBtn }) b->setVisible (wide);
        if (wide)
        {
            helpBtn.setBounds (r.removeFromRight (78)); r.removeFromRight (4);
            gearBtn.setBounds (r.removeFromRight (84)); r.removeFromRight (4);
            partyBtn.setBounds (r.removeFromRight (78)); r.removeFromRight (4);
            musicBtn.setBounds (r.removeFromRight (86));
        }
        else moreBtn.setBounds (r.removeFromRight (76));
        r.removeFromRight (6);
        rec.setBounds (r.removeFromRight (86));
        r.removeFromRight (6);
        live.setVisible (! ctx.essentialView);   // vista esencial: emitir sigue en FIESTA ▾ › Emitir en directo
        if (! ctx.essentialView) { live.setBounds (r.removeFromRight (100)); r.removeFromRight (6); }
        quantize.setBounds (r.removeFromRight (30));
        r.removeFromRight (14);
        masterKnob.setBounds (r.removeFromRight (36).withSizeKeepingCentre (36, 36));
        r.removeFromRight (6);
        limArea = r.removeFromRight (30).withSizeKeepingCentre (30, 16);
        r.removeFromRight (6);
        auto m = r.removeFromRight (150).withSizeKeepingCentre (150, 18);
        meterL.setBounds (m.removeFromTop (8));
        m.removeFromTop (2);
        meterR.setBounds (m);
        r.removeFromRight (6);
        masterLabel = r.removeFromRight (52);
        r.removeFromRight (10);
        midiArea = r.removeFromRight (12).withSizeKeepingCentre (12, 12);
        r.removeFromRight (36);   // la etiqueta «MIDI» se dibuja aquí
        // el consumo va siempre (es lo que importa en una fiesta); la tarjeta de sonido, si cabe
        cpuArea = r.removeFromRight (juce::jmin (170, r.getWidth()));
        r.removeFromRight (10);
        statusArea = r;
    }

    void refresh (int frame)
    {
        meterL.setLevel (ctx.engine.masterPeakL.exchange (0.0f));
        meterR.setLevel (ctx.engine.masterPeakR.exchange (0.0f));
        masterKnob.slider.refresh();
        quantize.setToggleState (ctx.engine.global().quantize.load(), juce::dontSendNotification);
        {
            const auto vt = T ("VISTA: ") + upperEs (MainComponent::skinName (owner.getSkin())) + T (" ▾");
            if (viewBtn.getButtonText() != vt) viewBtn.setButtonText (vt);
            // tareas en marcha o avisos sin leer: un punto en AJUSTES (el detalle, dentro del menú)
            const int run = ctx.tasks.running(), unread = ctx.notices.unread;
            const auto at = run > 0 ? T ("AJUSTES ▾ ⟳") + juce::String (run) : (unread > 0 ? T ("AJUSTES ▾ •") + juce::String (juce::jmin (99, unread)) : T ("AJUSTES ▾"));
            if (settings.getButtonText() != at) { settings.setButtonText (at); setAccent (settings, run > 0 ? colours::loop : (unread > 0 ? colours::cue : colours::dim)); }
        }
        const float red = ctx.engine.limiterReduction.exchange (1.0f);
        if (red < 0.97f) limitHold = 20;
        const bool lim = limitHold > 0;
        if (limitHold > 0) --limitHold;
        if (lim != limiting) { limiting = lim; repaint (limArea); }
        if (midiFlash > 0) { --midiFlash; repaint (midiArea); }

        const bool recording = ctx.engine.isRecording();
        rec.setToggleState (recording, juce::dontSendNotification);
        const auto recText = recording ? T ("● ") + formatTime (ctx.engine.recordingSeconds(), false) : juce::String ("REC");
        if (rec.getButtonText() != recText) rec.setButtonText (recText);
        if (auto* b = ctx.broadcaster)
        {
            juce::String lt = T ("EN VIVO");
            const auto st = b->getState();
            if (st == Broadcaster::State::Connecting) lt = T ("CONECTANDO…");
            else if (st == Broadcaster::State::Retrying) lt = T ("RECONECTANDO");
            else if (st == Broadcaster::State::Live) lt = T ("◉ AIRE ") + formatTime (b->secondsLive(), false);
            live.setToggleState (st == Broadcaster::State::Live, juce::dontSendNotification);
            if (live.getButtonText() != lt) live.setButtonText (lt);
            if (st != lastBc)
            {
                if (st == Broadcaster::State::Failed) ctx.notify (T ("Emisión detenida: ") + b->getMessage());
                else if (st == Broadcaster::State::Retrying || st == Broadcaster::State::Live) ctx.notify (b->getMessage());
                lastBc = st;
            }
        }

        if (frame % 15 == 0)
        {
            auto* dev = ctx.devices.getCurrentAudioDevice();
            audioOk = dev != nullptr;
            if (audioOk)
            {
                const double sr = dev->getCurrentSampleRate();
                const int buf = dev->getCurrentBufferSizeSamples();
                statusText = dev->getName() + T ("  ·  ") + juce::String (sr / 1000.0, 1) + T (" kHz  ·  latencia ")
                             + juce::String (1000.0 * buf / juce::jmax (1.0, sr), 1) + " ms";
            }
            else statusText = T ("Sin salida de audio: abre Ajustes y elige tu tarjeta de sonido");
            {
                // CPU de verdad del proceso (todos sus hilos y ayudantes), en % del equipo entero
                const double cpu = processCpu();
                cpuHigh = cpu > 85.0;
                cpuText = "CPU " + juce::String ((int) std::lround (cpu)) + T ("%  ·  audio ") + juce::String ((int) std::lround (ctx.devices.getCpuUsage() * 100.0)) + "%";
                ramText = "RAM " + memoryText (ramLow);
                // disco casi lleno donde TornaDJ guarda grabaciones, análisis y copias
                const auto freeB = Library::dataDirectory().getBytesFreeOnVolume();
                diskLow = freeB > 0 && freeB < (juce::int64) 2 * 1024 * 1024 * 1024;
                diskText = T ("Disco: libre ") + juce::String ((double) freeB / (1024.0 * 1024.0 * 1024.0), 1) + " GB";
            }
            repaint (statusArea.getUnion (cpuArea)); repaint (clockArea);
        }
        if (frame % 15 == 7)
        {
            const auto pl = owner.profileLabel();
            if (pl != lastProfileLabel) { lastProfileLabel = pl; repaint (statusArea.getUnion (cpuArea)); }
        }
    }

    void flashMidi() { midiFlash = 10; }

private:
    MainComponent& owner;
    AppContext& ctx;
    juce::Image logo;
    Knob masterKnob { "", colours::text, false };
    LevelMeter meterL { true }, meterR { true };
    juce::TextButton quantize, rec, live, settings, viewBtn, moreBtn, musicBtn, partyBtn, gearBtn, helpBtn, winMin, winMax, winClose;
    juce::ComponentDragger dragger;
    bool integrated = true;
    juce::Rectangle<int> statusArea, cpuArea, clockArea, masterLabel, limArea, midiArea, profileArea;
    juce::String lastProfileLabel;
    juce::String statusText, cpuText, ramText, diskText;
    bool ramLow = false, cpuHigh = false, diskLow = false;
    juce::int64 lastTicks = -1; double lastWall = 0;
    /** % de CPU de TornaDJ y sus procesos hijos (como «top», repartido entre todos los núcleos). */
    double processCpu()
    {
       #if JUCE_WINDOWS
        // en Windows, el proceso de TornaDJ (los ayudantes como FFmpeg no se suman)
        const double cpu = platform::processCpuSeconds(), wallW = juce::Time::getMillisecondCounterHiRes() * 0.001;
        double pctW = 0;
        if (lastCpuSecs >= 0 && wallW > lastWall) pctW = 100.0 * (cpu - lastCpuSecs) / (wallW - lastWall) / juce::jmax (1, juce::SystemStats::getNumCpus());
        lastCpuSecs = cpu; lastWall = wallW;
        return juce::jlimit (0.0, 100.0, pctW);
       #else
        auto ticksOf = [] (const juce::String& pid) -> juce::int64
        {
            const auto st = juce::File ("/proc/" + pid + "/stat").loadFileAsString();
            const auto f = juce::StringArray::fromTokens (st.fromLastOccurrenceOf (")", false, false), " ", "");
            return f.size() > 12 ? f[11].getLargeIntValue() + f[12].getLargeIntValue() : 0;   // utime + stime
        };
        const auto me = juce::String (platform::processId());
        juce::int64 ticks = ticksOf (me);
        for (const auto& it : juce::RangedDirectoryIterator (juce::File ("/proc"), false, "*", juce::File::findDirectories))
        {
            const auto name = it.getFile().getFileName();
            if (! name.containsOnly ("0123456789")) continue;
            const auto f = juce::StringArray::fromTokens (juce::File ("/proc/" + name + "/stat").loadFileAsString().fromLastOccurrenceOf (")", false, false), " ", "");
            if (f.size() > 2 && f[2] == me) ticks += ticksOf (name);
        }
        const double wall = juce::Time::getMillisecondCounterHiRes() * 0.001;
        double pct = 0;
        if (lastTicks >= 0 && wall > lastWall)
            pct = 100.0 * (double) (ticks - lastTicks) / (double) sysconf (_SC_CLK_TCK) / (wall - lastWall)
                  / juce::jmax (1, juce::SystemStats::getNumCpus());
        if (ticks >= lastTicks) { lastTicks = ticks; lastWall = wall; }
        return juce::jlimit (0.0, 100.0, pct);
       #endif
    }
    double lastCpuSecs = -1;
    /** Memoria que usa TornaDJ (y sus ayudantes: FFmpeg, Demucs…) y la que queda libre en el equipo. */
    static juce::String memoryText (bool& low)
    {
       #if JUCE_WINDOWS
        {
            const auto ownW = platform::processMemoryKb(), totalW = platform::totalMemoryKb(), availW = platform::availableMemoryKb();
            low = totalW > 0 && availW < totalW / 10;
            auto gbW = [] (juce::int64 kb) { return kb >= 1024 * 1024 ? juce::String (kb / 1048576.0, 1) + " GB" : juce::String (kb / 1024) + " MB"; };
            return gbW (ownW) + (totalW > 0 ? juce::String::fromUTF8 ("  ·  libre ") + gbW (availW) : juce::String());
        }
       #endif
        auto readKb = [] (const juce::String& file, const char* key)
        {
            for (auto& l : juce::StringArray::fromLines (juce::File (file).loadFileAsString()))
                if (l.startsWith (key)) return l.fromFirstOccurrenceOf (":", false, false).trim().getLargeIntValue();
            return (juce::int64) 0;
        };
        juce::int64 own = readKb ("/proc/self/status", "VmRSS");
        // procesos hijos (vídeo, stems, voz…)
        const auto me = juce::String (platform::processId());
        for (const auto& it : juce::RangedDirectoryIterator (juce::File ("/proc"), false, "*", juce::File::findDirectories))
        {
            const auto name = it.getFile().getFileName();
            if (! name.containsOnly ("0123456789")) continue;
            const auto st = juce::File ("/proc/" + name + "/stat").loadFileAsString();
            const auto fields = juce::StringArray::fromTokens (st.fromLastOccurrenceOf (")", false, false), " ", "");
            if (fields.size() > 2 && fields[2] == me) own += readKb ("/proc/" + name + "/status", "VmRSS");
        }
        const auto total = readKb ("/proc/meminfo", "MemTotal"), avail = readKb ("/proc/meminfo", "MemAvailable");
        low = total > 0 && avail < total / 10;
        auto gb = [] (juce::int64 kb) { return kb >= 1024 * 1024 ? juce::String (kb / 1048576.0, 1) + " GB" : juce::String (kb / 1024) + " MB"; };
        return gb (own) + (total > 0 ? juce::String::fromUTF8 ("  ·  libre ") + gb (avail) : juce::String());
    }
    bool audioOk = false, limiting = false;
    int limitHold = 0, midiFlash = 0;
    Broadcaster::State lastBc = Broadcaster::State::Off;
};

// ================================================================================================
MainComponent::MainComponent (AudioEngine& engine, Library& lib, juce::AudioDeviceManager& devices,
                              juce::ApplicationProperties& props, MidiMapper& midi)
    : ctx { engine, lib, devices, props, midi, {}, {}, {}, {} },
      loader (lib, [this] (int deck, TrackData::Ptr t, juce::String error)
      {
          if (watchdog != nullptr) watchdog->setContext ({});
          // cronómetro por etapas: lo que tarde más de 80 ms se anota en rendimiento.log (y en la salida en pruebas)
          LoadStages st (watchdog.get(), t != nullptr ? t->file.getFileName() : juce::String());
          if (t == nullptr)
          {
              decks[(size_t) deck]->setLoadingText ({});
              notify (T ("No se pudo cargar la canción: ") + error);
              // si la pedía el automix, se salta (no se reintenta en bucle)
              if (am.on && am.requested[(size_t) deck].isNotEmpty())
              {
                  for (auto& it : amQueue->items) if (it.e.path == am.requested[(size_t) deck] && ! it.played) { it.played = true; break; }
                  amLog ("no se pudo cargar: se salta " + juce::File (am.requested[(size_t) deck]).getFileName());
                  am.requested[(size_t) deck].clear();
                  am.lastLoad = 0;
              }
              return;
          }
          if (watchdog != nullptr && t->loadTiming.isNotEmpty())
              watchdog->note (t->loadTiming + T (" · plato ") + juce::String::charToString ((juce::juce_wchar) ('A' + deck)) + (am.on ? T (" · automix") : juce::String()));
          auto& p = ctx.engine.params (deck);
          for (auto& s : p.stem) s.store (1.0f);
          p.keyShift.store (0.0f);
          applyToneCurve (deck, t);   // «Sonido parejo»: ecualizador de 10 bandas hacia la curva de su género
          st.mark ("sonido parejo");
          {
              // salud del archivo: aviso si está dañada y arreglos al sonar (canal invertido, desvío de continua)
              LibEntry he;
              if (ctx.library.lookup (t->file, he) && he.health >= 0)
              {
                  const auto rep = health::decode (he.healthInfo);   // los arreglos al sonar ya los hizo el cargador
                  if (he.health >= 2 && ! he.healthOk)
                      notify (T ("Ojo: «") + t->file.getFileNameWithoutExtension() + T ("» está dañada: ") + rep.summary().substring (0, 120));
              }
          }
          ctx.engine.loadTrack (deck, t);
          if (pendingSeek[(size_t) deck].first == t->file.getFullPathName())
          {
              ctx.engine.send (CmdType::Seek, deck, pendingSeek[(size_t) deck].second);
              pendingSeek[(size_t) deck] = {};
              auto& L = listening[(size_t) deck];
              if (L.mode >= 0 && ! L.started)
              {
                  auto& p = ctx.engine.params (deck);
                  L.savedVolume = p.volume.load(); L.savedPfl = p.pfl.load();
                  if (L.mode == 0) { p.volume.store (0.0f); p.pfl.store (true); }   // solo auriculares: el público no lo oye
                  else p.volume.store (juce::jmax (0.6f, L.savedVolume));
                  ctx.engine.send (CmdType::Play, deck);
                  L.started = true;
                  L.until = juce::Time::getMillisecondCounter() + 12000;
              }
          }
          st.mark ("motor de audio");
          radioRx[(size_t) deck].reset();      // si había una radio en ese plato, se desconecta
          radioStatus[(size_t) deck].clear();
          {
              LibEntry le;
              const bool known = ctx.library.lookup (t->file, le);
              ctx.mixIn[(size_t) deck] = known ? le.mixIn : -1.0;
              ctx.mixOut[(size_t) deck] = known ? le.mixOut : -1.0;
          }
          st.mark ("plato y puntos de mezcla");
          videoMixer->setDeck (deck, t, pendingClip[(size_t) deck]);
          st.mark ("vídeo");
          const int mode = ctx.props.getUserSettings()->getIntValue ("stemsMode", 2);
          // en automix los stems esperan: la CPU se dedica a cargar y analizar la siguiente canción a tiempo
          ctx.stemStatus[(size_t) deck] = am.on ? T ("Stems en pausa durante el automix") : (mode > 0 ? T ("Separando stems…") : T ("Stems desactivados en Ajustes"));
          if (mode > 0 && (! am.on || ctx.karaoke)) stemWorker->request (t, mode, ctx.karaoke);   // con karaoke, primero
          // con el karaoke encendido siempre se piden los de IA (si ya están guardados, se cargan al instante),
          // también si en Ajustes los stems están en «rápidos»: sin ellos la voz no se quita
          if (ctx.karaoke && ctx.wantHqStems && mode < 2) ctx.wantHqStems (deck);
          else if (mode > 0 && am.on && videoMixer->lyricsAuto.load() && Lyrics::findFor (t->file) != nullptr)
          {
              // en automix con letra: la separación rápida (segundos) basta para que la letra se ajuste sola
              ctx.stemStatus[(size_t) deck] = T ("Separando la voz para ajustar la letra…");
              stemWorker->request (t, 1);
          }
          st.mark ("stems y letra");
          LibEntry e;
          if (ctx.library.lookup (t->file, e)) library.updateEntry (e);
          st.mark ("biblioteca");
      }),
      waves (ctx), mixer (ctx), library (ctx), sampler (ctx)
{
    setWindowStateStore (props.getUserSettings());   // tamaño y lugar de cada ventana
    stemWorker = std::make_unique<stems::StemWorker> ([this] (TrackData::Ptr t, StemSet* s, juce::String status)
    {
        if (t != nullptr && status == "Demucs") { ctx.marks.invalidate (t->file.getFullPathName()); if (ctx.marksChanged) ctx.marksChanged(); }
        std::unique_ptr<StemSet> owned (s);
        // unos stems rápidos que llegan tarde no tapan los de IA que ya están completos
        if (owned != nullptr && owned->method != "Demucs")
            if (const auto* cur = t->stems.load(); cur != nullptr && cur->method == "Demucs" && cur->readyFraction() >= 0.999f) owned.reset();
        if (watchdog != nullptr && t != nullptr && status != "Demucs por trozos")
            watchdog->note (T ("Stems de «") + t->file.getFileName() + "»: "
                            + (status == "Demucs" ? T ("IA lista") : status == "DSP" ? T ("separación rápida lista") : status));
        if (owned != nullptr) t->publishStems (std::move (owned));
        else if (status.startsWith ("Demucs:") && ! status.contains ("Cancelado")) notify (T ("Stems de alta calidad no disponibles: ") + status.fromFirstOccurrenceOf (":", false, false).trim());
        updateStemStatus();
    });
    stemWorker->playheadOf = [&eng = ctx.engine] (const TrackData& t)
    {
        // solo atómicos: se llama desde el hilo de los stems
        if (t.deckIndex < 0 || t.deckIndex >= kNumDecks) return 0.0;
        auto& st = eng.state (t.deckIndex);
        return st.trackSerial.load() == t.serial ? st.position.load() : 0.0;
    };
    videoMixer = std::make_unique<video::Mixer> (ctx.engine);
    videoPanel = std::make_unique<VideoPanel> (ctx, *videoMixer);
    addChildComponent (*videoPanel);
    ctx.setKaraoke = [this] (bool on) { if (videoPanel != nullptr) videoPanel->setKaraokeOn (on); };
    ctx.prepareStems = [this] (const juce::StringArray& paths) { if (library.onPrepareStems) library.onPrepareStems (paths); };
    ctx.setMixPoints = [this] (int deck, double in, double out)
    {
        auto t = ctx.engine.getTrack (deck);
        if (t == nullptr) return;
        if (in >= 0 && out >= 0 && out <= in) { notify (T ("La salida tiene que ir después de la entrada")); return; }
        ctx.mixIn[(size_t) deck] = in;
        ctx.mixOut[(size_t) deck] = out;
        ctx.library.storeMixPoints (t->file, in, out);
        waves.repaint();
    };
    amQueue = std::make_unique<AutomixQueue> (ctx.library);
    amPanel = std::make_unique<AutomixPanel> (ctx, *amQueue);
    amPanel->onToggle = [this] (bool on) { setAutomix (on); };
    amPanel->onSkip = [this] { automixSkip(); };
    amPanel->onPlayNow = [this] (int row)
    {
        auto& q = *amQueue;
        if (row < 0 || row >= (int) q.items.size()) return;
        const auto path = q.items[(size_t) row].e.path;
        const auto title = q.items[(size_t) row].e.title;
        if (am.on)
        {
            // con automix: se mezcla ya hacia esa canción
            if (row == q.current) return;
            q.items[(size_t) row].played = q.items[(size_t) row].finished = false;
            const int nx = q.nextIndex();
            if (nx >= 0 && nx != row) q.move (row, nx);
            am.forceNext = true;
            am.mixNow = true;
            amLog ("doble clic: que suene ya " + juce::File (path).getFileName());
            am.lastLoad = 0;
            notify (T ("Mezclando hacia «") + title + T ("»…"));
            return;
        }
        // sin automix: al plato libre; si no suena nada, empieza a sonar
        const int playingDeck = audibleDeck();
        const int d = playingDeck < 0 ? (ctx.engine.global().crossfader.load() <= 0.5f ? 0 : 1) : 1 - playingDeck;
        if (ctx.engine.state (d).playing.load()) { notify (T ("Los dos platos están sonando")); return; }
        loadFile (d, juce::File (path));
        if (playingDeck < 0) pendingAutoPlay[(size_t) d] = path;
        else notify (T ("«") + title + T ("» cargada en el plato ") + juce::String (deckLetter (d)));
    };
    amPanel->onListsChanged = [this] { library.rebuildTree(); };
    addChildComponent (*amPanel);
    eventScript.load();
    learned.load();
    ctx.openKaraoke = [this]
    {
        if (karaokeWindow == nullptr)
        {
            KaraokeWindow::Hooks h;
            h.selectedSong = [this] { return library.selectedFile(); };
            h.startSong = [this] (const juce::File& f, float key)
            {
                if (am.on) setAutomix (false);
                const int playing = audibleDeck();
                const int d = playing < 0 ? 0 : 1 - playing;
                if (playing >= 0) ctx.engine.send (CmdType::Pause, playing);
                ctx.engine.params (d).keyShift.store (key);
                ctx.engine.global().crossfader.store (d == 0 ? 0.0f : 1.0f);
                loadFile (d, f);
                pendingAutoPlay[(size_t) d] = f.getFullPathName();
                return d;
            };
            // «Siguiente cantante» enciende el karaoke igual que el botón KARAOKE (antes solo ponía la letra: la voz seguía)
            h.karaokeMode = [this] (bool on) { if (ctx.setKaraoke) ctx.setKaraoke (on); else ctx.karaoke = on; if (on) setSideTab (2, false); };
            h.showText = [this] (const juce::String& s) { videoMixer->setText (s); };
            h.record = [this] (bool start) { if (start != ctx.engine.isRecording()) toggleRecording(); };
            h.breakScreen = [this] (const juce::Image& bg, const juce::StringArray& next, bool on) { videoMixer->sources().setKaraokeBreak (bg, next, on); };
            h.enableMic = [this] { const bool ok = announcer->enableMicInput && announcer->enableMicInput(); if (ok) ctx.engine.global().micOn.store (true); return ok; };
            karaokeWindow = std::make_unique<KaraokeWindow> (ctx, std::move (h));
        }
        karaokeWindow->setVisible (true);
        karaokeWindow->toFront (true);
    };
    ctx.karaokeSignUp = [this] (const juce::File& f)
    {
        ctx.openKaraoke();
        if (karaokeWindow != nullptr) karaokeWindow->signUp (f);
    };
    ctx.openEnergy = [this]
    {
        if (energyWindow == nullptr)
        {
            EnergyWindow::Hooks h;
            h.currentTrack = [this] { const int d = audibleDeck(); auto t = d >= 0 ? ctx.engine.getTrack (d) : nullptr; return t != nullptr ? t->file : juce::File(); };
            h.upcoming = [this]
            {
                std::vector<LibEntry> v;
                for (int i = 0; i < (int) amQueue->items.size(); ++i) if (! amQueue->items[(size_t) i].played) v.push_back (amQueue->items[(size_t) i].e);
                return v;
            };
            h.addNext = [this] (const juce::String& path)
            {
                const int nx = amQueue->nextIndex();
                amQueue->add ({ path }, nx);
                notify (T ("Sugerencia añadida como siguiente en la cola: ") + juce::File (path).getFileNameWithoutExtension());
            };
            energyWindow = std::make_unique<EnergyWindow> (ctx, std::move (h));
        }
        energyWindow->setVisible (true);
        energyWindow->toFront (true);
    };
    ctx.openRequests = [this]
    {
        if (requestsWindow == nullptr)
        {
            RequestsWindow::Hooks h;
            h.accept = [this] (const juce::String& path, bool soon)
            {
                enqueue (path, soon ? amQueue->nextIndex() : -1, soon ? T ("Petición aceptada (suena pronto)") : T ("Petición aceptada (al final de la cola)"));
            };
            h.showOnVideo = [this] (bool show, const juce::Image& qr) { videoMixer->setOverlay (show ? qr : juce::Image(), T ("Pide tu canción")); };
            h.onToggle = [this] (bool on) { if (on) updateRequestServer(); };
            requestsWindow = std::make_unique<RequestsWindow> (ctx, requestServer, std::move (h));
        }
        requestsWindow->setVisible (true);
        requestsWindow->toFront (true);
    };
    eventPanel = std::make_unique<EventPanel> (ctx, eventScript);
    eventPanel->onTriggerNow = [this] (int i) { triggerMoment (i); };
    addChildComponent (*eventPanel);
    announcer = std::make_unique<AnnouncerPanel> (ctx);
    ctx.enableInputs = [this] (int channels)
    {
        auto& dm = ctx.devices;
        if (auto* dev = dm.getCurrentAudioDevice(); dev != nullptr && dev->getActiveInputChannels().countNumberOfSetBits() >= channels) return true;
        auto setup = dm.getAudioDeviceSetup();
        if (setup.inputDeviceName.isEmpty())
            if (auto* type = dm.getCurrentDeviceTypeObject())
            {
                const auto names = type->getDeviceNames (true);
                const int def = type->getDefaultDeviceIndex (true);
                if (names.size() > 0) setup.inputDeviceName = names[juce::jlimit (0, names.size() - 1, def)];
            }
        setup.useDefaultInputChannels = false;
        setup.inputChannels.clear();
        setup.inputChannels.setRange (0, juce::jmax (2, channels), true);
        dm.setAudioDeviceSetup (setup, true);
        auto* dev = dm.getCurrentAudioDevice();
        return dev != nullptr && dev->getActiveInputChannels().countNumberOfSetBits() >= channels;
    };
    announcer->enableMicInput = [this]
    {
        auto& dm = ctx.devices;
        if (auto* dev = dm.getCurrentAudioDevice(); dev != nullptr && dev->getActiveInputChannels().countNumberOfSetBits() > 0) return true;
        auto setup = dm.getAudioDeviceSetup();
        if (setup.inputDeviceName.isEmpty())
            if (auto* type = dm.getCurrentDeviceTypeObject())
            {
                const auto names = type->getDeviceNames (true);
                const int def = type->getDefaultDeviceIndex (true);
                if (names.size() > 0) setup.inputDeviceName = names[juce::jlimit (0, names.size() - 1, def)];
            }
        setup.useDefaultInputChannels = false;
        setup.inputChannels.clear();
        setup.inputChannels.setRange (0, 2, true);
        dm.setAudioDeviceSetup (setup, true);
        auto* dev = dm.getCurrentAudioDevice();
        return dev != nullptr && dev->getActiveInputChannels().countNumberOfSetBits() > 0;
    };
    addChildComponent (*announcer);
    announcer->openStudio = [this] { showJingleStudio(); };
    {
        // los momentos de hoy que ya pasaron no se lanzan al abrir
        const auto now = juce::Time::getCurrentTime();
        const int nowMin = now.getHours() * 60 + now.getMinutes();
        for (auto& m : eventScript.moments) if (nowMin - m.minuteOfDay > 5 && nowMin - m.minuteOfDay < 720) m.state = 3;
    }
    {
        static const char* names[] = { "AUTOMIX", "SAMPLER", "VÍDEO", "EVENTO" };
        static const char* tips[] = { "Cola de mezcla automática", "8 pads de sonidos", "Mezcla de vídeo, karaoke y salida a proyector",
                                      "Guion del evento: momentos con hora y canción (vals, hora loca…)" };
        for (int i = 0; i < 4; ++i)
        {
            auto& b = sideTabs[(size_t) i];
            b.setButtonText (T (names[i]));
            b.setTooltip (T (tips[i]));
            b.setWantsKeyboardFocus (false);
            b.getProperties().set ("bold", true);
            b.getProperties().set ("fontSize", 11.5f);
            setAccent (b, i == 0 ? colours::loop : (i == 1 ? juce::Colour (0xff8e6cf0) : (i == 2 ? colours::cue : juce::Colour (0xffff5fa2))));
            b.onClick = [this, i] { setSideTab (i, true); };
            addAndMakeVisible (b);
        }
    }
    // canciones o carpetas quitadas de la biblioteca o mandadas a la papelera: también salen de la cola del automix
    library.onRemoved = [this] (const juce::StringArray& files, const juce::StringArray& folders)
    {
        std::vector<int> rows;
        for (int i = 0; i < (int) amQueue->items.size(); ++i)
        {
            if (i == amQueue->current) continue;   // la que suena no (tampoco se deja quitar mientras está en un plato)
            const juce::File f (amQueue->items[(size_t) i].e.path);
            bool gone = files.contains (f.getFullPathName());
            for (const auto& d : folders) gone = gone || f.isAChildOf (juce::File (d));
            if (gone) rows.push_back (i);
        }
        if (! rows.empty()) amQueue->remove (rows);
        pushRemoteState();
    };
    library.onAutomixPaths = [this] (const juce::StringArray& paths, bool replace)
    {
        if (paths.isEmpty()) { notify (T ("No hay canciones que añadir")); return; }
        setSideTab (0, false);
        if (replace)
        {
            const bool wasOn = am.on;
            if (wasOn) setAutomix (false);
            amQueue->replaceWith (paths);
            setAutomix (true);
        }
        else
        {
            amQueue->add (paths);
            notify (juce::String (paths.size()) + T (" canción(es) añadidas a la cola de automix"));
            preAnalyzeQueue();
        }
    };
    broadcaster = std::make_unique<Broadcaster> (ctx.engine);
    ctx.broadcaster = broadcaster.get();
    ctx.toggleBroadcast = [this]
    {
        if (broadcaster->isActive())
        {
            juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, T ("Terminar la emisión"),
                T ("Los oyentes dejarán de escucharte. ¿Terminar?"), "Terminar", "Seguir emitiendo", this,
                juce::ModalCallbackFunction::create ([this] (int r) { if (r == 1) { broadcaster->stop(); notify (T ("Emisión terminada")); } }));
            return;
        }
        BroadcastSettings s;
        s.load (*ctx.props.getUserSettings());
        if (s.host.isEmpty() || s.password.isEmpty())
        {
            notify (T ("Primero indica el servidor y la contraseña de emisión"));
            showSettingsWindow (ctx, this, 4);
            return;
        }
        if (! ffmpeg::available()) { notify (T ("La emisión necesita FFmpeg (Ajustes > Componentes)")); return; }
        broadcaster->start (s);
    };
    library.onPrepareStems = [this] (const juce::StringArray& paths)
    {
        if (batchBusy.load()) { notify (T ("Ya se están preparando stems; espera a que termine")); return; }
        batchBusy.store (true);
        juce::Component::SafePointer<MainComponent> safe (this);
        auto* busy = &batchBusy; auto* cancel = &batchCancel;
        notify (T ("Preparando stems de alta calidad de ") + juce::String (paths.size()) + T (" canciones en segundo plano…"));
        cancel->store (false);
        const int task = ctx.tasks.begin (T ("Stems de IA de ") + juce::String (paths.size()) + T (" canciones"), [cancel] { cancel->store (true); });
        auto* tasks = &ctx.tasks;
        launchBackground ([safe, paths, busy, cancel, task, tasks]
        {
            int ok = 0, i = 0;
            for (const auto& p : paths)
            {
                if (cancel->load()) break;
                ++i;
                juce::String err; juce::File dir;
                const auto name = juce::File (p).getFileNameWithoutExtension();
                tasks->progress (task, (float) (i - 1) / (float) paths.size(), name);
                juce::MessageManager::callAsync ([safe, i, n = paths.size(), name]
                { if (safe != nullptr) safe->library.setAutomixState (safe->am.on, T ("Stems ") + juce::String (i) + "/" + juce::String (n) + T (": ") + name + T ("…")); });
                // progreso dentro de cada canción y tiempo restante (antes no se veía avanzar)
                const double t0 = juce::Time::getMillisecondCounterHiRes();
                auto prog = [tasks, task, i, n = paths.size(), name, t0] (float f)
                {
                    const double el = (juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0;
                    juce::String eta;
                    if (f > 0.03f) { const int left = (int) (el / f - el); eta = juce::String::fromUTF8 ("  ·  faltan ~") + (left >= 60 ? juce::String (left / 60) + " min" : juce::String (left) + " s"); }
                    tasks->progress (task, ((float) (i - 1) + juce::jlimit (0.0f, 1.0f, f)) / (float) n, name + "  " + juce::String ((int) (f * 100)) + " %" + eta);
                };
                if (stems::demucsToCache (juce::File (p), *cancel, err, prog, dir))
                {
                    ++ok;
                    juce::MessageManager::callAsync ([safe, p]
                    {
                        if (safe == nullptr) return;
                        safe->ctx.marks.invalidate (p);
                        if (safe->ctx.marksChanged) safe->ctx.marksChanged();
                        // si esa canción ya está en un plato con stems rápidos o a medias, se cambian ya por los de IA
                        // (antes había que volver a cargarla para que el karaoke quitara la voz)
                        for (int d = 0; d < kNumDecks; ++d)
                            if (auto t = safe->ctx.engine.getTrack (d); t != nullptr && t->file.getFullPathName() == p)
                                if (const auto* st = t->stems.load(); st == nullptr || st->method != "Demucs" || st->readyFraction() < 0.999f)
                                    safe->stemWorker->request (t, 3);
                    });
                }
            }
            busy->store (false);
            tasks->end (task, juce::String (ok) + "/" + juce::String (paths.size()) + (cancel->load() ? juce::String::fromUTF8 (" (cancelado)") : juce::String()));
            juce::MessageManager::callAsync ([safe, ok, n = paths.size()]
            {
                if (safe == nullptr) return;
                safe->library.setAutomixState (safe->am.on, {});
                safe->ctx.notifyDone (T ("Stems de alta calidad listos: ") + juce::String (ok) + "/" + juce::String (n) + T (". Al cargarlas serán instantáneos."));
            });
        });
    };
    addChildComponent (sampler);
    sampler.loadAll();
    ctx.loadFile = [this] (int d, const juce::File& f) { loadFile (d, f); };
    ctx.notify = [this] (const juce::String& m) { notify (m); };
    ctx.notifyImportant = [this] (const juce::String& m) { notifyImportant (m); };
    ctx.syncDeck = [this] (int d)
    {
        auto& slot = syncUndo[(size_t) d];
        const auto now = juce::Time::getMillisecondCounter();
        auto& p = ctx.engine.params (d);
        if (slot.at != 0 && now - slot.at < 3000)
        {
            p.pitch.store (slot.pitch);   // otra vez en menos de 3 s: se deshace (vuelve al tempo de antes)
            slot.at = 0;
            notify (T ("SYNC deshecho: plato ") + deckLetter (d) + T (" vuelve a su tempo (") + juce::String (slot.pitch, 1).replaceCharacter ('.', ',') + " %)");
            return;
        }
        slot.pitch = p.pitch.load();
        slot.at = now;
        ctx.engine.send (CmdType::Sync, d);
    };
    ctx.exportMenu = [this] (const juce::String& title, const juce::StringArray& paths) { return library.exportMenu (title, paths); };
    {
        HealthCenter::Hooks h;
        h.listen = [this] (const juce::File& f, double at)
        {
            // al plato que no suena, en pausa, un poco antes del problema (para escucharlo por los auriculares)
            int d = -1;
            for (int k = 0; k < kNumDecks && d < 0; ++k) if (! ctx.engine.state (k).playing.load()) d = k;
            if (d < 0) { notify (T ("Los dos platos están sonando: para uno para escuchar el problema")); return; }
            // por dónde: 0 auriculares (sin tocar lo que oye el público) · 1 salida principal · 2 solo cargarlo en pausa
            int mode = ctx.props.getUserSettings()->getIntValue ("healthListen", 0);
            if (mode == 0 && ctx.engine.global().headphoneMode.load() == 0)
            {
                // sin auriculares configurados, «auriculares» sería la salida principal: con música sonando no se arriesga
                bool live = false;
                for (int k = 0; k < kNumDecks; ++k) live = live || ctx.engine.state (k).playing.load();
                if (live) { mode = 2; notify (T ("No tienes salida de auriculares configurada (Ajustes → Sonido): la canción queda cargada en pausa para no sonar al público")); }
                else mode = 1;
            }
            loadFile (d, f);
            pendingSeek[(size_t) d] = { f.getFullPathName(), at };
            auto& L = listening[(size_t) d];
            L = {};
            if (mode != 2) { L.mode = mode; L.until = 0; }
            notify (mode == 2 ? T ("En el plato ") + juce::String (deckLetter (d)) + T (", en pausa en ") + health::timeText (at) + T (": dale PLAY para oírlo")
                              : T ("Sonando ") + health::timeText (at) + (mode == 0 ? T (" por los auriculares") : T (" por la salida principal"))
                                + T (" durante 12 s (plato ") + juce::String (deckLetter (d)) + ")");
        };
        h.replaced = [this] (const juce::String& from, const juce::String& to)
        {
            for (auto& it : amQueue->items) if (it.e.path == from) it.e.path = to;
            amQueue->changed();
        };
        h.identify = [this] (const juce::File& f) { library.editTags ({ f.getFullPathName() }); };
        h.libraryChanged = [this] { library.refreshFromLibrary(); };
        healthCenter = std::make_unique<HealthCenter> (ctx, std::move (h));
    }
    ctx.checkHealth = [this] (const juce::StringArray& paths, const juce::String& title) { healthCenter->check (paths, title); };
    ctx.healthReport = [this] { healthCenter->showReport(); };
    ctx.notifyDone = [this] (const juce::String& m)
    {
        notify (m);
        // con TornaDJ en segundo plano: aviso del escritorio (notify-send, de libnotify), si el usuario no lo apagó
        if (demoMode || windowHasFocus() || ! ctx.props.getUserSettings()->getBoolValue ("desktopNotify", true)) return;
        const auto ns = juce::File ("/usr/bin/notify-send");
        if (! ns.existsAsFile()) return;
        std::thread ([args = juce::StringArray { ns.getFullPathName(), "-a", "TornaDJ", "-i", "tornadj", "TornaDJ", m }]
        {
            juce::ChildProcess p;
            if (p.start (args, 0)) p.waitForProcessToFinish (10000);   // se recoge el proceso (sin zombis)
        }).detach();
    };
    header = std::make_unique<Header> (*this);
    addAndMakeVisible (*header);
    addAndMakeVisible (waves);
    for (int d = 0; d < kNumDecks; ++d)
    {
        decks[(size_t) d] = std::make_unique<DeckView> (ctx, d);
        addChildComponent (*decks[(size_t) d]);
    }
    for (int s = 0; s < 2; ++s) { layerTabs[(size_t) s] = std::make_unique<LayerTabs> (ctx, s); addChildComponent (*layerTabs[(size_t) s]); }
    ctx.showDeck = [this] (int d)
    {
        if (d < 0 || d >= kNumDecks) return;
        if (d >= 2 && ! ctx.fourDecks) setFourDecks (true);
        ctx.layer[(size_t) (d % 2)] = d;
        resized();
        mixer.repaint();
        waves.repaint();
        for (auto& t : layerTabs) t->repaint();
    };
    addAndMakeVisible (mixer);
    addAndMakeVisible (library);
    toast = std::make_unique<Toast>();
    palette = std::make_unique<CommandPalette> ([this] (const juce::String& q) { return commandsFor (q); });
    addChildComponent (*palette);
    {
        StageView::Hooks sh;
        sh.state = [this] { pushRemoteState(); return remote.getState(); };
        sh.command = [this] (const juce::String& c, const juce::String& a) { runRemoteCommand (c, a); };
        sh.pendingRequests = [this] { int n = 0; for (auto& r : requestServer.requests()) n += r.status == 0 ? 1 : 0; return n; };
        sh.openRequests = [this] { if (ctx.openRequests) ctx.openRequests(); };
        sh.exit = [this] { leaveStage (SkinClassic); };
        stage = std::make_unique<StageView> (ctx, sh);
        addChildComponent (*stage);
    }
    addChildComponent (*toast);
    help = std::make_unique<HelpOverlay>();
    addChildComponent (*help);
    {
        wheelMovesControls().store (ctx.props.getUserSettings()->getBoolValue ("wheelControls", false));
        libraryOnly = ctx.props.getUserSettings()->getBoolValue ("libOnly", false);
        sideWidthPx = ctx.props.getUserSettings()->getIntValue ("sideW", 0);
        wavesHeightPx = ctx.props.getUserSettings()->getIntValue ("wavesH", 0);
        const int savedTab = ctx.props.getUserSettings()->getIntValue ("sideTab", 0);
        setSideTab (savedTab == 1 || savedTab == 3 ? savedTab : 0, false);
    }
    {
        // la vista elegida la última vez (el modo escenario también: así un bar puede dejarlo fijo con PIN)
        if (const auto cl = ctx.props.getUserSettings()->getValue ("customLayout"); cl.isNotEmpty()) view = ViewLayout::fromJson (cl);
        else view = ViewLayout::preset (0);
        if (const auto e = juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_VIEW", {}); e.isNotEmpty()) view = ViewLayout::preset (e.getIntValue());
        int sk = ctx.props.getUserSettings()->getIntValue ("skin", SkinClassic);
        if (const auto e = juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_SKIN", {}); e.isNotEmpty()) sk = e.getIntValue();
        if (sk != SkinClassic) setSkin (sk, false);
        if (ctx.props.getUserSettings()->getBoolValue ("uiEssential", false)) setEssentialView (true, false);
        if (const auto rf = ctx.props.getUserSettings()->getValue ("recFolder"); rf.isNotEmpty() && juce::File::isAbsolutePath (rf)) recordingsFolderRef() = juce::File (rf);
    }
    midi.onActivity = [this] { header->flashMidi(); };
    ctx.settingsChanged = [this] { videoPanel->reloadFromSettings(); themeCheck (true); };
    Library::markProvider() = [this] (const juce::String& p) { return ctx.marks.get (p); };
    ctx.runCommand = [this] (const juce::String& q)
    {
        // solo acciones de TornaDJ: nunca una canción que por casualidad tenga esas palabras en el título
        for (auto& it : commandsFor (q))
            if (it.run && it.group != T ("Canción") && it.group != T ("A la cola")) { it.run(); return; }
        notify (T ("No encontré: ") + q);
    };
    // 5.0.16: a quien ya usaba TornaDJ se le avisa una vez de que MÁS ▾ se repartió en cuatro menús
    {
        auto* us = ctx.props.getUserSettings();
        if (us->getIntValue ("wizardVersion", 0) >= 2 && ! us->getBoolValue ("menus5016Seen", false))
        {
            us->setValue ("menus5016Seen", true);
            juce::Component::SafePointer<MainComponent> safe (this);
            juce::Timer::callAfterDelay (4000, [safe]
            {
                if (safe != nullptr)
                    safe->notifyImportant (T ("Menús nuevos: MÁS ▾ se repartió en MÚSICA, FIESTA, EQUIPO y AYUDA (en pantallas estrechas, «MENÚ ▾»). "
                                              "Nada se quitó; Ctrl+K encuentra todo como antes."));
            });
        }
        else us->setValue ("menus5016Seen", true);
    }
    // el asistente se abre solo en el primer arranque (instalación nueva) y, una vez, a quien ya usaba TornaDJ
    // cuando llegó el asistente nuevo (5.0.9: Esencial / Profesional / Personalizado). Siempre se puede saltar.
    {
        auto* us = ctx.props.getUserSettings();
        const bool isDemo = juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_WAIT", {}).isNotEmpty() || juce::JUCEApplication::getCommandLineParameters().contains ("--demo");
        if (! isDemo && us->getIntValue ("wizardVersion", 0) < 2)
        {
            juce::Component::SafePointer<MainComponent> safe (this);
            juce::Timer::callAfterDelay (1500, [safe] { if (safe != nullptr && ! safe->demoMode) safe->showFirstRunWizard(); });
        }
        // quien ya usaba TornaDJ no vio el paso nuevo del asistente («¿Cómo quieres que suene tu música?»): se pregunta una vez
        else if (! isDemo && ! us->getBoolValue ("levelAsked", false))
        {
            juce::Component::SafePointer<MainComponent> safe (this);
            juce::Timer::callAfterDelay (5000, [safe] { if (safe != nullptr && ! safe->demoMode && ! safe->isLocked()) safe->askLeveling(); });
        }
        // ¿el perfil de evento activo todavía existe? (si se borró su archivo, se olvida y se avisa)
        juce::Component::SafePointer<MainComponent> safeP (this);
        juce::Timer::callAfterDelay (6000, [safeP] { if (safeP != nullptr && ! safeP->demoMode) safeP->activeProfileName (true); });
    }

    // copia de seguridad diaria de la biblioteca (en segundo plano)
    {
        const auto list = ctx.library.backups();
        if (list.empty() || juce::Time::getCurrentTime() - list.front().when > juce::RelativeTime::hours (20))
        {
            auto* lib = &ctx.library;
            launchBackground ([lib] { lib->makeBackup (juce::String::fromUTF8 ("Copia automática diaria")); });
        }
        if (ctx.library.recoveryNote.isNotEmpty())
        {
            const auto note = ctx.library.recoveryNote;
            juce::Component::SafePointer<MainComponent> safe (this);
            juce::Timer::callAfterDelay (1500, [safe, note] { if (safe != nullptr) safe->notify (note); });
        }
    }
    {
        juce::Component::SafePointer<MainComponent> safe (this);
        juce::Timer::callAfterDelay (1200, [safe] { if (safe != nullptr && ! safe->demoMode) safe->offerResume(); });
    }
    // --- tanda 3 ---
    ctx.fourVisible = props.getUserSettings()->getBoolValue ("fourVisible", true);
    if (props.getUserSettings()->getBoolValue ("fourDecks", false))
    {
        ctx.fourDecks = true;
        library.setFourDecks (true);
    }
    plugins = std::make_unique<PluginHost> (ctx.engine, ctx.props);
    {
        juce::Component::SafePointer<MainComponent> safe (this);
        juce::Timer::callAfterDelay (1500, [safe] { if (safe != nullptr) safe->plugins->restore(); });
    }
    ctx.openRadios = [this]
    {
        if (radioWindow == nullptr) radioWindow = std::make_unique<RadioWindow> (ctx, RadioWindow::Hooks { [this] (int d, const radio::Station& s) { loadRadio (d, s); } });
        radioWindow->setVisible (true); radioWindow->toFront (true);
    };
    ctx.openImport = [this]
    {
        if (importWindow == nullptr) importWindow = std::make_unique<ImportWindow> (ctx, [this] { library.rebuildTree(); library.showAllLibrary(); });
        importWindow->setVisible (true); importWindow->toFront (true);
    };
    ctx.openPlugins = [this]
    {
        if (pluginWindow == nullptr) pluginWindow = std::make_unique<PluginWindow> (ctx, *plugins);
        pluginWindow->setVisible (true); pluginWindow->toFront (true);
    };
    VinylWindow::applySaved (ctx);
    // controladora HID (la última que se usó, si está conectada)
    hid = std::make_unique<HidBridge> (ctx.midi);
    ctx.hid = hid.get();
    if (const auto want = props.getUserSettings()->getValue ("hidDevice"); want.isNotEmpty())
        for (auto& d : HidBridge::list())
            if (d.name == want) { juce::String err; if (! hid->open (d.path, err)) notify (T ("Controladora HID: ") + err); break; }
    // --- tanda 6 ---
    if (const auto pin = props.getUserSettings()->getValue ("remotePin"); pin.length() == 4) remote.pin = pin;
    else props.getUserSettings()->setValue ("remotePin", remote.pin);
    remote.onCommand = [this] (const juce::String& c, const juce::String& a) { runRemoteCommand (c, a); };
    remote.onSearch = [this] (const juce::String& q, bool fm) { return remoteSearch (q, fm); };
    requestServer.freeSearch = [this] (const juce::String& q) { return freeMusicSearch (q, 25); };
    requestServer.extra = [this] (const juce::String& path, const juce::StringPairArray& q, const juce::String& ip, juce::String& type) { return remote.handle (path, q, ip, type); };
    ctx.openRemote = [this]
    {
        if (remoteWindow == nullptr) remoteWindow = std::make_unique<RemoteWindow> (ctx, remote, requestServer);
        remoteWindow->setVisible (true); remoteWindow->toFront (true);
    };
    lightsSender.setFixtures (LightsWindow::loadFixtures());
    lightsSender.music = [this, clock = std::make_shared<BeatClock>()]
    {
        lights::Music m;
        const int d = liveDeck.load();
        if (d >= 0)
        {
            m.beats = clock->beats (ctx.engine, d, m.playing, m.bpm);
            m.energy = liveEnergy.load(); m.section = liveSection.load();
            m.level = juce::jmax (ctx.engine.state (d).peakL.load(), ctx.engine.state (d).peakR.load());
        }
        return m;
    };
    ctx.openLights = [this]
    {
        if (lightsWindow == nullptr) lightsWindow = std::make_unique<LightsWindow> (ctx, lightsSender);
        lightsWindow->setVisible (true); lightsWindow->toFront (true);
    };
    clockSender.source = [this, clock = std::make_shared<BeatClock>(), info = std::make_shared<std::pair<int, sync::Beat>>()]
    {
        sync::Beat b;
        const int d = liveDeck.load();
        if (d < 0) return b;
        b.beats = clock->beats (ctx.engine, d, b.playing, b.bpm);
        b.energy = liveEnergy.load();
        b.section = liveSection.load() >= 0 ? structure::name (liveSection.load()) : juce::String();
        // el título solo cambia cuando cambia la pista (número de serie atómico)
        const int serial = ctx.engine.state (d).trackSerial.load();
        if (serial != info->first)
        {
            info->first = serial;
            const juce::ScopedLock sl (liveTitleLock);
            info->second.title = liveTitle; info->second.artist = liveArtist;
        }
        b.title = info->second.title; b.artist = info->second.artist;
        return b;
    };
    ctx.openSync = [this]
    {
        if (syncWindow == nullptr) syncWindow = std::make_unique<SyncWindow> (ctx, clockSender);
        syncWindow->setVisible (true); syncWindow->toFront (true);
    };
    ctx.openSchool = [this]
    {
        if (schoolWindow == nullptr) schoolWindow = std::make_unique<SchoolWindow> (ctx);
        schoolWindow->setVisible (true); schoolWindow->toFront (true);
    };
    ctx.marksChanged = [this] { library.repaint(); if (amPanel != nullptr) amPanel->repaint(); };
    ctx.fetchLyrics = [this] (const juce::StringArray& paths)
    {
        if (paths.isEmpty()) return;
        notify (paths.size() == 1 ? T ("Buscando la letra…") : T ("Buscando la letra de ") + juce::String (paths.size()) + T (" canciones…"));
        struct Job { juce::String path, artist, title; double dur = 0; };
        std::vector<Job> jobs;
        for (auto& p : paths)
        {
            LibEntry e; Job j; j.path = p;
            if (ctx.library.lookup (juce::File (p), e)) { j.artist = e.artist; j.title = e.title; j.dur = e.duration; }
            if (j.title.isEmpty())
            {
                // sin etiquetas: «Artista - Título» en el nombre del archivo
                const auto n = juce::File (p).getFileNameWithoutExtension();
                j.artist = n.upToFirstOccurrenceOf (" - ", false, false).trim(); j.title = n.fromFirstOccurrenceOf (" - ", false, false).trim();
                if (j.title.isEmpty()) { j.title = n; j.artist.clear(); }
            }
            jobs.push_back (j);
        }
        juce::Component::SafePointer<MainComponent> safe (this);
        auto stop = std::make_shared<std::atomic<bool>> (false);
        const int task = ctx.tasks.begin (T ("Letras de ") + juce::String ((int) jobs.size()) + T (" canciones (LRCLIB)"), [stop] { stop->store (true); });
        auto* tasks = &ctx.tasks;
        launchBackground ([safe, jobs, stop, task, tasks]
        {
            int found = 0, already = 0, k = 0; juce::String lastErr;
            for (auto& j : jobs)
            {
                if (safe == nullptr || stop->load()) break;
                tasks->progress (task, (float) k++ / (float) jobs.size(), j.title);
                if (Lyrics::existsFor (juce::File (j.path))) { ++already; continue; }
                juce::String err;
                if (Lyrics::download (juce::File (j.path), j.artist, j.title, j.dur, err) != nullptr) ++found; else lastErr = j.title + ": " + err;
                juce::MessageManager::callAsync ([safe, p = j.path]
                {
                    if (safe == nullptr) return;
                    safe->ctx.marks.invalidate (p);
                    // si está en un plato, la letra aparece ya en el vídeo
                    for (int d = 0; d < kNumDecks; ++d)
                        if (auto t = safe->ctx.engine.getTrack (d); t != nullptr && t->file.getFullPathName() == p && safe->videoMixer != nullptr)
                            safe->videoMixer->setLyrics (d, Lyrics::findFor (t->file));
                    if (safe->ctx.marksChanged) safe->ctx.marksChanged();
                });
                juce::Thread::sleep (250);   // con calma: LRCLIB es un servicio comunitario
            }
            tasks->end (task, juce::String (found) + T (" nuevas, ") + juce::String (already) + T (" ya estaban"));
            if (safe == nullptr) return;
            juce::MessageManager::callAsync ([safe, found, already, lastErr, n = (int) jobs.size()]
            {
                if (safe == nullptr) return;
                safe->notify (n == 1 ? (found == 1 ? T ("Letra encontrada y guardada") : already == 1 ? T ("Esa canción ya tenía letra") : T ("Sin letra: ") + lastErr)
                                     : T ("Letras: ") + juce::String (found) + T (" nuevas, ") + juce::String (already) + T (" ya estaban, ")
                                       + juce::String (n - found - already) + T (" sin encontrar"));
            });
        }, 10);
    };
    ctx.wantHqStems = [this] (int d)
    {
        auto t = ctx.engine.getTrack (d);
        if (t == nullptr || t->isLive() || (! stems::findDemucs().existsAsFile() && ! stems::hasDemucsCache (t->file))) return;
        const auto* s = t->stems.load();
        if (s != nullptr && s->method == "Demucs") return;
        ctx.stemStatus[(size_t) d] = T ("Preparando la voz con IA para el karaoke…");
        stemWorker->request (t, 2, true);   // el karaoke va primero (y si ya están guardados, se cargan al momento)
    };
    ctx.openFreeMusic = [this]
    {
        if (freeMusic == nullptr) freeMusic = std::make_unique<FreeMusicWindow> (ctx);
        freeMusic->setVisible (true); freeMusic->toFront (true);
    };
    ctx.addLibraryFolder = [this] (const juce::File& f) { library.addFolderQuietly (f); };
    ctx.libraryChanged = [this] { library.refreshFromLibrary(); library.rebuildTree(); library.syncNow (false); };
    ctx.listsChanged = [this] { library.rebuildTree(); };
    ctx.revealInLibrary = [this] (const juce::String& path) { library.revealFile (path); };
    ctx.showHealthOf = [this] (const juce::String& path)
    {
        LibEntry e;
        if (! ctx.library.lookupFast (path, e) || e.health < 0) { if (ctx.checkHealth) ctx.checkHealth ({ path }, juce::File (path).getFileName()); return; }
        healthCenter->showReport ({ path });
    };
    setupLock();
    curveBook = std::make_unique<eqcurves::Book> (ctx.library);
    ctx.curves = curveBook.get();
    ctx.curvesChanged = [this]
    {
        for (int d = 0; d < kNumDecks; ++d) if (auto t = ctx.engine.getTrack (d)) applyToneCurve (d, t);
    };
    {
        juce::Component::SafePointer<MainComponent> safe (this);
        juce::Timer::callAfterDelay (4000, [safe] { if (safe != nullptr && safe->curveBook != nullptr) safe->curveBook->rebuildAutomatic(); });
    }
    cdPlayer = std::make_unique<cdsource::Player> (ctx.library);
    ctx.cd = cdPlayer.get();
    cdPlayer->onChange = [this] { cdChanged(); };
    ctx.openSoundLab = [this] (const juce::StringArray& paths)
    {
        if (soundLab == nullptr) soundLab = std::make_unique<SoundLabWindow> (ctx, paths);
        else soundLab->setSongs (paths);
        soundLab->setVisible (true); soundLab->toFront (true);
    };
    ctx.openRestore = [this] (const juce::StringArray& paths)
    {
        if (restoreWindow == nullptr) restoreWindow = std::make_unique<RestoreWindow> (ctx);
        restoreWindow->setVisible (true); restoreWindow->toFront (true);
        if (! paths.isEmpty()) restoreWindow->openFile (juce::File (paths[0]));
    };
    ctx.openConverter = [this] (const juce::StringArray& paths) { showConverter (paths); };
    ctx.openRipCd = [this]
    {
        if (ripWindow == nullptr) ripWindow = std::make_unique<RipWindow> (ctx);
        ripWindow->setVisible (true); ripWindow->toFront (true);
    };
    ctx.openMixEditor = [this]
    {
        if (mixEditor == nullptr) mixEditor = std::make_unique<MixEditorWindow> (ctx);
        mixEditor->setVisible (true); mixEditor->toFront (true);
    };
    AnnouncerPanel::naturalVoice() = [this]
    {
        auto* s = ctx.props.getUserSettings();
        return s->getBoolValue ("piperOn", true) ? s->getValue ("piperVoice", "es_MX-claude-high") : juce::String();
    };
    ctx.makeLyrics = [this] (const juce::File& f) { makeLyrics (f); };
    ctx.editLyrics = [this] (const juce::File& f)
    {
        LibEntry e;
        const double dur = ctx.library.lookup (f, e) ? e.duration : 0.0;
        juce::Component::SafePointer<MainComponent> safe (this);
        lyricsedit::open (ctx, f, dur, [safe] (const juce::File& song)
        {
            if (safe == nullptr) return;
            safe->ctx.marks.invalidate (song.getFullPathName());
            if (safe->ctx.marksChanged) safe->ctx.marksChanged();
            for (int d = 0; d < kNumDecks; ++d)
                if (auto tt = safe->ctx.engine.getTrack (d); tt != nullptr && tt->file == song)
                    safe->videoMixer->setLyrics (d, Lyrics::findFor (song));
        });
    };
    ctx.openAssistant = [this]
    {
        if (assistantWindow == nullptr)
        {
            AssistantWindow::Hooks h;
            h.toAutomix = [this] (const juce::StringArray& paths, bool replace)
            {
                if (replace) amQueue->replaceWith (paths); else amQueue->add (paths);
                setSideTab (0, true);
            };
            h.listsChanged = [this] { library.rebuildTree(); };
            assistantWindow = std::make_unique<AssistantWindow> (ctx, std::move (h));
        }
        assistantWindow->setVisible (true); assistantWindow->toFront (true);
    };
    ctx.openAi = [this]
    {
        if (aiWindow == nullptr) aiWindow = std::make_unique<AiWindow> (ctx, AiWindow::Hooks { [this] (const juce::File& wav) { announcer->playFile (wav, true); } });
        aiWindow->setVisible (true); aiWindow->toFront (true);
    };
    ctx.openControllers = [this]
    {
        if (controllerWindow == nullptr) controllerWindow = std::make_unique<ControllerWindow> (ctx, [] {});
        controllerWindow->setVisible (true); controllerWindow->toFront (true);
    };
    ctx.openVinyl = [this]
    {
        if (vinylWindow == nullptr) vinylWindow = std::make_unique<VinylWindow> (ctx);
        vinylWindow->setVisible (true); vinylWindow->toFront (true);
    };
    voiceListener = std::make_unique<voice::Listener> (ctx.engine);
    voiceListener->onStatus = [this] (const juce::String& s, bool err)
    {
        voiceState.status = s; voiceState.error = err;
        if (err) notify (T ("Control por voz: ") + s);
    };
    voiceListener->onPartial = [this] (const juce::String& t) { voiceState.partial = t; };
    voiceListener->onText = [this] (const juce::String& t)
    {
        voiceState.partial.clear();
        voiceState.heard = t;
        auto* s = ctx.props.getUserSettings();
        const auto c = voice::parse (t, s->getValue ("voiceWake", "torna"), s->getBoolValue ("voiceRequireWake", true));
        if (c.kind != voice::Command::None) runVoiceCommand (c);
    };
    ctx.openVoice = [this]
    {
        if (voiceWindow == nullptr)
        {
            VoiceWindow::Hooks h;
            h.setEnabled = [this] (bool on) { setVoiceEnabled (on); };
            h.isRunning = [this] { return voiceListener->isRunning(); };
            h.level = [this] { return voiceListener->level.load(); };
            voiceWindow = std::make_unique<VoiceWindow> (ctx, voiceState, std::move (h));
        }
        voiceWindow->setVisible (true); voiceWindow->toFront (true);
    };
    if (props.getUserSettings()->getBoolValue ("voiceAuto", false) && voice::installed())
    {
        juce::Component::SafePointer<MainComponent> safe (this);
        juce::Timer::callAfterDelay (2500, [safe] { if (safe != nullptr && ! safe->demoMode) safe->setVoiceEnabled (true); });
    }
    {
        Mpris::Hooks h;
        h.playPause = [this] { mediaPlayPause (0, "la tecla ⏯ (MPRIS)"); };
        h.play = [this] { mediaPlayPause (1, "el sistema (MPRIS: play)"); };
        h.pause = [this]
        {
            // «Pause» explícito lo manda el escritorio por su cuenta (al quitar el HDMI, al cambiar la salida de sonido,
            // al bloquear la sesión…). La tecla ⏯ del teclado manda «PlayPause». Con el automix encendido, por defecto
            // la música sigue: en un evento, desconectar el proyector no debe parar la fiesta.
            if (am.on && ! ctx.props.getUserSettings()->getBoolValue ("amObeySysPause", false))
            {
                amLog (T ("el sistema pidió pausa (MPRIS) y se ignora: el automix sigue (Automix → Ajustes ▾ para cambiarlo)"));
                return;
            }
            mediaPlayPause (-1, "el sistema (MPRIS: pausa)");
        };
        h.stop = [this] { if (am.on) setAutomix (false); for (int d = 0; d < kNumDecks; ++d) ctx.engine.send (CmdType::Pause, d); };
        h.next = [this] { if (am.on) automixSkip(); else notify (T ("Tecla «siguiente»: activa el automix para pasar de canción")); };
        h.previous = [this] { automixPrevious(); };
        h.raise = [this] { if (auto* w = getTopLevelComponent()) { if (auto* pw = w->getPeer()) pw->setMinimised (false); w->toFront (true); } };
        h.setVolume = [this] (double v) { ctx.engine.global().master.store ((float) v); };
        h.state = [this]
        {
            Mpris::State s;
            int d = audibleDeck();
            for (int i = 0; i < kNumDecks && d < 0; ++i) if (ctx.engine.state (i).playing.load()) d = i;
            if (d < 0) d = ctx.engine.global().crossfader.load() < 0.5f ? 0 : 1;
            auto t = ctx.engine.getTrack (d);
            s.loaded = t != nullptr;
            for (int i = 0; i < kNumDecks; ++i) s.playing = s.playing || ctx.engine.state (i).playing.load();
            s.volume = ctx.engine.global().master.load();
            if (t != nullptr)
            {
                s.serial = t->serial;
                s.title = t->title; s.artist = t->artist;
                s.length = t->durationSeconds(); s.position = ctx.engine.state (d).position.load();
                if (t->serial != mprisArtSerial)
                {
                    // carátula para el escritorio: se guarda en ~/.cache y se pasa como file://
                    mprisArtSerial = t->serial; mprisArt.clear();
                    juce::Component::SafePointer<MainComponent> safe (this);
                    const auto f = t->file; const int serial = t->serial;
                    if (! t->isLive())
                        launchBackground ([safe, f, serial]
                        {
                            const auto img = ffmpeg::readCover (f);
                            if (! img.isValid()) return;
                            const auto out = juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile (".cache/tornadj/caratula-" + juce::String (serial % 4) + ".png");
                            out.getParentDirectory().createDirectory();
                            juce::FileOutputStream os (out);
                            if (! os.openedOk()) return;
                            os.setPosition (0); os.truncate();
                            juce::PNGImageFormat png;
                            if (! png.writeImageToStream (img.rescaled (juce::jmin (512, img.getWidth()), juce::jmin (512, img.getHeight())), os)) return;
                            os.flush();
                            juce::MessageManager::callAsync ([safe, out, serial] { if (safe != nullptr && safe->mprisArtSerial == serial) safe->mprisArt = juce::URL (out).toString (false); });
                        }, 15);
                }
                s.artUrl = mprisArt;
                if (s.artUrl.isNotEmpty()) s.title = t->title;   // fuerza el aviso de cambio cuando llega la carátula
                LibEntry e;
                if (! t->isLive() && ctx.library.lookup (t->file, e)) s.album = e.album;
            }
            return s;
        };
        mpris = std::make_unique<Mpris> (std::move (h));
    }

    // vigilante de rendimiento: bloqueos de la interfaz, cortes de audio y memoria → rendimiento.log
    watchdog = std::make_unique<Watchdog> (Library::dataDirectory().getChildFile ("rendimiento.log"), ctx.devices);
    watchdog->setEngine (&ctx.engine);
    setWantsKeyboardFocus (true);
    setSize (1440, 900);
    // ahorro de CPU: la ventana se anima a 30 fotogramas/s en vez de 60 (la música y el vídeo no cambian)
    startTimerHz (ctx.props.getUserSettings()->getBoolValue ("uiEco", false) || juce::SystemStats::getEnvironmentVariable ("TORNADJ_UI_ECO", {}).isNotEmpty() ? 30 : 60);
}

void MainComponent::applyRenderer (bool tell)
{
   #if JUCE_WINDOWS
    static bool softwareOnly = false;
    static juce::StringArray adapters;
    static bool probed = false;
    if (! probed)
    {
        probed = true;
        adapters = platform::graphicsAdapters (softwareOnly);
        if (watchdog != nullptr) watchdog->note (T ("Tarjeta gráfica: ") + (adapters.isEmpty() ? T ("(no se pudo saber)") : adapters.joinIntoString (" · ")));
    }
    const int choice = ctx.props.getUserSettings()->getIntValue ("winRenderer", 0);
    // «automático»: si la tarjeta gráfica trabó la ventana varias veces, se queda con el procesador (se recuerda)
    const bool autoSw = ctx.props.getUserSettings()->getBoolValue ("winRendererAutoSoftware", false);
    const bool software = choice == 2 || (choice == 0 && (softwareOnly || autoSw));
    const juce::String wanted = software ? "Software Renderer" : "Direct2D";
    for (int i = 0; i < juce::ComponentPeer::getNumPeers(); ++i)
        if (auto* peer = juce::ComponentPeer::getPeer (i))
        {
            // los menús y los globos de ayuda se quedan como nacen: cambiarles el dibujo con el menú ya abierto
            // lo hacía «saltar» (pasaba cada 2 s con «software» elegido). Duran un instante y no hace falta.
            if ((peer->getStyleFlags() & juce::ComponentPeer::windowIsTemporary) != 0) continue;
            const auto engines = peer->getAvailableRenderingEngines();
            const int idx = engines.indexOf (wanted);
            if (idx >= 0 && peer->getCurrentRenderingEngine() != idx) peer->setCurrentRenderingEngine (idx);
        }
    if (tell)
    {
        if (watchdog != nullptr) watchdog->note (T ("Dibujo de la ventana: ") + (software ? T ("con el procesador (software)") : T ("con la tarjeta gráfica (Direct2D)")));
        notify (software ? T ("La ventana se dibuja con el procesador") : T ("La ventana se dibuja con la tarjeta gráfica (Direct2D)"));
    }
    else if (frame < 2 && watchdog != nullptr)
        watchdog->note (T ("Dibujo de la ventana: ") + (software ? T ("con el procesador (software)") : T ("con la tarjeta gráfica (Direct2D)"))
                        + (choice == 0 ? T (" · automático") : juce::String()));
   #else
    juce::ignoreUnused (tell);
   #endif
}

void MainComponent::setEcoMode (bool on)
{
    ctx.props.getUserSettings()->setValue ("uiEco", on);
    startTimerHz (on ? 30 : 60);
    notify (on ? T ("Modo ahorro: la ventana se anima a 30 fotogramas/s (menos CPU; el sonido no cambia)")
               : T ("Animación fluida: 60 fotogramas/s"));
}

// ------------------------------------------------------------------------------------------------
// Menús de arriba (5.0.16): lo que antes estaba todo junto en MÁS ▾, repartido por tema y sin repetir.
juce::PopupMenu MainComponent::buildMusicMenu()
{
    juce::PopupMenu m;
    m.addSectionHeader (T ("MÚSICA: traer y cuidar canciones"));
    m.addItem (T ("Pasar un CD a mi música (ripear)…"), [this] { ctx.openRipCd(); });
    m.addItem (T ("Música libre: Jamendo, Internet Archive, ccMixter…"), [this] { ctx.openFreeMusic(); });
    m.addItem (T ("Radios por Internet…"), [this] { ctx.openRadios(); });
    m.addItem (T ("Importar biblioteca de Rekordbox, VirtualDJ o Mixxx…"), [this] { ctx.openImport(); });
    m.addItem (T ("Convertidor de audio (MP3, FLAC, WAV, M4A, OGG)…"), [this] { showConverter ({}); });
    m.addSeparator();
    m.addItem (T ("Restaurar vinilos y casetes…"), [this] { ctx.openRestore ({}); });
    m.addItem (T ("Sonido parejo por género…"), [this] { ctx.openSoundLab ({}); });
    m.addItem (T ("Editar grabaciones (arreglar mezclas)…"), [this] { ctx.openMixEditor(); });
    return m;
}

juce::PopupMenu MainComponent::buildPartyMenu()
{
    juce::PopupMenu m;
    m.addSectionHeader (T ("FIESTA: todo lo del evento"));
    m.addItem (T ("Peticiones del público desde el celular…"), [this] { if (ctx.openRequests) ctx.openRequests(); });
    m.addItem (T ("Control remoto desde el celular…"), [this] { ctx.openRemote(); });
    m.addItem (T ("Karaoke: cola de cantantes…"), [this] { if (ctx.openKaraoke) ctx.openKaraoke(); });
    m.addItem (T ("Estudio de jingles: tu voz sobre música…"), [this] { showJingleStudio(); });
    m.addItem (T ("Mapa de energía y sugerencias…"), [this] { if (ctx.openEnergy) ctx.openEnergy(); });
    m.addItem (T ("Luces al ritmo (DMX, Art-Net, WLED)…") + (lightsSender.isRunning() ? T ("   ● encendidas") : juce::String()), [this] { ctx.openLights(); });
    m.addItem (T ("Emitir en directo (radio por Internet)"), [this] { if (ctx.toggleBroadcast) ctx.toggleBroadcast(); });
    m.addSeparator();
    m.addItem (T ("Lista de comprobación antes del evento…"), [this] { showChecklist(); });
    m.addItem (T ("Bloquear TornaDJ con clave (modo bar)…"), [this] { if (ctx.lockApp) ctx.lockApp(); });
    return m;
}

juce::PopupMenu MainComponent::buildEquipMenu()
{
    juce::PopupMenu m;
    m.addSectionHeader (T ("EQUIPO: lo que se conecta"));
    m.addItem (T ("Modo 4 platos"), true, ctx.fourDecks, [this] { setFourDecks (! ctx.fourDecks); });
    m.addItem (T ("   Los 4 platos a la vista (compactos, como Mixxx y VirtualDJ)"), ctx.fourDecks, ctx.fourDecks && ctx.fourVisible, [this]
    {
        ctx.fourVisible = true; ctx.props.getUserSettings()->setValue ("fourVisible", true); resized(); mixer.resized(); repaint();
    });
    m.addItem (T ("   Por pisos: A/C a la izquierda y B/D a la derecha (platos grandes)"), ctx.fourDecks, ctx.fourDecks && ! ctx.fourVisible, [this]
    {
        ctx.fourVisible = false; ctx.props.getUserSettings()->setValue ("fourVisible", false); resized(); mixer.resized(); repaint();
    });
    m.addItem (T ("Controladoras: presets de más de 200 modelos…"), [this] { ctx.openControllers(); });
    m.addItem (T ("Vinilo de control (tocadiscos con timecode)…"), [this] { ctx.openVinyl(); });
    m.addItem (T ("Efectos externos (plugins LV2, VST3, LADSPA)…"), [this] { ctx.openPlugins(); });
   #if JUCE_WINDOWS
    m.addItem (T ("Sonido de otra aplicación (solo en Linux)"), false, false, [] {});
   #else
    m.addSubMenu (T ("Sonido de otra aplicación (Spotify, YouTube, navegador…)"), appAudioMenu());
   #endif
    m.addItem (T ("Sincronía: reloj MIDI y OSC…"), [this] { ctx.openSync(); });
    m.addItem (T ("Ecualizador del master (10 bandas)…") + (ctx.engine.global().masterEqOn.load() ? T ("   ● encendido") : juce::String()), [this] { showMasterEq(); });
    m.addSeparator();
    m.addItem (T ("Teclas multimedia del teclado (MPRIS): ") + (mpris != nullptr && mpris->isActive() ? T ("activas") : T ("no disponibles")), false, false, [] {});
    return m;
}

juce::PopupMenu MainComponent::buildHelpMenu()
{
    juce::PopupMenu m;
    m.addSectionHeader (T ("AYUDA: aprender y que te ayuden"));
    m.addItem (T ("Manual completo (de novato a experto)"), [this] { openManual(); });
    m.addItem (T ("Resumen rápido y atajos de teclado   F1"), [this] { help->setVisible (true); help->toFront (true); });
    m.addItem (T ("Escuela DJ: lecciones y entrenador…"), [this] { ctx.openSchool(); });
    m.addItem (T ("Asistente DJ: arma un set con una frase…"), [this] { ctx.openAssistant(); });
    m.addItem (T ("Inteligencia artificial libre (letras, voces, asistente)…"), [this] { ctx.openAi(); });
    m.addItem (T ("Control por voz…") + (voiceListener->isRunning() ? T ("   ● escuchando") : juce::String()), [this] { ctx.openVoice(); });
    return m;
}

/** En pantallas estrechas los cuatro menús van juntos en un solo botón «MENÚ ▾», con los mismos submenús. */
juce::PopupMenu MainComponent::buildMoreMenu()
{
    juce::PopupMenu m;
    m.addSubMenu (T ("MÚSICA"), buildMusicMenu());
    m.addSubMenu (T ("FIESTA"), buildPartyMenu());
    m.addSubMenu (T ("EQUIPO"), buildEquipMenu());
    m.addSubMenu (T ("AYUDA"), buildHelpMenu());
    return m;
}

void MainComponent::showMoreMenu (juce::Component* target, int which)
{
    auto m = which == 1 ? buildMusicMenu() : which == 2 ? buildPartyMenu() : which == 3 ? buildEquipMenu() : which == 4 ? buildHelpMenu() : buildMoreMenu();
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (target));
}

void MainComponent::makeLyrics (const juce::File& song)
{
    const auto fakeHelper = juce::SystemStats::getEnvironmentVariable ("TORNADJ_WHISPER_HELPER", {});   // pruebas
    if (! aitools::lyricsInstalled() && fakeHelper.isEmpty())
    {
        notify (T ("Para crear letras con IA, instala Whisper (se abre la ventana de IA)"));
        ctx.openAi();
        return;
    }
    if (lyricsBusy.exchange (true)) { notify (T ("Ya se está creando una letra: espera a que termine")); return; }
    // si la canción está cargada, se aprovechan sus stems (la voz ya separada)
    TrackData::Ptr loaded;
    for (int d = 0; d < kNumDecks; ++d) if (auto t = ctx.engine.getTrack (d); t != nullptr && t->file == song) loaded = t;
    const auto model = ctx.props.getUserSettings()->getValue ("whisperModel", "small");
    notify (T ("Creando la letra de «") + song.getFileNameWithoutExtension() + T ("» con IA… (puede tardar unos minutos)"));
    juce::Component::SafePointer<MainComponent> safe (this);
    launchBackground ([safe, song, loaded, model, fakeHelper]
    {
        TrackData::Ptr t = loaded;
        std::unique_ptr<StemSet> own;
        std::atomic<bool> cancel { false };
        juce::String err;
        if (t == nullptr)
        {
            juce::AudioFormatManager fm; fm.registerBasicFormats();
            t = new TrackData(); t->file = song;
            if (analyzer::decodeFile (fm, song, t->audio, t->sampleRate, err, &cancel)) t->numSamples = t->audio.getNumSamples();
            else t = nullptr;
        }
        if (t != nullptr && t->stems.load() == nullptr)
            own = stems::separateDsp (*t, cancel);              // la voz separada se entiende mejor
        bool ok = false;
        const auto lrc = Lyrics::cachedFileFor (song);
        if (t != nullptr)
        {
            const auto wav = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tornadj-voz-" + juce::String::toHexString (juce::Random::getSystemRandom().nextInt()) + ".wav");
            ok = aitools::writeVocalsWav (*t, wav, own.get())
                 && aitools::transcribe (wav, lrc, "es", model, cancel, [safe] (float p)
                    {
                        static int last = -1;
                        const int pc = (int) (p * 100) / 25;
                        if (pc != last) { last = pc; juce::MessageManager::callAsync ([safe, p] { if (safe != nullptr) safe->notify (T ("Letra con IA: ") + juce::String ((int) (p * 100)) + " %"); }); }
                    }, err, juce::StringArray::fromTokens (fakeHelper, " ", "\"\""));
            wav.deleteFile();
        }
        juce::MessageManager::callAsync ([safe, ok, err, song]
        {
            if (safe == nullptr) return;
            safe->lyricsBusy.store (false);
            if (! ok) { safe->notify (T ("No se pudo crear la letra: ") + err); return; }
            // la marca «LETRA» de la biblioteca se calcula una vez y se guarda: hay que volver a mirarla
            safe->ctx.marks.invalidate (song.getFullPathName());
            if (safe->ctx.marksChanged) safe->ctx.marksChanged();
            for (int d = 0; d < kNumDecks; ++d)
                if (auto tt = safe->ctx.engine.getTrack (d); tt != nullptr && tt->file == song)
                    safe->videoMixer->setLyrics (d, Lyrics::findFor (song));
            safe->ctx.notifyDone (T ("Letra creada con IA: actívala en VÍDEO → karaoke (revísala: la IA puede equivocarse en alguna palabra)"));
        });
    }, 14);
}

double MainComponent::BeatClock::beats (AudioEngine& e, int deck, bool& playing, double& bpm)
{
    auto& st = e.state (deck);
    playing = st.playing.load();
    const double base = st.bpm.load(), tempo = st.tempo.load(), pos = st.position.load(), fb = st.firstBeat.load();
    bpm = base * tempo;
    if (base <= 0) return 0;
    const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
    if (pos != lastPos) { lastPos = pos; lastT = now; }
    const double predicted = pos + (playing ? juce::jmin (0.1, now - lastT) * tempo : 0.0);
    return (predicted - fb) * base / 60.0;
}

void MainComponent::updateLiveInfo()
{
    // el plato que más se oye manda en las luces, el reloj y el control remoto
    int best = -1; float g = 0;
    const float x = ctx.engine.global().crossfader.load();
    for (int d = 0; d < kNumDecks; ++d)
    {
        if (ctx.engine.getTrack (d) == nullptr) continue;
        auto& p = ctx.engine.params (d);
        const int a = p.xfAssign.load();
        const float xg = a == 0 ? juce::jmin (1.0f, 2.0f * (1.0f - x)) : (a == 2 ? juce::jmin (1.0f, 2.0f * x) : 1.0f);
        const float gain = p.volume.load() * p.volume.load() * xg * (ctx.engine.state (d).playing.load() ? 1.0f : 0.05f);
        if (gain > g || best < 0) { g = gain; best = d; }
    }
    liveDeck.store (best);
    if (best < 0) return;
    auto t = ctx.engine.getTrack (best);
    liveEnergy.store (t->analysis.energy > 0 ? t->analysis.energy : 5.0f);
    const double pos = ctx.engine.state (best).position.load();
    int sec = -1;
    for (auto& s : t->analysis.sections) if (pos >= s.start && pos < s.end) sec = s.kind;
    liveSection.store (sec);
    const juce::ScopedLock sl (liveTitleLock);
    liveTitle = t->title; liveArtist = t->artist;
}

void MainComponent::logSession()
{
    std::array<mixedit::DeckSnap, kNumDecks> d {};
    juce::StringArray paths;
    const float x = ctx.engine.global().crossfader.load();
    for (int k = 0; k < kNumDecks; ++k)
    {
        auto t = ctx.engine.getTrack (k);
        paths.add (t != nullptr && ! t->isLive() ? t->file.getFullPathName() : juce::String());
        if (t == nullptr || t->isLive()) continue;
        auto& st = ctx.engine.state (k); auto& p = ctx.engine.params (k);
        const int a = p.xfAssign.load();
        const float xg = a == 0 ? juce::jmin (1.0f, 2.0f * (1.0f - x)) : (a == 2 ? juce::jmin (1.0f, 2.0f * x) : 1.0f);
        d[(size_t) k] = { k, st.position.load(), st.playing.load(), st.tempo.load(), st.bpm.load(), st.firstBeat.load(), p.volume.load() * p.volume.load() * xg };
    }
    sessionLog.add (ctx.engine.recordingSeconds(), d, paths);
}

void MainComponent::pushRemoteState()
{
    RemoteControl::State s;
    const int d = audibleDeck() >= 0 ? audibleDeck() : liveDeck.load();
    if (d >= 0)
        if (auto t = ctx.engine.getTrack (d))
        {
            s.now = t->title; s.artist = t->artist; s.deck = deckLetter (d);
            auto& st = ctx.engine.state (d);
            s.remaining = t->isLive() ? 0 : (st.duration.load() - st.position.load()) / juce::jmax (0.05, st.tempo.load());
            s.bpm = st.bpm.load() * st.tempo.load();
        }
    for (int k = 0; k < kNumDecks; ++k) s.playing = s.playing || ctx.engine.state (k).playing.load();
    s.automix = am.on;
    if (am.on) { const int n = amQueue->nextIndex(); if (n >= 0) s.next = amQueue->items[(size_t) n].e.title; }
    {
        const auto qs = amQueue->stats (amPanel != nullptr ? amPanel->nowLeft : 0.0);
        s.queueSongs = qs.pending; s.queueSeconds = qs.seconds; s.queueEnds = am.on && qs.seconds > 0 ? clockText (qs.endsAt) : juce::String();
        s.warning = queueWarning;
    }
    s.mic = ctx.engine.global().micOn.load();
    s.recording = ctx.engine.isRecording();
    s.master = ctx.engine.global().master.load();
    s.crossfader = ctx.engine.global().crossfader.load();
    s.jingles = announcer->jingleNames();
    for (int k = 0; k < kNumSamplerSlots; ++k) if (auto smp = ctx.engine.getSample (k)) s.pads.add (smp->name);
    // las próximas de la cola (en la tableta se ven al lado de los controles)
    for (int i = 0; i < (int) amQueue->items.size() && s.upcoming.size() < 12; ++i)
        if (const auto& it = amQueue->items[(size_t) i]; ! it.played && i != amQueue->current)
            s.upcoming.add (it.e.title + (it.e.artist.isNotEmpty() ? T (" — ") + it.e.artist : juce::String()));
    // la cola entera («Ver la cola» en el celular): la que suena y las que faltan, en orden, con la hora
    // aproximada a la que empieza cada una (misma cuenta que «termina hacia las…»: cada mezcla solapa unos segundos)
    {
        const double overlap = amQueue->settings.mixSeconds > 0 ? amQueue->settings.mixSeconds : 6.0;
        const double nowLeft = amPanel != nullptr ? amPanel->nowLeft : 0.0;
        double at = juce::jmax (0.0, nowLeft - overlap);
        const auto now = juce::Time::getCurrentTime();
        if (amQueue->current >= 0 && amQueue->current < (int) amQueue->items.size())
        {
            const auto& e = amQueue->items[(size_t) amQueue->current].e;
            RemoteControl::State::QueueItem q; q.title = e.title; q.artist = e.artist; q.duration = e.duration; q.playingNow = true;
            q.index = amQueue->current; q.key = remoteQueueKey (e.path);
            s.queue.push_back (q);
        }
        for (int i = 0; i < (int) amQueue->items.size() && s.queue.size() < 300; ++i)
        {
            const auto& it = amQueue->items[(size_t) i];
            if (i == amQueue->current) continue;
            if (it.played) { ++s.queuePlayed; continue; }
            RemoteControl::State::QueueItem q; q.title = it.e.title; q.artist = it.e.artist; q.duration = it.e.duration;
            q.index = i; q.key = remoteQueueKey (it.e.path);
            q.skipped = amQueue->isDamaged (i);
            if (! q.skipped)
            {
                if (am.on) q.startsAt = clockText (now + juce::RelativeTime::seconds (at));
                at += juce::jmax (0.0, it.e.duration - overlap);
            }
            s.queue.push_back (q);
        }
    }
    remote.setState (s);
}

juce::var MainComponent::remoteSearch (const juce::String& q, bool fm)
{
    juce::Array<juce::var> out;
    auto fold = [] (juce::String s)
    {
        s = s.toLowerCase();
        const char* from[] = { "á", "é", "í", "ó", "ú", "ü", "ñ" }; const char* to[] = { "a", "e", "i", "o", "u", "u", "n" };
        for (int i = 0; i < 7; ++i) s = s.replace (juce::String::fromUTF8 (from[i]), to[i]);
        return s;
    };
    const auto words = juce::StringArray::fromTokens (fold (q), " ", "");
    if (words.isEmpty()) return out;
    {
        const juce::ScopedLock sl (searchLock);
        if (searchSongs.empty())   // el servidor de peticiones aún no publicó la biblioteca: se toma ahora
            for (const auto& e : ctx.library.allEntries())
                searchSongs.push_back ({ e.path, e.title.isNotEmpty() ? e.title : juce::File (e.path).getFileNameWithoutExtension(), e.artist, e.duration });
        for (auto& s : searchSongs)
        {
            const auto hay = fold (s.title + " " + s.artist + " " + juce::File (s.path).getFileNameWithoutExtension());
            bool all = true; for (auto& w : words) if (! hay.contains (w)) { all = false; break; }
            if (! all) continue;
            auto* x = new juce::DynamicObject();
            x->setProperty ("id", "S" + juce::String::toHexString (s.path.hashCode64()));
            x->setProperty ("t", s.title); x->setProperty ("a", s.artist); x->setProperty ("d", (int) s.duration);
            out.add (juce::var (x));
            if (out.size() >= 30) break;
        }
    }
    if (fm)
        for (auto& s : freeMusicSearch (q, 20))
        {
            juce::String lic;
            { const juce::ScopedLock sl (searchLock); if (auto it = freeFound.find (s.path); it != freeFound.end()) lic = freemusic::sourceName (it->second.source) + " · " + it->second.license; }
            auto* x = new juce::DynamicObject();
            x->setProperty ("id", "L" + s.path.fromFirstOccurrenceOf ("libre:", false, false));
            x->setProperty ("t", s.title); x->setProperty ("a", s.artist); x->setProperty ("d", (int) s.duration); x->setProperty ("lic", lic);
            out.add (juce::var (x));
        }
    return out;
}

std::vector<RequestServer::Song> MainComponent::freeMusicSearch (const juce::String& q, int limit)
{
    // hilo del servidor: Jamendo (si hay clave) y ccMixter; Internet Archive si no salió nada
    std::vector<RequestServer::Song> out;
    const auto key = ctx.props.getUserSettings()->getValue ("jamendoKey");
    std::vector<freemusic::Item> items;
    juce::String err;
    if (key.isNotEmpty()) for (auto& it : freemusic::search (freemusic::Source::Jamendo, q, key, err)) items.push_back (it);
    for (auto& it : freemusic::search (freemusic::Source::CcMixter, q, key, err)) items.push_back (it);
    if (items.empty()) for (auto& it : freemusic::search (freemusic::Source::Archive, q, key, err)) items.push_back (it);
    const bool commercialOnly = ctx.props.getUserSettings()->getBoolValue ("freeCommercial", true);
    const juce::ScopedLock sl (searchLock);
    for (auto& it : items)
    {
        if (commercialOnly && ! it.commercialOk()) continue;
        const auto id = "libre:" + juce::String::toHexString (it.downloadUrl.hashCode64());
        freeFound[id] = it;
        out.push_back ({ id, it.title, it.artist, it.duration });
        if ((int) out.size() >= limit) break;
    }
    return out;
}

void MainComponent::enqueue (const juce::String& path, int at, const juce::String& why)
{
    if (path.startsWith ("texto:"))
    {
        // petición por nombre: se busca en la biblioteca; si no está, el DJ la pone desde donde la tenga
        const auto words = juce::StringArray::fromTokens (path.fromFirstOccurrenceOf ("texto:", false, false), " ", "");
        for (const auto& e : ctx.library.allEntries())
        {
            const auto hay = (e.title + " " + e.artist).toLowerCase();
            bool all = ! words.isEmpty(); for (auto& w : words) if (! hay.contains (w)) { all = false; break; }
            if (all) { enqueue (e.path, at, why); return; }
        }
        notify (T ("Petición por nombre: «") + path.fromFirstOccurrenceOf ("texto:", false, false) + T ("». No está en tu música: ponla desde música libre o desde la aplicación donde la tengas (EQUIPO ▾ › Sonido de otra aplicación)."));
        return;
    }
    if (! path.startsWith ("libre:"))
    {
        amQueue->add ({ path }, at);
        notify (why + T (": «") + juce::File (path).getFileNameWithoutExtension() + T ("»"));
        return;
    }
    freemusic::Item it;
    {
        const juce::ScopedLock sl (searchLock);
        auto f = freeFound.find (path);
        if (f == freeFound.end()) { notify (T ("Esa canción de música libre ya no está disponible: búscala de nuevo")); return; }
        it = f->second;
    }
    notify (T ("Descargando «") + it.title + T ("» (") + freemusic::sourceName (it.source) + T (", ") + it.license + T (")…"));
    juce::Component::SafePointer<MainComponent> safe (this);
    const int task = ctx.tasks.begin (T ("Descargar «") + it.title + T ("» (") + freemusic::sourceName (it.source) + ")");
    auto* tasks = &ctx.tasks;
    launchBackground ([safe, it, at, why, task, tasks]
    {
        juce::File f; juce::String err;
        const bool ok = freemusic::download (it, f, err);
        tasks->end (task, ok ? T ("Lista") : err, ! ok);
        juce::MessageManager::callAsync ([safe, ok, f, err, at, why, title = it.title]
        {
            if (safe == nullptr) return;
            if (! ok) { safe->notify (T ("No se pudo descargar «") + title + T ("»: ") + err); return; }
            safe->ctx.library.analyzeSoon ({ f }, [] (LibEntry) {});
            safe->amQueue->add ({ f.getFullPathName() }, at);
            safe->ctx.notifyDone (why + T (": «") + title + T ("» (música libre, descargada)"));
        });
    }, 8);
}

juce::String MainComponent::remoteQueueKey (const juce::String& path)
{
    return juce::String::toHexString (path.hashCode64());
}

int MainComponent::remoteQueueRow (int hint, const juce::String& key) const
{
    // la posición que vio el celular; si la cola cambió entre medias, se busca la misma canción entre las pendientes
    const auto& items = amQueue->items;
    auto matches = [&] (int i) { return i >= 0 && i < (int) items.size() && remoteQueueKey (items[(size_t) i].e.path) == key; };
    if (matches (hint)) return hint;
    int best = -1;
    for (int i = 0; i < (int) items.size(); ++i)
        if (matches (i) && ! items[(size_t) i].played && (best < 0 || std::abs (i - hint) < std::abs (best - hint))) best = i;
    return best;
}

void MainComponent::remoteQueueCommand (const juce::String& arg)
{
    // «acción:posición:huella[:destino:huella destino]» (destino «fin» = al final de la cola)
    const auto parts = juce::StringArray::fromTokens (arg, ":", "");
    if (parts.size() < 3) return;
    const auto action = parts[0];
    const int row = remoteQueueRow (parts[1].getIntValue(), parts[2]);
    auto& q = *amQueue;
    if (row < 0) { notify (T ("Control remoto: la cola cambió mientras tanto; vuelve a intentarlo")); return; }
    const auto title = q.items[(size_t) row].e.title;
    if (action == "sonar")
    {
        if (row == q.current) return;
        amLog ("celular: que suene ya " + juce::File (q.items[(size_t) row].e.path).getFileName());
        if (amPanel != nullptr && amPanel->onPlayNow) amPanel->onPlayNow (row);   // lo mismo que el doble clic en la cola
        return;
    }
    if (row == q.current) { notify (T ("Control remoto: la que está sonando no se mueve ni se quita")); return; }
    if (action == "siguiente")
    {
        q.items[(size_t) row].played = q.items[(size_t) row].finished = false;
        const int next = q.nextIndex();
        if (next >= 0 && next != row) q.move (row, next);
        else q.changed();
        notify (T ("Desde el celular: «") + title + T ("» sonará a continuación"));
    }
    else if (action == "mover" && parts.size() >= 4)
    {
        int to = (int) q.items.size();
        if (parts[3] != "fin")
        {
            to = remoteQueueRow (parts[3].getIntValue(), parts[4]);
            if (to < 0) { notify (T ("Control remoto: la cola cambió mientras tanto; vuelve a intentarlo")); return; }
        }
        if (to != row && to != row + 1) q.move (row, to);   // «delante de» esa canción (o al final)
    }
    else if (action == "quitar")
    {
        q.remove ({ row });
        notify (T ("Desde el celular: «") + title + T ("» quitada de la cola del automix"));
    }
}

void MainComponent::runRemoteCommand (const juce::String& c, const juce::String& a)
{
    auto& g = ctx.engine.global();
    if (c == "play") mediaPlayPause (0, "el celular");
    else if (c == "siguiente") { if (am.on) automixSkip(); else notify (T ("Control remoto: activa el automix para pasar de canción")); }
    else if (c == "volumen") g.master.store (juce::jlimit (0.0f, 1.5f, a.getFloatValue() / 100.0f));
    else if (c == "crossfader") g.crossfader.store (juce::jlimit (0.0f, 1.0f, a.getFloatValue() / 100.0f));
    else if (c == "mic") announcer->setMic (a == "1");
    else if (c == "jingle") announcer->playJingleIndex (a.getIntValue());
    else if (c == "pad") ctx.engine.send (CmdType::SamplerTrigger, 0, juce::jlimit (0, kNumSamplerSlots - 1, a.getIntValue()));
    else if (c == "automix") { if ((a == "1") != am.on) setAutomix (a == "1"); }
    else if (c == "grabar") { if ((a == "1") != ctx.engine.isRecording()) toggleRecording(); }
    else if (c == "agregar")
    {
        const auto mode = a.upToFirstOccurrenceOf (":", false, false), id = a.fromFirstOccurrenceOf (":", false, false);
        juce::String path;
        if (id.startsWith ("L")) path = "libre:" + id.substring (1);
        else
        {
            const juce::ScopedLock sl (searchLock);
            for (auto& s : searchSongs) if ("S" + juce::String::toHexString (s.path.hashCode64()) == id) { path = s.path; break; }
        }
        if (path.isNotEmpty()) enqueue (path, mode == "siguiente" ? amQueue->nextIndex() : -1, T ("Desde el celular"));
    }
    else if (c == "cola") remoteQueueCommand (a);
    else if (c == "energia")
    {
        voice::Command vc; vc.kind = a.getIntValue() > 0 ? voice::Command::MoreEnergy : (a.getIntValue() < 0 ? voice::Command::LessEnergy : voice::Command::KeepEnergy);
        runVoiceCommand (vc);
    }
    pushRemoteState();
}

void MainComponent::mediaPlayPause (int want, const char* source)
{
    // tecla ⏯ / «pausa»: para TODO lo que suena y lo recuerda; al volver, suena lo mismo
    auto& e = ctx.engine;
    bool any = false;
    for (int d = 0; d < kNumDecks; ++d) any = any || e.state (d).playing.load();
    if (any && want <= 0)
    {
        // la pausa se respeta: el automix no arranca otra canción por su cuenta (antes, a los 2 s cargaba la
        // siguiente encima de la que estaba entrando: un corte brusco y otra canción)
        holdAutomix (source);
        if (am.fadingIn >= 0) finishFade();
        mediaPaused.clear();
        for (int d = 0; d < kNumDecks; ++d)
            if (e.state (d).playing.load()) { mediaPaused.add (d); e.send (CmdType::Pause, d); }
        return;
    }
    if (! any && want >= 0)
    {
        if (am.held) { am.held = false; amLog (juce::String ("sigue (pedido por ") + source + ")"); }
        if (! mediaPaused.isEmpty()) { for (int d : mediaPaused) e.send (CmdType::Play, d); mediaPaused.clear(); return; }
        automixPlayPause ("");
    }
}

void MainComponent::loadRadio (int deck, const radio::Station& s)
{
    if (deck < 0 || deck >= kNumDecks) return;
    if (deck >= 2 && ! ctx.fourDecks) setFourDecks (true);
    if (ctx.engine.state (deck).playing.load())
    {
        notify (T ("El plato ") + deckLetter (deck) + T (" está sonando: páusalo antes de poner la radio"));
        return;
    }
    auto rx = std::make_unique<radio::Receiver> (s, ctx.engine.getSampleRate());
    TrackData::Ptr t = new TrackData();
    t->title = s.name;
    t->artist = s.country.isNotEmpty() ? T ("Radio · ") + s.country : T ("Radio por Internet");
    t->sampleRate = ctx.engine.getSampleRate();
    t->numSamples = 0;
    t->live = rx->stream;
    auto& p = ctx.engine.params (deck);
    for (auto& st : p.stem) st.store (1.0f);
    p.keyShift.store (0.0f); p.pitch.store (0.0f);
    ctx.engine.loadTrack (deck, t);
    ctx.mixIn[(size_t) deck] = ctx.mixOut[(size_t) deck] = -1.0;
    videoMixer->setDeck (deck, nullptr, nullptr);
    decks[(size_t) deck]->setLoadingText ({});
    rx->start();
    radioRx[(size_t) deck] = std::move (rx);
    radioStatus[(size_t) deck].clear();
    ctx.showDeck (deck);
    // si no suena nada, la radio empieza a sonar sola (con el crossfader de su lado)
    if (audibleDeck() < 0)
    {
        const int a = p.xfAssign.load();
        if (a != 1) ctx.engine.global().crossfader.store (a == 0 ? 0.0f : 1.0f);
        ctx.engine.send (CmdType::Play, deck);
    }
    notify (T ("Conectando con «") + s.name + T ("» en el plato ") + deckLetter (deck) + T ("…"));
}

void MainComponent::radioTick()
{
    for (int d = 0; d < kNumDecks; ++d)
        if (auto& rx = radioRx[(size_t) d]; rx != nullptr)
        {
            const auto st = rx->status();
            if (st != radioStatus[(size_t) d])
            {
                radioStatus[(size_t) d] = st;
                notify (T ("Radio (plato ") + deckLetter (d) + T ("): ") + st);
            }
        }
}

void MainComponent::setVoiceEnabled (bool on)
{
    if (! on) { voiceListener->stop(); voiceState.status = T ("Apagado"); voiceState.error = false; return; }
    // pruebas: TORNADJ_VOICE_HELPER="programa args %PORT%" sustituye a Vosk
    if (const auto fake = juce::SystemStats::getEnvironmentVariable ("TORNADJ_VOICE_HELPER", {}); fake.isNotEmpty())
    {
        voiceListener->start (juce::StringArray::fromTokens (fake, " ", "\"\""));
        return;
    }
    if (! voice::installed()) { notify (T ("Primero instala el reconocedor de voz (AYUDA ▾ → Control por voz…)")); return; }
    if (announcer->enableMicInput && ! announcer->enableMicInput())
    {
        notify (T ("No se encontró una entrada de micrófono: elígela en Ajustes → Audio"));
        return;
    }
    voiceListener->start();
}

void MainComponent::runVoiceCommand (const voice::Command& c)
{
    using voice::Command;
    auto& e = ctx.engine;
    juce::String done = voice::describe (c);
    switch (c.kind)
    {
        case Command::Next:
        case Command::MixNow:
            if (am.on) automixSkip();
            else { done = T ("para pasar de canción, activa el automix («torna, activa el automix»)"); }
            break;
        case Command::Play:  mediaPlayPause (1, "una orden de voz"); break;
        case Command::Pause: mediaPlayPause (-1, "una orden de voz"); break;
        case Command::VolumeUp:   e.global().master.store (juce::jmin (1.5f, e.global().master.load() + 0.1f)); done << " (" << juce::String ((int) std::lround (e.global().master.load() * 100)) << " %)"; break;
        case Command::VolumeDown: e.global().master.store (juce::jmax (0.0f, e.global().master.load() - 0.1f)); done << " (" << juce::String ((int) std::lround (e.global().master.load() * 100)) << " %)"; break;
        case Command::AutomixOn:  if (! am.on) setAutomix (true); break;
        case Command::AutomixOff: if (am.on) setAutomix (false); break;
        case Command::RecordStart: if (! e.isRecording()) toggleRecording(); break;
        case Command::RecordStop:  if (e.isRecording()) toggleRecording(); break;
        case Command::MicOn:  announcer->setMic (true); break;
        case Command::MicOff: announcer->setMic (false); break;
        case Command::Jingle:
            if (! announcer->playJingleNamed (c.arg)) done = T ("no encontré el jingle «") + c.arg + T ("»");
            break;
        case Command::Sampler:
        {
            int slot = -1;
            for (int i = 0; i < kNumSamplerSlots && slot < 0; ++i)
                if (auto s = e.getSample (i); s != nullptr && voice::normalize (s->name) == c.arg) slot = i;
            if (slot >= 0) { Command cmd; juce::ignoreUnused (cmd); e.send (CmdType::SamplerTrigger, 0, slot); }
            else done = T ("no hay un sonido «") + c.arg + T ("» en el sampler");
            break;
        }
        case Command::WhatsPlaying:
        {
            const int d = audibleDeck();
            auto t = d >= 0 ? e.getTrack (d) : nullptr;
            done = t != nullptr ? T ("suena «") + t->title + T ("»") + (t->artist.isNotEmpty() ? T (" de ") + t->artist : juce::String()) : T ("no suena nada");
            break;
        }
        case Command::MoreEnergy: case Command::LessEnergy: case Command::KeepEnergy:
        {
            const int d = audibleDeck();
            auto t = d >= 0 ? e.getTrack (d) : nullptr;
            LibEntry from;
            if (t == nullptr || ! ctx.library.lookup (t->file, from)) { done = T ("no sé qué suena ahora para elegir la siguiente"); break; }
            juce::StringArray exclude;
            for (auto& it : amQueue->items) exclude.add (it.e.path);
            const auto pick = EnergyWindow::suggest (ctx.library, from, c.kind == Command::MoreEnergy ? 1 : (c.kind == Command::LessEnergy ? -1 : 0), exclude);
            if (pick.path.isEmpty()) { done = T ("no encontré una canción adecuada"); break; }
            amQueue->add ({ pick.path }, amQueue->nextIndex());
            done << T (": la siguiente será «") << (pick.title.isNotEmpty() ? pick.title : juce::File (pick.path).getFileNameWithoutExtension()) << T ("»");
            break;
        }
        case Command::PlaySong:
        {
            // busca en la biblioteca: todas las palabras en título + artista (sin tildes)
            const auto words = juce::StringArray::fromTokens (voice::normalize (c.arg), " ", "");
            LibEntry best; int bestScore = 0;
            for (const auto& en : ctx.library.allEntries())
            {
                const auto hay = voice::normalize (en.title + " " + en.artist + " " + juce::File (en.path).getFileNameWithoutExtension());
                int score = 0;
                for (auto& w : words) if (w.length() > 1 && (" " + hay + " ").contains (" " + w)) ++score;
                if (voice::normalize (en.title) == voice::normalize (c.arg)) score += 5;
                if (score > bestScore) { bestScore = score; best = en; }
            }
            if (bestScore < juce::jmax (1, words.size() / 2 + (words.size() > 2 ? 1 : 0))) { done = T ("no encontré «") + c.arg + T ("» en tu biblioteca"); break; }
            const auto name = best.title.isNotEmpty() ? best.title : juce::File (best.path).getFileNameWithoutExtension();
            if (am.on) { amQueue->add ({ best.path }, amQueue->nextIndex()); done = T ("«") + name + T ("» va a sonar a continuación"); }
            else if (audibleDeck() < 0) { loadFile (0, juce::File (best.path)); pendingAutoPlay[0] = best.path; ctx.engine.global().crossfader.store (0.0f); done = T ("poniendo «") + name + T ("»"); }
            else
            {
                int d = -1;
                for (int cand : { 1 - audibleDeck(), ctx.layer[0], ctx.layer[1], 0, 1, 2, 3 })
                    if (d < 0 && cand >= 0 && cand < (ctx.fourDecks ? kNumDecks : 2) && ! ctx.engine.state (cand).playing.load()) d = cand;
                if (d < 0) { done = T ("todos los platos están sonando: activa el automix o pausa uno"); break; }
                loadFile (d, juce::File (best.path));
                done = T ("«") + name + T ("» cargada en el plato ") + deckLetter (d);
            }
            break;
        }
        case Command::Help:
            ctx.openVoice();
            break;
        default: return;
    }
    voiceState.lastAction = T ("✔ ") + done;
    notify (T ("🎙 ") + done);
}

MainComponent::~MainComponent()
{
    if (keysOn != nullptr) { keysOn->removeKeyListener (&globalKeys); keysOn = nullptr; }
    Library::markProvider() = nullptr;
    ctx.cd = nullptr;
    cdPlayer.reset();   // para de mirar la unidad y borra las pistas leídas
    const bool tlog = juce::SystemStats::getEnvironmentVariable ("TORNADJ_SHUTDOWN_LOG", {}).isNotEmpty();
    double tl = juce::Time::getMillisecondCounterHiRes();
    auto mark = [&] (const char* what) { const double now = juce::Time::getMillisecondCounterHiRes(); if (tlog && now - tl > 20) std::cout << "cierre: " << what << " " << (int) (now - tl) << " ms" << std::endl; tl = now; };
    // cierre normal: no hay nada que retomar (antes se espera a que termine la última escritura de la sesión)
    for (int i = 0; i < 200 && sessionWriting().load(); ++i) juce::Thread::sleep (10);
    Library::dataDirectory().getChildFile ("sesion-abierta").deleteFile();
    mark ("Library::dataDirectory().getChildFile (");
    ctx.midi.onActivity = nullptr;
    mark ("ctx.midi.onActivity = nullptr;");
    batchCancel.store (true);
    mark ("batchCancel.store (true);");
    stopTimer();
    mark ("stopTimer();");
    if (voiceListener != nullptr) voiceListener->stop();
    mark ("if (voiceListener != nullptr) voiceListe");
    closeSettingsWindow();
    mark ("closeSettingsWindow();");
    requestServer.extra = nullptr;
    mark ("requestServer.extra = nullptr;");
    if (hid != nullptr) hid->close();
    mark ("if (hid != nullptr) hid->close();");
    ctx.hid = nullptr;
    mark ("ctx.hid = nullptr;");
    lightsSender.stop();
    mark ("lightsSender.stop();");
    clockSender.stopAll();
    mark ("clockSender.stopAll();");
    lightsSender.music = nullptr;
    mark ("lightsSender.music = nullptr;");
    clockSender.source = nullptr;
    mark ("clockSender.source = nullptr;");
    freeMusic.reset();
    mark ("freeMusic.reset();");
    remoteWindow.reset(); lightsWindow.reset(); syncWindow.reset(); schoolWindow.reset(); mixEditor.reset();
    mark ("remoteWindow.reset(); lightsWindow.reset");
    sessionLog.end();
    mark ("sessionLog.end();");
    voiceWindow.reset();
    mark ("voiceWindow.reset();");
    controllerWindow.reset();
    mark ("controllerWindow.reset();");
    vinylWindow.reset();
    mark ("vinylWindow.reset();");
    assistantWindow.reset();
    mark ("assistantWindow.reset();");
    aiWindow.reset();
    mark ("aiWindow.reset();");
    AnnouncerPanel::naturalVoice() = nullptr;
    mark ("AnnouncerPanel::naturalVoice() = nullptr");
    mpris.reset();
    mark ("mpris.reset();");
    radioWindow.reset();
    mark ("radioWindow.reset();");
    importWindow.reset();
    mark ("importWindow.reset();");
    pluginWindow.reset();
    mark ("pluginWindow.reset();");
    plugins.reset();
    mark ("plugins.reset();");
    for (auto& rx : radioRx) rx.reset();
    mark ("for (auto& rx : radioRx) rx.reset();");
    requestServer.stop();
    mark ("requestServer.stop();");
    requestsWindow.reset();
    mark ("requestsWindow.reset();");
    energyWindow.reset();
    mark ("energyWindow.reset();");
    karaokeWindow.reset();
    mark ("karaokeWindow.reset();");
    mini.reset();
    mark ("mini.reset();");
    if (broadcaster != nullptr) broadcaster->stop();
    mark ("if (broadcaster != nullptr) broadcaster-");
    stemWorker.reset();
    mark ("stemWorker.reset();");
    videoPanel.reset();
    mark ("videoPanel.reset();");
    videoMixer.reset();
    mark ("videoMixer.reset();");
    persistCues();
    mark ("persistCues();");
    ctx.engine.stopRecording();
    mark ("ctx.engine.stopRecording();");
}

void MainComponent::paint (juce::Graphics& g)
{
    g.fillAll (colours::bg);
    // los bordes que se arrastran: una rayita al pasar el ratón
    if (splitDrag != 0 || (isMouseOver (false) && (sideSplit.contains (getMouseXYRelative()) || wavesSplit.contains (getMouseXYRelative()))))
    {
        g.setColour (colours::loop.withAlpha (0.6f));
        const bool side = splitDrag == 1 || (splitDrag == 0 && sideSplit.contains (getMouseXYRelative()));
        if (side) g.fillRect (sideSplit.withSizeKeepingCentre (3, sideSplit.getHeight()));
        else g.fillRect (wavesSplit.withSizeKeepingCentre (wavesSplit.getWidth(), 3));
    }
}

void MainComponent::mouseMove (const juce::MouseEvent& e)
{
    if (! (skin != SkinStage && skin != SkinCustom)) { setMouseCursor (juce::MouseCursor::NormalCursor); return; }
    const bool side = sideSplit.contains (e.getPosition()), wav = wavesSplit.contains (e.getPosition());
    setMouseCursor (side ? juce::MouseCursor::LeftRightResizeCursor : wav ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::NormalCursor);
    repaint (sideSplit.getUnion (wavesSplit));
}

void MainComponent::mouseExit (const juce::MouseEvent&) { if (splitDrag == 0) repaint (sideSplit.getUnion (wavesSplit)); }

void MainComponent::mouseDown (const juce::MouseEvent& e)
{
    splitDrag = 0;
    if (! (skin != SkinStage && skin != SkinCustom)) return;
    if (sideSplit.contains (e.getPosition())) { splitDrag = 1; splitStart = sideArea.getWidth(); }
    else if (wavesSplit.contains (e.getPosition())) { splitDrag = 2; splitStart = waves.getHeight(); }
}

void MainComponent::mouseDrag (const juce::MouseEvent& e)
{
    if (splitDrag == 1) { sideWidthPx = juce::jmax (240, splitStart - e.getDistanceFromDragStartX()); resized(); repaint(); }
    else if (splitDrag == 2) { wavesHeightPx = juce::jmax (48, splitStart + e.getDistanceFromDragStartY()); resized(); repaint(); }
}

void MainComponent::mouseUp (const juce::MouseEvent&)
{
    if (splitDrag == 0) return;
    auto* s = ctx.props.getUserSettings();
    if (splitDrag == 1) s->setValue ("sideW", sideArea.getWidth());   // lo que de verdad quedó (con los límites)
    else s->setValue ("wavesH", waves.getHeight());
    splitDrag = 0;
    repaint();
}

void MainComponent::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (! (skin != SkinStage && skin != SkinCustom)) return;
    auto* s = ctx.props.getUserSettings();
    if (sideSplit.contains (e.getPosition())) { sideWidthPx = 0; s->removeValue ("sideW"); resized(); notify (T ("Panel derecho: ancho de fábrica")); }
    else if (wavesSplit.contains (e.getPosition())) { wavesHeightPx = 0; s->removeValue ("wavesH"); resized(); notify (T ("Ondas: alto de fábrica")); }
}

void MainComponent::setLibraryOnly (bool on)
{
    libraryOnly = on;
    ctx.props.getUserSettings()->setValue ("libOnly", on);
    if (on && (skin == SkinStage || skin == SkinCustom)) setSkin (SkinClassic);
    resized(); repaint();
    notify (on ? T ("Solo la biblioteca: los platos siguen sonando (arriba ves las ondas). Para volver: Ctrl+Mayús+B o VISTA ▾")
               : T ("Platos y mezclador de nuevo a la vista"));
}

void MainComponent::resetPanelSizes()
{
    auto* s = ctx.props.getUserSettings();
    sideWidthPx = wavesHeightPx = 0;
    s->removeValue ("sideW"); s->removeValue ("wavesH");
    resized(); repaint();
    notify (T ("Tamaños de los paneles: los de fábrica"));
}

void MainComponent::resized()
{
    if (lockOverlay != nullptr) { lockOverlay->setBounds (getLocalBounds()); lockOverlay->toFront (false); }
    if (header == nullptr || toast == nullptr || help == nullptr) return;   // aún construyéndose
    auto r = getLocalBounds();
    header->setBounds (r.removeFromTop (40));
    if (palette != nullptr) palette->setBounds (getLocalBounds());
    if (skin == SkinStage && stage != nullptr)
    {
        stage->setBounds (r);
        toast->setBounds (getLocalBounds().withSizeKeepingCentre (juce::jmin (760, getWidth() - 40), 64).withY (getHeight() - 96));
        help->setBounds (getLocalBounds());
        return;
    }
    if (skin == SkinCustom)
    {
        if (layoutEditor != nullptr)
        {
            layoutEditor->setBounds (getLocalBounds());
            r = getLocalBounds().withTrimmedTop (84);   // la barra del editor tapa la cabecera y un poco más
            layoutEditor->setWorkArea (r);
        }
        layoutCustom (r);
        toast->setBounds (getLocalBounds().withSizeKeepingCentre (juce::jmin (760, getWidth() - 40), 64).withY (getHeight() - 96));
        help->setBounds (getLocalBounds());
        return;
    }
    waves.setTransform ({});
    // todo cabe en la pantalla: las proporciones se adaptan a la altura disponible (de 680 a 1440 px)
    // en la vista Pro (y la táctil) las ondas son mucho más grandes: es lo que más ayuda al mezclar a mano
    const bool bigWaves = skin == SkinPro || skin == SkinTouch;
    int wavesH = bigWaves ? juce::jlimit (120, 260, getHeight() / 5) : juce::jlimit (64, 150, getHeight() / 8);
    if (wavesHeightPx > 0) wavesH = juce::jlimit (48, juce::jmax (48, getHeight() / 3), wavesHeightPx);   // el usuario arrastró el borde
    if (libraryOnly) wavesH = juce::jmin (wavesH, 90);
    waves.setBounds (r.removeFromTop (wavesH));
    wavesSplit = { 0, waves.getBottom(), getWidth(), 7 };
    const bool fourAll = ctx.fourDecks && ctx.fourVisible;
    if (libraryOnly)
    {
        // solo la biblioteca: los platos siguen sonando; arriba quedan las ondas para ver por dónde van
        for (int d = 0; d < kNumDecks; ++d) decks[(size_t) d]->setVisible (false);
        for (int s2 = 0; s2 < 2; ++s2) layerTabs[(size_t) s2]->setVisible (false);
        mixer.setVisible (false);
        r.removeFromTop (6);
    }
    else
    {
    mixer.setVisible (true);
    auto mid = r.removeFromTop (fourAll ? juce::jlimit (400, 520, (int) (getHeight() * 0.48))
                                        : juce::jlimit (318, 370, (int) (getHeight() * 0.40))).reduced (8, 6);
    const int mixW = fourAll ? juce::jlimit (300, 360, getWidth() / 5) : juce::jlimit (250, 300, getWidth() / 5);
    const int deckW = (mid.getWidth() - mixW - 16) / 2;
    if (fourAll)
    {
        // los cuatro a la vista, como en Mixxx o VirtualDJ: C debajo de A y D debajo de B, compactos
        for (int s2 = 0; s2 < 2; ++s2) layerTabs[(size_t) s2]->setVisible (false);
        for (int d = 0; d < kNumDecks; ++d) decks[(size_t) d]->setVisible (true);
        auto left = mid.removeFromLeft (deckW), right = mid.removeFromRight (deckW);
        mid.removeFromLeft (8); mid.removeFromRight (8);
        const int hh = (left.getHeight() - 6) / 2;
        decks[0]->setBounds (left.removeFromTop (hh)); left.removeFromTop (6); decks[2]->setBounds (left);
        decks[1]->setBounds (right.removeFromTop (hh)); right.removeFromTop (6); decks[3]->setBounds (right);
        mixer.setBounds (mid);
        mixer.resized();
    }
    else
    {
    if (ctx.fourDecks)
    {
        // pestañas de los «pisos»: a la izquierda A/C, a la derecha B/D
        mid.setHeight (mid.getHeight() + 30);
        r.removeFromTop (30);
        auto strip = mid.removeFromTop (26);
        layerTabs[0]->setBounds (strip.removeFromLeft (deckW));
        layerTabs[1]->setBounds (strip.removeFromRight (deckW));
        mid.removeFromTop (4);
    }
    for (int s = 0; s < 2; ++s) layerTabs[(size_t) s]->setVisible (ctx.fourDecks);
    for (int d = 0; d < kNumDecks; ++d) decks[(size_t) d]->setVisible (ctx.isVisibleDeck (d) && (ctx.fourDecks || d < 2));
    decks[(size_t) ctx.layer[0]]->setBounds (mid.removeFromLeft (deckW));
    mid.removeFromLeft (8);
    decks[(size_t) ctx.layer[1]]->setBounds (mid.removeFromRight (deckW));
    mid.removeFromRight (8);
    mixer.setBounds (mid);
    mixer.resized();
    }
    }
    {
        auto lib = r.reduced (8, 0).withTrimmedBottom (8);
        int sideW = bigVideo ? (int) (lib.getWidth() * 0.62) : juce::jlimit (300, 440, getWidth() / 4);
        if (sideWidthPx > 0 && ! bigVideo) sideW = juce::jlimit (240, juce::jmax (240, lib.getWidth() - 420), sideWidthPx);
        sideArea = lib.removeFromRight (sideW);
        lib.removeFromRight (8);
        library.setBounds (lib);
        sideSplit = { lib.getRight(), lib.getY(), 8, lib.getHeight() };
        auto s = sideArea;
        if (skin != SkinKaraoke || sideTab == 2) { layoutSide (s, false); toast->setBounds (getLocalBounds().withSizeKeepingCentre (juce::jmin (760, getWidth() - 40), 64).withY (getHeight() - 96)); help->setBounds (getLocalBounds()); return; }
        auto tabs = s.removeFromTop (28);
        const int tw = tabs.getWidth() / 4;
        for (int i = 0; i < 4; ++i) { sideTabs[(size_t) i].setVisible (true); sideTabs[(size_t) i].setBounds (i == 3 ? tabs : tabs.removeFromLeft (tw).withTrimmedRight (4)); }
        s.removeFromTop (4);
        if (skin == SkinKaraoke && sideTab != 2)
        {
            // Karaoke + otra pestaña: el vídeo sigue a la izquierda y la pestaña elegida a su derecha
            videoPanel->setBounds (s.removeFromLeft (s.getWidth() * 55 / 100));
            s.removeFromLeft (8);
            amPanel->setBounds (s); eventPanel->setBounds (s);
            sampler.setBounds (s.withHeight (juce::jmin (s.getHeight() / 2, 210)));
            announcer->setBounds (s.withTrimmedTop (sampler.getHeight() + 8));
            toast->setBounds (getLocalBounds().withSizeKeepingCentre (juce::jmin (760, getWidth() - 40), 64).withY (getHeight() - 96));
            help->setBounds (getLocalBounds());
            return;
        }
        amPanel->setBounds (s);
        eventPanel->setBounds (s);
        videoPanel->setBounds (s);
        sampler.setBounds (s.withHeight (juce::jmin (s.getHeight() / 2, 210)));
        announcer->setBounds (s.withTrimmedTop (sampler.getHeight() + 8));
    }
    toast->setBounds (getLocalBounds().withSizeKeepingCentre (juce::jmin (760, getWidth() - 40), 64).withY (getHeight() - 96));
    help->setBounds (getLocalBounds());
}

void MainComponent::themeCheck (bool)
{
    // TornaDJ usa solo el tema oscuro (el claro se quitó en la 5.0.1); si un perfil antiguo pedía el claro, se ignora
    if (colours::light) theme::apply (false);
}

void MainComponent::listenTick()
{
    for (int d = 0; d < kNumDecks; ++d)
    {
        auto& L = listening[(size_t) d];
        if (! L.started) continue;
        const bool over = juce::Time::getMillisecondCounter() > L.until;
        if (over || ! ctx.engine.state (d).playing.load())
        {
            if (over) ctx.engine.send (CmdType::Pause, d);
            auto& p = ctx.engine.params (d);
            p.volume.store (L.savedVolume); p.pfl.store (L.savedPfl);
            L = {};
        }
    }
}

void MainComponent::timerCallback()
{
    ++frame;
    listenTick();
    themeCheck (false);
   #if JUCE_WINDOWS
    // también para las ventanas que se abren después: en cuanto aparece una (no cada 2 s, que se notaba)
    static int lastPeers = -1;
    if (frame == 1 || juce::ComponentPeer::getNumPeers() != lastPeers)
    {
        lastPeers = juce::ComponentPeer::getNumPeers();
        applyRenderer (false);
    }
    if (frame % 6 == 0) if (auto* top = getTopLevelComponent()) { setupOpenToolWindows (*top); keepToolWindowsAbove (*top); }
    if (frame % 30 == 3)   // la ruedita no mueve controles (ni en las ventanas que se abren después)
        for (int i = 0; i < juce::Desktop::getInstance().getNumComponents(); ++i)
            if (auto* c = juce::Desktop::getInstance().getComponent (i)) applyWheelSetting (*c);
    if (const auto nowMs = juce::Time::getMillisecondCounter(); nowMs - profileLastCheck > 1500) { profileLastCheck = nowMs; checkProfileChanges(); }
   #if JUCE_WINDOWS
    // la tarjeta gráfica (Direct2D) trabó la ventana 3 veces: en «automático», pasar a dibujar con el procesador
    if (frame % 120 == 0 && watchdog != nullptr && watchdog->gpuStallsSeen() >= 3)
    {
        auto* s = ctx.props.getUserSettings();
        if (s->getIntValue ("winRenderer", 0) == 0 && ! s->getBoolValue ("winRendererAutoSoftware", false))
        {
            s->setValue ("winRendererAutoSoftware", true);
            s->saveIfNeeded();
            applyRenderer (false);
            watchdog->note (T ("La tarjeta gráfica trabó la ventana 3 veces: TornaDJ pasa a dibujar con el procesador (automático)"));
            notify (T ("La tarjeta gráfica trababa la ventana: ahora se dibuja con el procesador. Puedes cambiarlo en Ajustes › Pantalla."));
        }
    }
   #endif
   #endif
    if (watchdog != nullptr)
    {
        watchdog->beat();
        if (frame % 30 == 0)
        {
            const int d = audibleDeck();
            auto t = d >= 0 ? ctx.engine.getTrack (d) : nullptr;
            // y lo que TornaDJ hacía por detrás en ese momento (para saber si un retraso del audio vino de aquí)
            juce::StringArray busy;
            if (stems::deckDemucsBusy().load() > 0) busy.add (T ("Demucs para un plato"));
            if (videoMixer != nullptr && videoMixer->enabled.load()) busy.add (videoMixer->previewOnly.load() ? T ("vídeo en la vista previa") : T ("vídeo en la salida"));
            if (jingleWindow != nullptr) busy.add (T ("estudio de jingles abierto"));
            watchdog->setNowPlaying ((t != nullptr ? t->file.getFileName() + " " + juce::String (ctx.engine.state (d).position.load(), 0) + " s" : juce::String())
                                     + (busy.isEmpty() ? juce::String() : T (" · haciendo: ") + busy.joinIntoString (", ")));
        }
    }
    for (int d = 0; d < kNumDecks; ++d)
        ctx.displayPos[(size_t) d] = ctx.smoothers[(size_t) d].update (ctx.engine.state (d));
    header->refresh (frame);
    {
        // las ondas solo se redibujan si algo se mueve (con todo parado no gastan CPU)
        bool moved = frame % 20 == 0;
        for (int d = 0; d < kNumDecks; ++d)
            if (std::abs (ctx.displayPos[(size_t) d] - lastWavePos[(size_t) d]) > 1.0e-4 || ctx.engine.state (d).playing.load()) { moved = true; lastWavePos[(size_t) d] = ctx.displayPos[(size_t) d]; }
        if (moved && waves.isVisible()) waves.repaint();
    }
    for (auto& d : decks) if (d->isVisible()) d->refresh();
    if (ctx.fourDecks && frame % 4 == 0) for (auto& t : layerTabs) t->refresh();
    mixer.refresh();
    toast->tick();
    if (frame % 3 == 0)
    {
        if (sampler.isVisible()) sampler.refresh();
        if (videoPanel->isVisible()) videoPanel->refresh();
        // el mezclador de vídeo solo trabaja cuando alguien lo mira (ahorra CPU)
        // (también mientras se emite el vídeo, aunque el panel esté oculto)
        const bool full = videoPanel->outputVisible() || (ctx.engine.isRecording() && videoPanel->recordVideo()) || videoPanel->streamingVideo()
                          || bigVideo || skin == SkinKaraoke || videoDockedCustom();   // vídeo grande dentro de la ventana: fluido
        videoMixer->enabled.store (videoPanel->isVisible() || full);
        videoMixer->previewOnly.store (! full);
        video::lightDecode().store (video::lowPower().load() || (! full && ! ctx.props.getUserSettings()->getBoolValue ("vFullDecode", false)));
        // si componer cada imagen tarda más de lo que dura (33 ms a 30 por segundo) se propone el modo para PC viejos, una vez
        if (full && ! video::lowPower().load() && ! lowPowerSuggested && (videoMixer->avgComposeMs.load() > 30.0f || juce::SystemStats::getNumCpus() <= 2))
        {
            lowPowerSuggested = true;
            notifyImportant (T ("El vídeo puede costarle a este equipo (") + juce::String (videoMixer->avgComposeMs.load(), 0)
                             + T (" ms por imagen, ") + juce::String (juce::SystemStats::getNumCpus()) + T (" núcleos).Si el audio da saltos, enciende VÍDEO › ⋯ › «Modo para PC con poca potencia»."));
        }
    }
    if (frame % 6 == 0)
    {
        const int ad = audibleDeck();
        amPanel->nowLeft = ad >= 0 ? (ctx.engine.state (ad).duration.load() - ctx.engine.state (ad).position.load()) / juce::jmax (0.05, ctx.engine.state (ad).tempo.load()) : 0.0;
        amPanel->refresh (am.on, am.on ? am.status : juce::String());
        queueWarningTick();
    }
    if (frame % 30 == 0) { radioTick(); if (plugins != nullptr) plugins->checkSampleRate(); pushRemoteState(); }
    if (frame % 30 == 0)
        if (auto* dev = ctx.devices.getCurrentAudioDevice())
        {
            // latencia de salida para que la letra del karaoke vaya con lo que se oye
            const double sr = juce::jmax (1.0, dev->getCurrentSampleRate());
            videoMixer->audioLatency.store ((float) ((dev->getCurrentBufferSizeSamples() + juce::jmax (0, dev->getOutputLatencyInSamples())) / sr));
        }
    if (frame % 10 == 0) updateLiveInfo();
    if (frame % 6 == 0 && sessionLog.isOpen()) logSession();

    if (frame % 30 == 0)
    {
        // aparece el panel de vídeo cuando una canción cargada trae vídeo (como en los programas de DJ de vídeo)
        // por plato (antes un solo «último vídeo»: con vídeo en los dos platos abría VÍDEO cada segundo),
        // nunca durante el automix, y según el ajuste (siempre / solo la primera vez / nunca)
        const int mode = ctx.props.getUserSettings()->getIntValue ("videoTabAuto", 1);   // 0 nunca · 1 primera vez · 2 siempre
        for (int d = 0; d < kNumDecks; ++d)
            if (auto clip = videoMixer->getClip (d); clip != nullptr && clip->hasVideo.load() && clip.get() != lastVideoClips[(size_t) d])
            {
                lastVideoClips[(size_t) d] = clip.get();
                const bool allowed = mode == 2 || (mode == 1 && ! videoTabShownThisSession);
                if (! am.on && allowed && sideTab != 2 && ! videoDockedCustom() && skin != SkinKaraoke)
                {
                    videoTabShownThisSession = true;
                    setSideTab (2, false);
                    notify (T ("Esta canción trae vídeo: se abrió el panel VÍDEO (Ajustes › Vídeo y karaoke para cambiarlo)"));
                }
            }
    }
    // karaoke: la voz callada en los platos que ya tienen stems (antes solo si se veía la pestaña VÍDEO)
    if (ctx.karaoke)
        for (int d = 0; d < kNumDecks; ++d)
            if (auto t = ctx.engine.getTrack (d); t != nullptr && t->stems.load() != nullptr) ctx.engine.params (d).stem[0].store (0.0f);
    if (frame % 6 == 0)
    {
        updateStemStatus();
        if (auto* out = ctx.devices.getDefaultMidiOutput()) ctx.midi.sendFeedback (out);
    }
    automixTick();
    if (! am.on) learnTick();
    if (frame % 60 == 0) { eventTick(); volumeAndEarTick(); }
    for (int d = 0; d < kNumDecks; ++d)
        if (resumePos[(size_t) d].file.isNotEmpty())
            if (auto t = ctx.engine.getTrack (d); t != nullptr && t->file.getFullPathName() == resumePos[(size_t) d].file && ! deckBusy (d))
            {
                ctx.engine.send (CmdType::Seek, d, resumePos[(size_t) d].pos);
                if (resumePos[(size_t) d].playing) ctx.engine.send (CmdType::Play, d);
                resumePos[(size_t) d] = {};
            }
    if (frame % 300 == 0) saveSessionState();
    if (requestServer.isRunning() && frame % 120 == 0) updateRequestServer();
    if (ctx.engine.isRecording() && frame % 15 == 0)
    {
        // lista de canciones de la grabación: cuenta la que domina la mezcla durante al menos 8 s
        const int d = audibleDeck();
        auto t = d >= 0 ? ctx.engine.getTrack (d) : nullptr;
        const double nowMs = ctx.engine.audioClock() * 1000.0;   // reloj del audio grabado (exacto aunque la pantalla vaya lenta)
        const int serial = t != nullptr ? t->serial : -1;
        if (serial != recCandidateSerial) { recCandidateSerial = serial; recCandidateSince = nowMs; }
        else if (serial >= 0 && serial != recOnAirSerial && nowMs - recCandidateSince > 8000.0)
        {
            recOnAirSerial = serial;
            recMarks.push_back ({ juce::jmax (0.0, (recCandidateSince - recStartMs) / 1000.0), t->artist, t->title });
        }
    }
    // doble clic en la cola sin automix: cuando termina de cargar, empieza a sonar
    for (int d = 0; d < kNumDecks; ++d)
        if (pendingAutoPlay[(size_t) d].isNotEmpty() && ! deckBusy (d))
            if (auto t = ctx.engine.getTrack (d); t != nullptr && t->file.getFullPathName() == pendingAutoPlay[(size_t) d])
            {
                pendingAutoPlay[(size_t) d].clear();
                if (audibleDeck() < 0) { ctx.engine.global().crossfader.store (d == 0 ? 0.0f : 1.0f); ctx.engine.send (CmdType::Play, d); }
            }
    if (frame % 30 == 0)
    {
        persistCues();
        library.refreshLoadedMarks();
        // historial: una canción cuenta como «pinchada» cuando lleva 30 s sonando
        for (int d = 0; d < kNumDecks; ++d)
        {
            auto t = ctx.engine.getTrack (d);
            auto& h = playedFor[(size_t) d];
            if (t == nullptr || t->isLive() || ! ctx.engine.state (d).playing.load()) continue;
            if (h.serial != t->serial) { h.serial = t->serial; h.seconds = 0; h.logged = false; }
            h.seconds += 0.5;
            if (! h.logged && h.seconds >= 30.0)
            {
                h.logged = true;
                const bool first = ctx.library.history().empty() || ! historyStarted;
                ctx.library.addToHistory (t->file, t->title, t->artist);
                ctx.library.notePlayed (t->file);
                broadcaster->setNowPlaying (t->artist, t->title);
                if (first) { historyStarted = true; library.rebuildTree(); }
            }
        }
    }
    if (frame % (60 * 30) == 0) ctx.library.saveInBackground();   // en otro hilo: antes congelaba la ventana hasta 2 s
}

void MainComponent::updateStemStatus()
{
    // el aviso dice siempre la verdad: listo, cuánto lleva, en qué lugar de la espera va… o que no se está haciendo
    // (antes «Preparando la voz…» podía quedarse para siempre aunque ya nadie la estuviera preparando)
    const bool hasDemucs = stems::findDemucs().existsAsFile();
    for (int d = 0; d < kNumDecks; ++d)
    {
        auto t = ctx.engine.getTrack (d);
        auto& s = ctx.stemStatus[(size_t) d];
        if (t == nullptr) { s.clear(); continue; }
        const int pos = stemWorker->queuePosition (t.get());
        const juce::String waiting = pos > 0 ? T (" · en espera (") + juce::String (pos) + (pos == 1 ? T (" antes)") : T (" antes)")) : juce::String();
        if (const auto* st = t->stems.load())
        {
            const float ready = st->readyFraction();
            if (st->method == "Demucs" && ready < 0.999f)
                s = T ("Stems con IA ") + juce::String ((int) (ready * 100)) + T (" % (empieza por donde suena)");
            else if (st->method == "Demucs")
                s = T ("Stems: alta calidad (IA)") + (ctx.karaoke ? T (" · voz quitada") : juce::String());
            else if (pos == 0 && stemWorker->progress.load() < 0)
                s = T ("Stems listos · IA ") + juce::String ((int) (-stemWorker->progress.load() * 100)) + " %";
            else if (pos > 0)
                s = T ("Stems listos · IA") + waiting;
            else
                s = ctx.karaoke && hasDemucs ? T ("Stems rápidos (la voz con IA no se pidió: pulsa KARAOKE)") : T ("Stems listos");
        }
        else if (pos == 0)
        {
            const float p = stemWorker->progress.load();
            s = p >= 0 ? T ("Separando stems ") + juce::String ((int) (p * 100)) + " %" : T ("Preparando stems con IA…");
        }
        else if (pos > 0) s = T ("Stems") + waiting;
        else if (s.startsWith (T ("Preparando")) || s.startsWith (T ("Separando")))
            s = T ("Sin stems: pulsa STEMS o KARAOKE para prepararlos");
    }
}

juce::String MainComponent::skinName (int s)
{
    switch (s)
    {
        case SkinPro:     return T ("Pro");
        case SkinKaraoke: return T ("Karaoke");
        case SkinStage:   return T ("Escenario");
        case SkinTouch:   return T ("Táctil");
        case SkinCustom:  return T ("Mi vista");
        default:          return T ("Clásica");
    }
}

void MainComponent::setSkin (int s, bool remember)
{
    s = juce::jlimit (0, SkinCount - 1, s);
    const int before = skin;
    skin = s;
    if (remember) ctx.props.getUserSettings()->setValue ("skin", s);
    // táctil: todo un 20 % más grande (dedos, pantallas táctiles, tabletas)
    juce::Desktop::getInstance().setGlobalScaleFactor (s == SkinTouch ? 1.2f : 1.0f);
    const bool stageOn = s == SkinStage;
    for (juce::Component* c : std::initializer_list<juce::Component*> { &waves, &mixer, &library })
        c->setVisible (! stageOn);
    for (auto& t : sideTabs) t.setVisible (! stageOn);
    if (s != SkinCustom) waves.setTransform ({});
    stage->setVisible (stageOn);
    if (stageOn)
    {
        for (auto& d : decks) d->setVisible (false);
        for (auto& t : layerTabs) t->setVisible (false);
        for (juce::Component* c : std::initializer_list<juce::Component*> { amPanel.get(), &sampler, announcer.get(), videoPanel.get(), eventPanel.get() }) c->setVisible (false);
    }
    else
    {
        bigVideo = s == SkinKaraoke;
        int tab = s == SkinKaraoke ? 2 : (before == SkinKaraoke || before == SkinStage ? 0 : sideTab);
        if (s == SkinCustom && view.p[ViewLayout::Video].on && tab == 2) tab = 0;   // el vídeo ya tiene su panel fijo
        setSideTab (tab, false);
    }
    resized();
    if (before != s && remember) notify (T ("Vista: ") + skinName (s) + (stageOn ? T (" (para salir: botón abajo a la derecha)") : juce::String()));
}

void MainComponent::setEssentialView (bool on, bool remember)
{
    ctx.essentialView = on;
    if (remember) ctx.props.getUserSettings()->setValue ("uiEssential", on);
    if (on && sideTab == 2) setSideTab (0, false);   // la pestaña VÍDEO desaparece
    header->resized();
    for (auto& d : decks) if (d != nullptr) { d->resized(); d->repaint(); }
    resized();
    if (remember) notify (on ? T ("Vista esencial: sin vídeo, stems ni EN VIVO (todo sigue en los menús; VISTA ▾ para quitarla)")
                             : T ("Vista completa: vuelven la pestaña VÍDEO, los pads de STEMS y EN VIVO"));
}

void MainComponent::showSkinMenu (juce::Component* target)
{
    juce::PopupMenu m;
    m.addSectionHeader (T ("Vista (todas tienen las mismas funciones)"));
    const char* tips[] = { "la de siempre", "ondas grandes para mezclar a mano", "vídeo grande y letra", "botones grandes para no DJs", "todo más grande, para dedos", "" };
    for (int i = 0; i < SkinCount; ++i)
        m.addItem (skinName (i) + (i == SkinCustom ? T ("  —  «") + view.name + T ("», la que armaste tú") : T ("  —  ") + T (tips[i]))
                   + T ("   Ctrl+") + juce::String (i + 1), true, skin == i, [this, i] { setSkin (i); });
    m.addSeparator();
    m.addItem (T ("Vista esencial: sin vídeo, stems ni EN VIVO (más limpia)"), true, ctx.essentialView, [this] { setEssentialView (! ctx.essentialView); });
    m.addItem (T ("Solo la biblioteca (esconde platos y mezclador; siguen sonando)   Ctrl+Mayús+B"), skin != SkinStage, libraryOnly, [this] { setLibraryOnly (! libraryOnly); });
    m.addItem (T ("Tamaños de los paneles de fábrica (los bordes se arrastran; doble clic = de fábrica)"), sideWidthPx > 0 || wavesHeightPx > 0, false, [this] { resetPanelSizes(); });
    m.addItem (T ("Editor de vista: crea la tuya arrastrando paneles…   Ctrl+E"), [this] { showLayoutEditor(); });
    {
        juce::PopupMenu saved;
        for (const auto& f : ViewLayout::savedViews())
            saved.addItem (f.getFileNameWithoutExtension(), [this, f] { useView (ViewLayout::fromJson (f.loadFileAsString())); });
        if (saved.getNumItems() == 0) saved.addItem (T ("(todavía no has guardado ninguna)"), false, false, nullptr);
        saved.addSeparator();
        saved.addItem (T ("Abrir la carpeta de vistas (para compartirlas)"), [] { ViewLayout::folder().createDirectory(); openExternal (ViewLayout::folder().getFullPathName()); });
        m.addSubMenu (T ("Mis vistas guardadas"), saved);
    }
    m.addSeparator();
    addProfilesMenu (m);
    m.addSeparator();
    const auto pin = ctx.props.getUserSettings()->getValue ("stagePin");
    m.addItem (pin.isEmpty() ? T ("Poner un PIN para salir del modo Escenario…") : T ("Quitar el PIN del modo Escenario"), [this, pin]
    {
        if (pin.isNotEmpty()) { ctx.props.getUserSettings()->setValue ("stagePin", juce::String()); notify (T ("PIN del modo Escenario quitado")); return; }
        auto* w = new juce::AlertWindow (T ("PIN del modo Escenario"), T ("Cuatro cifras: sin ellas nadie puede salir del modo Escenario"), juce::MessageBoxIconType::NoIcon);
        w->addTextEditor ("pin", {}, "PIN", true);
        w->addButton (T ("Guardar"), 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton (T ("Cancelar"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
        juce::Component::SafePointer<MainComponent> safe (this);
        w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w] (int r)
        {
            if (safe == nullptr || r != 1) return;
            const auto v = w->getTextEditorContents ("pin").trim();
            if (v.length() < 4 || ! v.containsOnly ("0123456789")) { safe->notify (T ("El PIN debe tener al menos 4 cifras")); return; }
            safe->ctx.props.getUserSettings()->setValue ("stagePin", v);
            safe->notify (T ("PIN guardado"));
        }), true);
    });
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (target));
}

void MainComponent::showActivity (juce::Component* target)
{
    auto* panel = new ActivityPanel (ctx);
    juce::CallOutBox::launchAsynchronously (std::unique_ptr<juce::Component> (panel), target->getScreenBounds(), nullptr);
}

juce::PopupMenu MainComponent::appAudioMenu()
{
    // el sonido de Spotify, YouTube, el navegador… entra en un plato como una radio
    juce::PopupMenu apps;
        if (! appaudio::available()) apps.addItem (T ("Necesita «pactl» (paquete pulseaudio-utils)"), false, false, [] {});
        else
        {
            const auto list = appaudio::playing();
            if (list.empty()) apps.addItem (T ("Ninguna aplicación está sonando ahora: pon a sonar Spotify, el navegador…"), false, false, [] {});
            for (auto& a : list)
            {
                juce::PopupMenu to;
                for (int d = 0; d < (ctx.fourDecks ? 4 : 2); ++d)
                    to.addItem (T ("Al plato ") + deckLetter (d), [this, a, d]
                    {
                        juce::String err;
                        const auto src = appaudio::capture (a, err);
                        if (src.isEmpty()) { notify (err); return; }
                        capturedApps = true;
                        radio::Station s; s.name = a.name + (a.media.isNotEmpty() ? T (" · ") + a.media : juce::String()); s.url = src;
                        loadRadio (d, s);
                        notify (a.name + T (" suena ahora por el plato ") + deckLetter (d) + T (" (ya no directamente por los altavoces)"));
                    });
                apps.addSubMenu (a.name + (a.media.isNotEmpty() ? T ("  —  ") + a.media.substring (0, 50) : juce::String()), to);
            }
            apps.addSeparator();
            apps.addItem (T ("Devolver las aplicaciones a los altavoces"), capturedApps, false, [this] { appaudio::releaseAll(); capturedApps = false; notify (T ("Las aplicaciones vuelven a sonar por los altavoces")); });
        }
    return apps;
}

void MainComponent::showAppAudioMenu()
{
   #if JUCE_WINDOWS
    notify (T ("«Sonido de otra aplicación» por ahora solo funciona en Linux"));
   #else
    appAudioMenu().showMenuAsync (juce::PopupMenu::Options().withMousePosition());
   #endif
}

std::vector<PaletteItem> MainComponent::commandsFor (const juce::String& query)
{
    std::vector<PaletteItem> all;
    auto add = [&] (const juce::String& group, const juce::String& title, std::function<void()> fn, const juce::String& keys = {})
    { all.push_back ({ title, group, keys, std::move (fn) }); };
    add (T ("Mezcla"), ctx.engine.isRecording() ? T ("Parar la grabación") : T ("Grabar la mezcla (REC)"), [this] { toggleRecording(); }, "Ctrl+R");
    add (T ("Mezcla"), am.on ? T ("Apagar el automix") : T ("Encender el automix"), [this] { setAutomix (! am.on); }, "Ctrl+M");
    add (T ("Mezcla"), T ("Saltar a la siguiente canción"), [this] { automixSkip(); }, "Ctrl+N");
    add (T ("Mezcla"), T ("Volver a la canción anterior"), [this] { automixPrevious(); }, "Ctrl+B");
    add (T ("Vídeo"), T ("Letra en el vídeo: mostrar / ocultar"), [this] { videoPanel->toggleLyrics(); }, "Ctrl+L");
    add (T ("Vídeo"), T ("Modo karaoke: encender / apagar"), [this] { videoPanel->toggleKaraoke(); }, "Ctrl+J");
    add (T ("Vista"), T ("Editor de vista: crear mi propia vista arrastrando paneles"), [this] { showLayoutEditor(); }, "Ctrl+E");
    add (T ("Ayuda"), T ("Atajos de teclado (ayuda rápida)"), [this] { help->setVisible (true); help->toFront (false); }, "F1");
    add (T ("Evento"), T ("Lista de comprobación antes del evento"), [this] { showChecklist(); }, "Ctrl+T");
    add (T ("Ajustes"), T ("Ajustes"), [this] { showSettingsWindow (ctx, this); }, "Ctrl+,");
    add (T ("Ajustes"), T ("Asistente de configuración (Esencial, Profesional o Personalizado)"), [this] { showFirstRunWizard(); });
    add (T ("Herramientas"), T ("Restaurar vinilos y casetes (clics, fritura, soplido, zumbido, velocidad)"), [this] { ctx.openRestore ({}); });
    add (T ("Herramientas"), T ("Sonido parejo por género: curvas de ecualización, comparar y guardar procesadas"), [this] { ctx.openSoundLab ({}); });
    add (T ("Herramientas"), T ("Ecualizador del master: 10 bandas, graves y agudos de todo lo que suena (EQ)"), [this] { showMasterEq(); });
    add (T ("Herramientas"), T ("Convertidor de audio: pasar canciones a MP3, FLAC, WAV, M4A u OGG"), [this] { showConverter ({}); });
    add (T ("Herramientas"), T ("Estudio de jingles: grabar o escribir tu voz y ponerle música de fondo"), [this] { showJingleStudio(); });
    add (T ("Vista"), T ("Solo la biblioteca (esconder platos y mezclador)"), [this] { setLibraryOnly (! libraryOnly); }, T ("Ctrl+Mayús+B"));
    add (T ("Herramientas"), T ("Copias de seguridad de la biblioteca: volver a una copia si algo se dañó o se borró"), [this] { library.showBackups(); });
    add (T ("Herramientas"), T ("Sonido de otra aplicación: Spotify, YouTube o el navegador a un plato"), [this] { showAppAudioMenu(); });
    add (T ("Ajustes"), T ("Bloquear TornaDJ con clave (modo bar)"), [this] { if (ctx.lockApp) ctx.lockApp(); });
    add (T ("Ajustes"), T ("Modo ahorro de CPU: animaciones a 30 fotogramas/s"), [this] { setEcoMode (! ctx.props.getUserSettings()->getBoolValue ("uiEco", false)); });
    add (T ("Vídeo"), T ("Mi marca: logo y nombre en el vídeo"), [this] { videoPanel->showBrandEditor(); });
    add (T ("Vídeo"), T ("Emitir el vídeo en directo (YouTube, Twitch, Facebook)"), [this] { videoPanel->showStreamDialog(); });
    // los atajos de una sola tecla (platos), también desde aquí
    for (const auto& sc : shortcuts())
    {
        const juce::String keys = juce::String::fromUTF8 (sc.keys);
        if (keys.length() != 1 || ! juce::CharacterFunctions::isLetter (keys[0])) continue;
        const auto key = keys[0];
        add (T (sc.group), T (sc.what), [this, key] { juce::Component::unfocusAllComponents(); keyPressed (juce::KeyPress (key, {}, key)); }, keys);
    }
    add (T ("Mezcla"), T ("Emitir en directo (radio por Internet)"), [this] { if (ctx.toggleBroadcast) ctx.toggleBroadcast(); });
    add (T ("Mezcla"), T ("Mini reproductor"), [this] { showMiniPlayer(); });
    for (int i = 0; i < SkinCount; ++i) add (T ("Vista"), T ("Vista ") + skinName (i), [this, i] { setSkin (i); }, "Ctrl+" + juce::String (i + 1));
    add (T ("Vista"), T ("Vista esencial: quitar o poner (sin vídeo, stems ni EN VIVO)"), [this] { setEssentialView (! ctx.essentialView); }, {});
    const char* tabs[] = { "Tarjeta de sonido, audio y MIDI", "Mezcla, auriculares, auto-gain y sonido parejo", "Controladora MIDI: aprender y asignar",
                           "Componentes: FFmpeg, Demucs (stems de IA), Whisper", "Emisión por Internet (Icecast)", "Volumen y cuidado del oído", "Acerca de TornaDJ" };
    for (int i = 0; i < 7; ++i) add (T ("Ajustes"), T (tabs[i]), [this, i] { showSettingsWindow (ctx, this, i); });
    add (T ("Ayuda"), T ("Manual completo"), [this] { openManual(); });
    add (T ("Ayuda"), T ("Actividad: tareas y avisos"), [this] { showActivity (header.get()); }, "Ctrl+I");
    add (T ("Ayuda"), T ("Registro de rendimiento: bloqueos, cortes de audio y memoria"), [this] { openPerformanceLog(); });
    add (T ("Vídeo"), T ("Panel de vídeo y karaoke"), [this] { setSideTab (2, true); });
    add (T ("Automix"), T ("Panel de automix y cola"), [this] { setSideTab (0, true); });
    add (T ("Evento"), T ("Guion del evento"), [this] { setSideTab (3, true); });
    add (T ("Sampler"), T ("Sampler, jingles y micrófono"), [this] { setSideTab (1, true); });
    {
        // todo lo de los menús MÚSICA, FIESTA, EQUIPO y AYUDA
        const std::pair<juce::String, juce::PopupMenu> menus[] = { { T ("Música"), buildMusicMenu() }, { T ("Fiesta"), buildPartyMenu() },
                                                                   { T ("Equipo"), buildEquipMenu() }, { T ("Ayuda"), buildHelpMenu() } };
        for (auto& [cat, m] : menus)
            for (juce::PopupMenu::MenuItemIterator it (m, true); it.next();)
            {
                auto& item = it.getItem();
                if (item.isSectionHeader || item.isSeparator || ! item.isEnabled || ! item.action) continue;
                add (cat, item.text.trim(), item.action);
            }
    }
    const auto words = juce::StringArray::fromTokens (CommandPalette::fold (query), " ", "");
    std::vector<PaletteItem> out;
    for (auto& c : all) if (words.isEmpty() || CommandPalette::matches (c.group + " " + c.title, words)) out.push_back (c);
    if (! words.isEmpty())
    {
        // canciones: al plato libre (o la siguiente del automix si los dos suenan)
        int n = 0;
        for (const auto& e : ctx.library.allEntries())
        {
            if (! CommandPalette::matches (e.title + " " + e.artist + " " + juce::File (e.path).getFileNameWithoutExtension(), words)) continue;
            const auto path = e.path;
            const auto title = (e.title.isNotEmpty() ? e.title : juce::File (path).getFileNameWithoutExtension()) + (e.artist.isNotEmpty() ? T ("  —  ") + e.artist : juce::String());
            out.push_back ({ title, T ("Canción"), T ("plato libre"), [this, path]
            {
                for (int d = 0; d < 2; ++d) if (! ctx.engine.state (d).playing.load()) { loadFile (d, juce::File (path)); return; }
                enqueue (path, amQueue->nextIndex(), T ("La siguiente del automix"));
            } });
            out.push_back ({ title, T ("A la cola"), T ("al final"), [this, path] { enqueue (path, -1, T ("Añadida al automix")); } });
            if (++n >= 8) break;
        }
    }
    if (out.size() > 60) out.resize (60);
    return out;
}

void MainComponent::layoutSide (juce::Rectangle<int> s, bool videoDocked)
{
    // pestañas arriba; con el vídeo en su propio panel, la pestaña VÍDEO sobra
    auto tabs = s.removeFromTop (28);
    const bool noVideoTab = videoDocked || ctx.essentialView;   // vista esencial: sin pestaña VÍDEO
    const int n = noVideoTab ? 3 : 4;
    const int tw = tabs.getWidth() / n;
    int k = 0;
    for (int i = 0; i < 4; ++i)
    {
        sideTabs[(size_t) i].setVisible (! (noVideoTab && i == 2));
        if (noVideoTab && i == 2) continue;
        sideTabs[(size_t) i].setBounds (++k == n ? tabs : tabs.removeFromLeft (tw).withTrimmedRight (4));
    }
    s.removeFromTop (4);
    amPanel->setBounds (s);
    eventPanel->setBounds (s);
    if (! videoDocked) videoPanel->setBounds (s);
    sampler.setBounds (s.withHeight (juce::jmin (s.getHeight() / 2, 210)));
    announcer->setBounds (s.withTrimmedTop (sampler.getHeight() + 8));
}

void MainComponent::layoutCustom (juce::Rectangle<int> r)
{
    const auto area = r.reduced (4);
    auto rect = [&] (int i)
    {
        const auto f = view.p[(size_t) i].r;
        return juce::Rectangle<int> (area.getX() + juce::roundToInt (f.getX() * area.getWidth()), area.getY() + juce::roundToInt (f.getY() * area.getHeight()),
                                     juce::roundToInt (f.getWidth() * area.getWidth()), juce::roundToInt (f.getHeight() * area.getHeight())).reduced (4);
    };
    auto on = [&] (int i) { return view.p[(size_t) i].on; };
    // ondas: horizontales o giradas 90° (el tiempo corre hacia abajo… y la canción sube hacia la aguja)
    waves.setVisible (on (ViewLayout::Waves));
    waves.setTransform ({});
    if (on (ViewLayout::Waves))
    {
        const auto R = rect (ViewLayout::Waves);
        if (view.verticalWaves)
        {
            waves.setBounds (0, 0, R.getHeight(), R.getWidth());
            waves.setTransform (juce::AffineTransform::rotation (-juce::MathConstants<float>::halfPi).translated ((float) R.getX(), (float) R.getBottom()));
        }
        else waves.setBounds (R);
    }
    // platos (con 4 platos, las pestañas A/C y B/D encima de cada uno)
    for (int s = 0; s < 2; ++s)
    {
        const int pi = s == 0 ? ViewLayout::DeckA : ViewLayout::DeckB;
        auto R = rect (pi);
        if (ctx.fourDecks && ctx.fourVisible)
        {
            // los cuatro a la vista: el hueco de cada plato se parte en dos (A arriba, C abajo)
            layerTabs[(size_t) s]->setVisible (false);
            const int hh = (R.getHeight() - 6) / 2;
            decks[(size_t) s]->setVisible (on (pi)); decks[(size_t) s]->setBounds (R.removeFromTop (hh));
            R.removeFromTop (6);
            decks[(size_t) s + 2]->setVisible (on (pi)); decks[(size_t) s + 2]->setBounds (R);
            continue;
        }
        layerTabs[(size_t) s]->setVisible (ctx.fourDecks && on (pi));
        if (ctx.fourDecks) { layerTabs[(size_t) s]->setBounds (R.removeFromTop (26)); R.removeFromTop (4); }
        for (int d = s; d < kNumDecks; d += 2)
        {
            decks[(size_t) d]->setVisible (on (pi) && ctx.layer[(size_t) (d % 2)] == d && (ctx.fourDecks || d < 2));
            if (ctx.layer[(size_t) (d % 2)] == d) decks[(size_t) d]->setBounds (R);
        }
    }
    mixer.setVisible (on (ViewLayout::Mixer));
    if (on (ViewLayout::Mixer)) { mixer.setBounds (rect (ViewLayout::Mixer)); mixer.resized(); }
    library.setVisible (on (ViewLayout::Library));
    if (on (ViewLayout::Library)) library.setBounds (rect (ViewLayout::Library));
    const bool docked = on (ViewLayout::Video);
    if (docked) { videoPanel->setVisible (true); videoPanel->setBounds (rect (ViewLayout::Video)); }
    if (on (ViewLayout::Side)) layoutSide (rect (ViewLayout::Side), docked);
    else
    {
        for (auto& t : sideTabs) t.setVisible (false);
        for (juce::Component* c : std::initializer_list<juce::Component*> { amPanel.get(), &sampler, announcer.get(), eventPanel.get() }) c->setVisible (false);
        if (! docked) videoPanel->setVisible (false);
    }
    if (on (ViewLayout::Side))
    {
        amPanel->setVisible (sideTab == 0); sampler.setVisible (sideTab == 1); announcer->setVisible (sideTab == 1);
        eventPanel->setVisible (sideTab == 3);
        if (! docked) videoPanel->setVisible (sideTab == 2);
    }
}

void MainComponent::useView (const ViewLayout& v, bool remember)
{
    view = v;
    if (remember) ctx.props.getUserSettings()->setValue ("customLayout", view.toJson());
    if (skin != SkinCustom) setSkin (SkinCustom, remember);
    else
    {
        if (videoDockedCustom() && sideTab == 2) setSideTab (0, false);
        resized();
    }
    if (remember) notify (T ("Vista: ") + view.name);
}

void MainComponent::showLayoutEditor()
{
    if (layoutEditor != nullptr || skin == SkinStage) return;
    skinBeforeEdit = skin;
    const auto savedView = view;
    // se parte de lo que se ve ahora
    ViewLayout start = skin == SkinCustom ? view : ViewLayout::preset (skin == SkinPro || skin == SkinTouch ? 1 : skin == SkinKaraoke ? 2 : 0);
    if (skin != SkinCustom && ctx.props.getUserSettings()->getValue ("customLayout").isNotEmpty()) start.name = view.name;
    juce::Component::SafePointer<MainComponent> safe (this);
    layoutEditor = std::make_unique<LayoutEditor> (ctx, start,
        [safe] (const ViewLayout& l) { if (safe != nullptr) { safe->view = l; safe->resized(); } },
        [safe, savedView] (const ViewLayout& l, bool keep)
        {
            if (safe == nullptr) return;
            // se cierra después: este aviso viene de un botón del propio editor
            juce::MessageManager::callAsync ([safe, l, keep, savedView]
            {
                if (safe == nullptr) return;
                safe->layoutEditor.reset();
                if (keep) { safe->useView (l); safe->notify (T ("Vista «") + l.name + T ("» guardada: está en VISTA ▾ › Mis vistas guardadas")); }
                else { safe->view = savedView; safe->setSkin (safe->skinBeforeEdit, false); safe->resized(); }
            });
        });
    view = start;
    addAndMakeVisible (*layoutEditor);
    if (skin != SkinCustom) setSkin (SkinCustom, false);
    resized();
    layoutEditor->toFront (true);
    layoutEditor->grabKeyboardFocus();
}

void MainComponent::setSideTab (int t, bool byUser)
{
    if (byUser) userPickedTab = true;
    // en la vista Karaoke el vídeo grande no se va nunca: las otras pestañas se abren a su lado
    const bool karaoke = skin == SkinKaraoke;
    if (videoDockedCustom() && t == 2) t = 0;
    if (karaoke) bigVideo = true;
    else if (bigVideo && t != 2) bigVideo = false;
    sideTab = t;
    amPanel->setVisible (t == 0);
    sampler.setVisible (t == 1);
    announcer->setVisible (t == 1);
    videoPanel->setVisible (t == 2 || karaoke || videoDockedCustom());
    eventPanel->setVisible (t == 3);
    for (int i = 0; i < 4; ++i) sideTabs[(size_t) i].setToggleState (i == t, juce::dontSendNotification);
    ctx.props.getUserSettings()->setValue ("sideTab", t);
    resized();
}

void MainComponent::learnTick()
{
    // observa tus mezclas a mano: el crossfader cruza de un plato a otro con los dos sonando
    auto& e = ctx.engine;
    for (int d = 0; d < 2; ++d) if (auto t = e.getTrack (d); t != nullptr && t->isLive()) return;   // con radio no hay nada que aprender
    const float xf = e.global().crossfader.load();
    const bool both = e.state (0).playing.load() && e.state (1).playing.load();
    const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
    auto& mm = manualMix;
    if (! mm.active)
    {
        if (both && (xf > 0.08f && xf < 0.92f) && (lastXf <= 0.05f || lastXf >= 0.95f))
        {
            mm.active = true;
            mm.from = lastXf <= 0.05f ? 0 : 1;
            mm.start = now;
            auto& st = e.state (mm.from);
            mm.remaining = (st.duration.load() - st.position.load()) / juce::jmax (0.05, st.tempo.load());
            mm.bassCut = e.params (1 - mm.from).eqLow.load() < -0.5f || e.params (mm.from).eqLow.load() < -0.5f;
        }
    }
    else
    {
        if (e.params (0).eqLow.load() < -0.5f || e.params (1).eqLow.load() < -0.5f) mm.bassCut = true;
        const bool arrived = mm.from == 0 ? xf >= 0.95f : xf <= 0.05f;
        const bool back = mm.from == 0 ? xf <= 0.05f : xf >= 0.95f;
        if (arrived)
        {
            const double dur = now - mm.start;
            if (dur >= 1.0 && dur <= 60.0 && mm.remaining > 0 && mm.remaining < 300)
            {
                learned.add ({ dur, mm.remaining, mm.bassCut });
                if (learned.mixes.size() == 3) notify (T ("El automix ya aprendió cómo mezclas: elige «Como mezclas tú» en Ajustes ▾ del automix"));
            }
            mm.active = false;
        }
        else if (back || ! both) mm.active = false;
    }
    lastXf = xf;
}

void MainComponent::volumeAndEarTick()
{
    auto* p = ctx.props.getUserSettings();
    // 1) límite de volumen por horario
    float limit = 1.0f;
    if (p->getBoolValue ("limitOn", false))
    {
        const int a = EventScript::parseTime (p->getValue ("limitFrom", "22:00")), b = EventScript::parseTime (p->getValue ("limitTo", "06:00"));
        const auto now = juce::Time::getCurrentTime();
        const int m = now.getHours() * 60 + now.getMinutes();
        const bool inside = a >= 0 && b >= 0 && (a <= b ? (m >= a && m < b) : (m >= a || m < b));
        static const float dbs[] = { -3.0f, -6.0f, -10.0f, -15.0f, -20.0f };
        if (inside) limit = juce::Decibels::decibelsToGain (dbs[juce::jlimit (0, 4, p->getIntValue ("limitLevel", 1))]);
    }
    if (std::abs (limit - lastLimit) > 1e-4f)
    {
        notify (limit < 1.0f ? T ("Empieza el horario de volumen reducido") : T ("Termina el horario de volumen reducido"));
        lastLimit = limit;
    }
    ctx.engine.global().volumeLimit.store (limit);

    // 2) dosis de sonido en los auriculares (criterio NIOSH: 85 dB 8 h, se reduce a la mitad cada 3 dB)
    const auto samples = ctx.engine.headSamples.exchange (0);
    const double energy = ctx.engine.headEnergy.exchange (0.0);
    const auto today = juce::Time::getCurrentTime().formatted ("%Y-%m-%d");
    if (p->getValue ("earDate") != today) { p->setValue ("earDate", today); p->setValue ("earDose", 0.0); earWarned = 0; }
    if (samples <= 0 || ! p->getBoolValue ("earOn", true)) return;
    const double sr = juce::jmax (8000.0, ctx.engine.getSampleRate());
    const double secs = samples / sr;
    const double dbfs = 10.0 * std::log10 (juce::jmax (1e-12, energy / (double) samples));
    static const double sens[] = { 105.0, 100.0, 95.0 };
    const double spl = sens[juce::jlimit (0, 2, p->getIntValue ("earPhones", 0))] + dbfs + 3.0;   // +3: valor RMS → nivel con dos oídos
    if (spl < 70.0) return;
    const double allowedSec = 8.0 * 3600.0 / std::pow (2.0, (spl - 85.0) / 3.0);
    const double dose = p->getDoubleValue ("earDose", 0.0) + secs / allowedSec;
    p->setValue ("earDose", dose);
    const int stage = dose >= 1.0 ? 3 : (dose >= 0.8 ? 2 : (dose >= 0.5 ? 1 : 0));
    if (stage > earWarned)
    {
        earWarned = stage;
        notify (stage == 3 ? T ("Tus oídos ya recibieron hoy el máximo recomendado: baja el volumen de los auriculares o descansa")
                           : T ("Cuidado del oído: llevas el ") + juce::String (juce::roundToInt (dose * 100)) + T (" % del sonido recomendado para hoy en los auriculares"));
    }
}

void MainComponent::updateRequestServer()
{
    // lo que ven los invitados: la biblioteca (sin rutas), lo que suena y el nombre del evento
    static int counter = 0;
    if (counter++ % 15 == 0)
    {
        std::vector<RequestServer::Song> songs;
        for (const auto& e : ctx.library.allEntries())
            songs.push_back ({ e.path, e.title.isNotEmpty() ? e.title : juce::File (e.path).getFileNameWithoutExtension(), e.artist, e.duration });
        std::sort (songs.begin(), songs.end(), [] (auto& a, auto& b) { return a.title.compareNatural (b.title) < 0; });
        { const juce::ScopedLock sl (searchLock); searchSongs = songs; }
        requestServer.setLibrary (std::move (songs));
    }
    const int d = audibleDeck();
    auto t = d >= 0 ? ctx.engine.getTrack (d) : nullptr;
    requestServer.setNowPlaying (t != nullptr ? (t->artist.isNotEmpty() ? t->artist + " - " : juce::String()) + t->title : juce::String());
    requestServer.setEventName (eventScript.name);
    // las peticiones que ya sonaron se marcan
    if (t != nullptr)
        for (auto& r : requestServer.requests())
            if (r.status == 1 && r.path == t->file.getFullPathName()) requestServer.setStatus (r.id, 3);
}

void MainComponent::prepareForQuit()
{
    if (capturedApps) { appaudio::releaseAll(); capturedApps = false; }
    stopEverything();
    if (ctx.engine.isRecording()) ctx.engine.stopRecording();
    sessionLog.end();
    persistCues();
    ctx.library.save();
    if (amQueue != nullptr) amQueue->saveNow();
    ctx.library.saveExtras();
    ctx.props.saveIfNeeded();
}

void MainComponent::stopEverything()
{
    if (am.on) setAutomix (false);
    for (int d = 0; d < kNumDecks; ++d) ctx.engine.send (CmdType::Pause, d);
    if (ctx.engine.isRecording()) toggleRecording();
    if (broadcaster != nullptr && broadcaster->isActive()) broadcaster->stop();
    Library::dataDirectory().getChildFile ("sesion-abierta").deleteFile();
}

void MainComponent::showMiniPlayer()
{
    if (mini == nullptr)
    {
        MiniPlayer::Hooks h;
        h.playPause = [this] { automixPlayPause ("el reproductor pequeño"); };
        h.next = [this]
        {
            if (! am.on) setAutomix (true);
            else automixSkip();
        };
        h.previous = [this] { automixPrevious(); };
        h.audibleDeck = [this] { return audibleDeck(); };
        h.status = [this]
        {
            if (amQueue->items.empty()) return T ("Cola vacía: arrastra música al panel AUTOMIX");
            return am.on ? am.status : T ("Pulsa ▶ para empezar la cola de automix");
        };
        h.restore = [this]
        {
            if (auto* w = getTopLevelComponent()) { if (auto* dw = dynamic_cast<juce::DocumentWindow*> (w)) dw->setMinimised (false); w->setVisible (true); w->toFront (true); }
            mini->setVisible (false);
        };
        mini = std::make_unique<MiniPlayer> (ctx, std::move (h));
    }
    mini->showNear();
    if (auto* dw = dynamic_cast<juce::DocumentWindow*> (getTopLevelComponent())) dw->setMinimised (true);
}

void MainComponent::setFourDecks (bool on)
{
    if (on == ctx.fourDecks) return;
    if (! on)
        for (int d = 2; d < kNumDecks; ++d)
            if (ctx.engine.state (d).playing.load())
            {
                ctx.engine.send (CmdType::Pause, d);
                notify (T ("El plato ") + deckLetter (d) + T (" se pausó al volver a 2 platos"));
            }
    ctx.fourDecks = on;
    if (! on) ctx.layer = { 0, 1 };
    ctx.props.getUserSettings()->setValue ("fourDecks", on);
    library.setFourDecks (on);
    resized();
    waves.repaint();
    notify (on ? (ctx.fourVisible ? T ("Modo 4 platos: los cuatro a la vista (C debajo de A, D debajo de B). EQUIPO ▾ para verlos por pisos")
                                  : T ("Modo 4 platos por pisos: arriba de cada lado elige el plato (A/C y B/D) · teclas Z y M"))
               : T ("Modo 2 platos"));
}

int MainComponent::audibleDeck() const
{
    auto& e = ctx.engine;
    const bool p0 = e.state (0).playing.load(), p1 = e.state (1).playing.load();
    const float xf = e.global().crossfader.load();
    if (p0 && p1) return xf < 0.5f ? 0 : 1;
    return p0 ? 0 : (p1 ? 1 : -1);
}

void MainComponent::setAutomix (bool on)
{
    amLog (on ? "automix encendido" : "automix apagado");
    if (am.fadingIn >= 0) finishFade();
    const auto queue = amQueue.get();
    am = {};
    if (on && queue->nextIndex() < 0)
    {
        queue->refill();
        if (queue->nextIndex() < 0)
        {
            notify (T ("La cola de automix está vacía: arrastra canciones o una lista al panel AUTOMIX"));
            on = false;
        }
    }
    am.on = on;
    if (on)
    {
        // una canción que quedó cargada y parada en un plato (de antes) no la arranca el automix,
        // salvo que sea justo la siguiente de la cola y esté al principio
        const int nx = amQueue->nextIndex();
        const auto nextPath = nx >= 0 ? amQueue->items[(size_t) nx].e.path : juce::String();
        for (int d = 0; d < kNumDecks; ++d)
            if (auto t = ctx.engine.getTrack (d); t != nullptr && ! ctx.engine.state (d).playing.load()
                && (t->file.getFullPathName() != nextPath || ctx.engine.state (d).position.load() > 5.0))
            {
                am.played.insert (t->serial);
                amLog (juce::String ("el plato ") + juce::String (deckLetter (d)) + T (" tenía una canción parada: no se usa (") + t->file.getFileName() + ")");
            }
        // lo que ya suena cuenta como sonado: el automix sigue desde ahí
        for (int d = 0; d < kNumDecks; ++d)
            if (auto t = ctx.engine.getTrack (d); t != nullptr && ctx.engine.state (d).playing.load()) am.played.insert (t->serial);
        preAnalyzeQueue();
        notify (T ("Automix encendido"));
    }
    else
    {
        // de vuelta al modo manual: se separan los stems que se dejaron en pausa
        for (int d = 0; d < kNumDecks; ++d)
            if (auto t = ctx.engine.getTrack (d); t != nullptr && t->stems.load() == nullptr && ctx.props.getUserSettings()->getIntValue ("stemsMode", 2) > 0)
                stemWorker->request (t, ctx.props.getUserSettings()->getIntValue ("stemsMode", 2));
    }
    if (amPanel != nullptr) amPanel->refresh (on, {});
}

void MainComponent::preAnalyzeQueue()
{
    if (! amQueue->settings.preAnalyze || preAnalyzing) return;
    // las 3 siguientes que aún no tengan BPM: así cargan sin esperar al análisis
    juce::Array<juce::File> files;
    for (int i = juce::jmax (0, amQueue->current + 1); i < (int) amQueue->items.size() && files.size() < 3; ++i)
    {
        const auto& it = amQueue->items[(size_t) i];
        LibEntry e;
        if (! it.played && ! (ctx.library.lookup (juce::File (it.e.path), e) && e.analyzed)) files.add (juce::File (it.e.path));
    }
    if (files.isEmpty()) return;
    juce::Component::SafePointer<MainComponent> safe (this);
    preAnalyzing = true;
    juce::Timer::callAfterDelay (20000, [safe] { if (safe != nullptr) safe->preAnalyzing = false; });   // como mucho una tanda cada 20 s
    ctx.library.analyzeSoon (files, [safe] (LibEntry e)
    {
        if (safe == nullptr) return;
        for (auto& it : safe->amQueue->items) if (it.e.path == e.path) { const bool pl = it.played; it.e = e; it.played = pl; }
        safe->library.updateEntry (e);
        if (safe->amPanel != nullptr) safe->amPanel->repaint();
    });
}

static double soundBoundary (const TrackData& t, bool fromEnd)
{
    // primer / último instante con música, medido sobre el audio de verdad (no sobre la onda dibujada):
    // umbral relativo a la canción (−50 dB) y como mucho −60 dBFS, para no cortar finales que se
    // desvanecen ni intros suaves. Se calcula una vez por pista y se guarda con el análisis.
    auto& a = const_cast<TrackData&> (t).analysis;
    if (a.endSound <= 0 && t.numSamples > 0 && ! t.isLive())
    {
        float s0 = 0, s1 = 0;
        if (t.isCompact()) analyzer::soundBounds (t.toFloat(), t.sampleRate, s0, s1);
        else analyzer::soundBounds (t.audio, t.sampleRate, s0, s1);
        a.startSound = s0; a.endSound = s1;
    }
    if (a.endSound <= 0) return fromEnd ? t.durationSeconds() : 0.0;
    return fromEnd ? juce::jmin ((double) a.endSound, t.durationSeconds()) : (double) a.startSound;
}

void MainComponent::finishFade()
{
    auto& e = ctx.engine;
    const int in = am.fadingIn, out = 1 - in;
    e.global().crossfader.store (am.xfTo);
    e.send (CmdType::Pause, out);
    if (am.style == AutomixSettings::BassSwap) { e.params (out).eqLow.store (am.savedLow[out]); e.params (in).eqLow.store (am.savedLow[in]); }
    if (am.style == AutomixSettings::EchoOut)
    {
        auto& p = e.params (out);
        p.fxOn.store (am.savedFxOn); p.fxType.store (am.savedFxType); p.fxMix.store (am.savedFxMix);
    }
    am.glideDeck = amQueue->settings.tempoGlide ? in : -1;
    am.fadingIn = -1;
}

void MainComponent::queueWarningTick()
{
    // aviso antes de que se acabe la cola: en pantalla, en el escritorio (si TornaDJ no está delante) y en el celular
    const auto& set = amQueue->settings;
    if (! am.on || set.warnSongs <= 0) { queueWarned = false; queueWarning.clear(); return; }
    const auto st = amQueue->stats (amPanel->nowLeft);
    const bool low = st.pending <= set.warnSongs || st.seconds <= set.warnMinutes * 60.0;
    if (! low) { queueWarned = false; queueWarning.clear(); return; }
    if (queueWarned) return;
    queueWarned = true;
    const juce::String after = set.whenDone == AutomixSettings::Repeat ? T ("la cola vuelve a empezar")
                             : set.whenDone == AutomixSettings::Similar ? T ("seguirá con canciones parecidas de la biblioteca")
                                                                        : T ("la música se detiene");
    queueWarning = T ("Al automix le quedan ") + juce::String (st.pending) + (st.pending == 1 ? T (" canción (") : T (" canciones ("))
                   + juce::String ((int) std::ceil (st.seconds / 60.0)) + T (" min). Al terminar, ") + after + ".";
    amLog ("aviso: " + queueWarning);
    ctx.notifyDone (queueWarning);
    pushRemoteState();
}

void MainComponent::holdAutomix (const char* source)
{
    if (! am.on) return;
    am.held = true;
    am.heldMask = 0; am.heldStopped = 0;
    for (int d = 0; d < kNumDecks; ++d) if (ctx.engine.state (d).playing.load()) am.heldMask |= 1 << d;
    am.heldAt = juce::Time::getMillisecondCounter();
    if (source != nullptr && *source != 0) amLog (juce::String ("pausa pedida por ") + source);
}

void MainComponent::automixPlayPause (const char* source)
{
    auto& e = ctx.engine;
    const int d = audibleDeck();
    if (d >= 0)
    {
        holdAutomix (source);
        if (am.fadingIn >= 0) finishFade();
        e.send (CmdType::Pause, d);
        return;
    }
    if (am.held) { am.held = false; if (*source != 0) amLog (juce::String ("sigue (pedido por ") + source + ")"); }
    // nada suena: se reanuda el plato que estaba al aire o se enciende el automix
    const int onAir = e.global().crossfader.load() < 0.5f ? 0 : 1;
    if (e.getTrack (onAir) != nullptr && e.state (onAir).position.load() > 0.5) { e.send (CmdType::Play, onAir); return; }
    if (! am.on) setAutomix (true);
}

void MainComponent::automixPrevious()
{
    // pulsado varias veces seguidas reordenaba la cola cada vez (saltaba a otra y volvía): una vez por mezcla
    const auto nowMs = juce::Time::getMillisecondCounter();
    if (am.fadingIn >= 0 || am.mixNow || nowMs - lastPrevious < 4000) return;
    lastPrevious = nowMs;
    auto& e = ctx.engine;
    const int d = audibleDeck();
    if (d >= 0 && e.state (d).position.load() > 5.0) { e.send (CmdType::Seek, d, 0.0); return; }
    // al principio de la canción: vuelve a poner la anterior de la cola
    auto& q = *amQueue;
    if (q.current > 0)
    {
        const int prev = q.current - 1;
        q.items[(size_t) prev].played = q.items[(size_t) prev].finished = false;
        q.items[(size_t) q.current].played = q.items[(size_t) q.current].finished = false;
        q.move (prev, q.current + 1);    // la anterior pasa a ser la siguiente…
        q.move (q.current, q.current + 2); // …seguida de la que sonaba
        am.mixNow = true;
    }
}


void MainComponent::automixTick()
{
    if (! am.on) return;
    auto& e = ctx.engine;
    auto& q = *amQueue;
    const auto& cfg = q.settings;
    auto& xf = e.global().crossfader;
    const double now = e.audioClock();   // las mezclas se miden en tiempo de audio real
    auto playing = [&] (int d) { return e.state (d).playing.load(); };
    auto fresh = [&] (int d) { auto t = e.getTrack (d); return t != nullptr && am.played.count (t->serial) == 0; };
    // lista para sonar: cargada, sin estrenar y sin otra carga en camino (si la cola cambió, se espera a la nueva)
    auto ready = [&] (int d)
    {
        // además, si se pidió otra canción para ese plato, hay que esperar a que sea esa la cargada
        auto t = e.getTrack (d);
        return fresh (d) && ! deckBusy (d)
               && (am.requested[(size_t) d].isEmpty() || (t != nullptr && t->file.getFullPathName() == am.requested[(size_t) d]));
    };
    auto label = [&] (int d) { auto t = e.getTrack (d); return t != nullptr ? t->title : T ("—"); };
    auto loadNext = [&] (int d) -> bool
    {
        if (juce::Time::getMillisecondCounter() - am.lastLoad < 800) return true;
        if (d == am.starting) return true;   // nunca encima de la que se acaba de arrancar
        int n = q.nextIndex();
        if (n < 0) { q.refill(); n = q.nextIndex(); }
        // las dañadas (revisión de salud) se saltan, salvo que dijeras «está bien así»
        // (antes se buscaba con lookup(), que no encuentra la canción si su archivo cambió de fecha o de tamaño
        // —por ejemplo al guardar etiquetas o al intentar repararla—: entonces la dañada sonaba igual)
        for (int guard = 0; n >= 0 && guard < 200; ++guard)
        {
            if (! q.isDamaged (n)) break;
            amLog (T ("se salta (dañada o no permitida a esta hora): ") + juce::File (q.items[(size_t) n].e.path).getFileName());
            q.items[(size_t) n].played = true;
            n = q.nextIndex();
        }
        // nunca la misma canción dos veces seguidas (con la cola en bucle y solo dañadas alrededor, «Limoncito con Ron»
        // sonó 8 veces): se busca otra sana y, si no hay, se traen parecidas de la biblioteca
        auto nowPlaying = [&] (int idx)
        {
            for (int k = 0; k < kNumDecks; ++k)
                if (auto t = e.getTrack (k); t != nullptr && t->file.getFullPathName() == q.items[(size_t) idx].e.path) return true;
            return false;
        };
        if (n >= 0 && nowPlaying (n))
        {
            int alt = -1;
            for (int i = 0; i < (int) q.items.size() && alt < 0; ++i)
                if (! q.items[(size_t) i].played && i != q.current && ! nowPlaying (i) && ! q.isDamaged (i)) alt = i;
            if (alt < 0 && q.addSimilar (10) > 0)
            {
                amLog (T ("solo quedaba la canción que suena (las demás, dañadas): se añaden 10 parecidas de la biblioteca"));
                ctx.notify (T ("El automix se quedó sin canciones sanas: añadí 10 parecidas de tu biblioteca"));
                for (int i = 0; i < (int) q.items.size() && alt < 0; ++i)
                    if (! q.items[(size_t) i].played && i != q.current && ! nowPlaying (i) && ! q.isDamaged (i)) alt = i;
            }
            if (alt < 0) { amLog (T ("no hay otra canción sana para seguir: no se repite la misma")); return false; }
            n = alt;
        }
        if (n < 0) return false;
        const auto path = q.items[(size_t) n].e.path;
        // ya se está cargando: un vídeo de 1080p sin GPU puede tardar; antes se repetía cada 6 s y lo hacía más lento
        if (am.requested[(size_t) d] == path
            && (deckBusy (d) || juce::Time::getMillisecondCounter() - am.lastLoad < 45000)) return true;
        // nunca la misma canción en los dos platos (eso hacía que el automix «saltara» de plato en plato)
        const int od = 1 - d;
        if (auto ot = e.getTrack (od); (ot != nullptr && ot->file.getFullPathName() == path && am.played.count (ot->serial) == 0)
                                       || (deckBusy (od) && am.requested[(size_t) od] == path)) return true;
        am.lastLoad = juce::Time::getMillisecondCounter();
        am.requested[(size_t) d] = path;
        if (! canLoad (path)) { q.items[(size_t) n].played = true; q.changed(); return true; }   // borrada, o del CD que ya se sacó
        amLog ("cargar en " + juce::String (deckLetter (d)) + ": " + juce::File (path).getFileName());
        loadFile (d, juce::File (path));
        preAnalyzeQueue();
        return true;
    };
    auto startTrack = [&] (int d)
    {
        auto t = e.getTrack (d);
        amLog ("empieza en " + juce::String (deckLetter (d)) + ": " + t->file.getFileName());
        am.played.insert (t->serial);
        q.markPlaying (t->file);
        if (ctx.mixIn[(size_t) d] >= 0) e.send (CmdType::Seek, d, ctx.mixIn[(size_t) d]);   // marca ENTRA puesta a mano
        else if (cfg.skipSilence) { const double s0 = soundBoundary (*t, false); if (s0 > 0.2 && e.state (d).position.load() < s0) e.send (CmdType::Seek, d, s0); }
    };

    // tras un fundido, el tempo vuelve poco a poco a la velocidad original (±0,4 % por segundo)
    if (am.glideDeck >= 0 && am.fadingIn < 0)
    {
        auto& p = e.params (am.glideDeck).pitch;
        const float v = p.load(), stepPct = 0.4f / 60.0f;
        if (std::abs (v) <= stepPct) { p.store (0.0f); am.glideDeck = -1; }
        else p.store (v - std::copysign (stepPct, v));
    }

    if (am.fadingIn >= 0)   // mezcla en curso
    {
        const int in = am.fadingIn, out = 1 - in;
        const double t = (now - am.fadeStart) / am.fadeLen;
        if (t >= 1.0) { amLog ("fin de la mezcla"); finishFade(); return; }
        double k = t * t * (3 - 2 * t);
        if (am.style == AutomixSettings::EchoOut) k = juce::jmin (1.0, t * 2.2);   // la salida con eco se va antes
        xf.store (am.xfFrom + (am.xfTo - am.xfFrom) * (float) k);
        if (am.style == AutomixSettings::BassSwap && ! am.bassSwapped && t >= 0.5)
        {
            // a mitad de la mezcla los graves pasan de una canción a la otra
            e.params (out).eqLow.store (-1.0f);
            e.params (in).eqLow.store (am.savedLow[in]);
            am.bassSwapped = true;
        }
        return;
    }

    // registro: cualquier play/pausa de un plato (también los que hagas tú a mano)
    for (int d = 0; d < kNumDecks; ++d)
        if (playing (d) != am.lastPlaying[d])
        {
            am.lastPlaying[d] = playing (d);
            amLog (juce::String ("plato ") + juce::String (deckLetter (d)) + (playing (d) ? " suena" : " parado") + " en " + juce::String (e.state (d).position.load(), 1)
                   + " s de " + juce::String (e.state (d).duration.load(), 1) + " (" + label (d) + ")");
        }

    // PLAY recién dado: hasta que el motor lo confirme, ese plato cuenta como «sonando».
    // (Antes, en ese instante el automix veía «nada suena» y cargaba la siguiente ENCIMA de la que
    // acababa de arrancar: la primera canción de la cola se perdía y a veces también la segunda.)
    if (am.starting >= 0)
    {
        if (playing (am.starting) || e.getTrack (am.starting) == nullptr
            || juce::Time::getMillisecondCounter() - am.startingAt > 5000) am.starting = -1;
        else return;
    }
    const int active = audibleDeck();
    if (am.held)
    {
        for (int d = 0; d < kNumDecks; ++d)
            if ((am.heldMask >> d & 1) && ! playing (d)) am.heldStopped |= 1 << d;
        if (active < 0) { am.status = T ("En pausa: pulsa espacio o ⏯ para seguir"); return; }   // pausa a propósito
        // un plato suena estando en pausa: ¿alguien le dio PLAY, o el motor todavía no ha aplicado la pausa?
        // (al quitar el HDMI el motor tardó y el automix anulaba la pausa y arrancaba otra canción)
        const bool pendingPause = (am.heldMask >> active & 1) && ! (am.heldStopped >> active & 1);
        if (pendingPause)
        {
            if (juce::Time::getMillisecondCounter() - am.heldAt > 3000)
            {
                ctx.engine.send (CmdType::Pause, active);   // la pausa se perdió (el sonido estaba cambiando de salida): se repite
                am.heldAt = juce::Time::getMillisecondCounter();
                amLog (T ("la pausa no se aplicó a tiempo: se repite"));
            }
            return;
        }
        am.held = false;
        amLog ("sigue: alguien le dio PLAY a un plato");
    }
    if (active < 0)
    {
        // nada suena: arranca la siguiente en el plato que tenga lista
        for (int d = 0; d < kNumDecks; ++d)
            if (ready (d))
            {
                amLog (T ("nada suena: se arranca la preparada en ") + juce::String (deckLetter (d)));
                xf.store (d == 0 ? 0.0f : 1.0f);
                startTrack (d);
                // TORNADJ_DEMO_PLAYLAG=ms simula un motor de audio lento en confirmar el PLAY (pruebas)
                static const int lag = juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_PLAYLAG", "0").getIntValue();
                if (lag > 0) { auto* eng = &e; juce::Timer::callAfterDelay (lag, [eng, d] { eng->send (CmdType::Play, d); }); }
                else e.send (CmdType::Play, d);
                am.starting = d; am.startingAt = juce::Time::getMillisecondCounter();
                return;
            }
        if (deckBusy (0) || deckBusy (1)) return;
        if (! loadNext (0))
        {
            setAutomix (false);
            notify (T ("Automix terminado: no quedan canciones en la cola"));
        }
        return;
    }
    const int other = 1 - active;
    if (am.played.count (e.getTrack (active)->serial) == 0) startTrack (active);
    // la siguiente se carga en cuanto el otro plato queda libre (no al final): así nunca llega tarde
    if (! fresh (other) && ! playing (other) && ! deckBusy (other)) loadNext (other);
    auto& st = e.state (active);
    auto tr = e.getTrack (active);
    const double tempo = juce::jmax (0.05, st.tempo.load());
    const double endAt = cfg.skipSilence ? soundBoundary (*tr, true) : st.duration.load();
    const double remaining = (endAt - st.position.load()) / tempo;
    const double bpm = st.bpm.load() * tempo;
    const double obpm = e.state (other).bpm.load();
    bool compatible = false;
    if (bpm > 0 && obpm > 0)
        for (double kk : { 0.5, 1.0, 2.0 }) compatible = compatible || std::abs (obpm * kk / bpm - 1.0) <= 0.08;
    const double manualLen = cfg.mixLengthFor (bpm);
    double fadeUsed = manualLen > 0 ? manualLen : (compatible && bpm > 0 ? 16.0 * 60.0 / bpm : 6.0);
    const bool asYou = cfg.style == AutomixSettings::Learned && learned.ready();
    if (asYou) fadeUsed = learned.medianDuration();
    if (cfg.style == AutomixSettings::Cut) fadeUsed = 0.05;
    // «Dejar que la canción termine»: mezcla corta, pegada al final real
    if (cfg.letFinish && manualLen <= 0 && ! asYou) fadeUsed = juce::jmin (fadeUsed, 4.0);
    // cuándo empieza la mezcla: en la marca SALE si la pusiste; si no, lo justo para terminar con el final de la canción
    const double outMark = ctx.mixOut[(size_t) active];
    double timeToMix = outMark >= 0 && outMark < endAt ? (outMark - st.position.load()) / tempo
                     : (asYou ? remaining - juce::jmax (fadeUsed, learned.medianStart()) : remaining - fadeUsed);
    // «en frase»: la mezcla empieza al comenzar el outro o en un cambio de frase (8 compases), como un DJ
    bool phraseAligned = false;
    if (cfg.phraseMix && ! cfg.letFinish && outMark < 0 && ! asYou && manualLen <= 0 && compatible && cfg.style != AutomixSettings::Cut && st.bpm.load() > 0)
    {
        const double pm = structure::phraseMixStart (tr->analysis.sections, st.bpm.load(), st.firstBeat.load(), endAt, fadeUsed * tempo);
        if (pm > st.position.load() + 0.05)
        {
            const double t = (pm - st.position.load()) / tempo;
            // como mucho 16 tiempos (y nunca más de 10 s) antes de lo normal: antes llegaba a 20-34 s
            // y se sentía como si cortara la canción (baladas, vallenato, BPM dudosos)
            const double earliest = juce::jmin (10.0, 16.0 * 60.0 / juce::jmax (1.0, bpm));
            if (t >= timeToMix - earliest)
            {
                timeToMix = t;
                phraseAligned = true;
                // la mezcla dura hasta el final de la que sale, pero como mucho 16 tiempos o 14 s
                const double cap = juce::jmax (fadeUsed, juce::jmin (14.0, 16.0 * 60.0 / juce::jmax (1.0, bpm)));
                fadeUsed = juce::jlimit (fadeUsed, cap, (endAt - pm) / tempo);
            }
        }
    }
    // si cambiaste el orden de la cola (o quitaste la siguiente), se cambia la canción preparada,
    // siempre que quede tiempo para cargarla antes de la mezcla
    if (fresh (other) && ! playing (other) && ! deckBusy (other) && (am.forceNext || (! am.mixNow && timeToMix > 12.0)))
    {
        const int n = q.nextIndex();
        const auto loaded = e.getTrack (other)->file.getFullPathName();
        if (n >= 0 && q.items[(size_t) n].e.path != loaded && am.requested[(size_t) other] != q.items[(size_t) n].e.path)
        {
            amLog (T ("la cola cambió: se prepara otra siguiente"));
            am.forceNext = false;
            am.lastLoad = 0;
            am.requested[(size_t) other].clear();
            loadNext (other);
        }
    }
    const int nextIdx = q.nextIndex();
    am.status = T ("Sonando: ") + label (active) + T ("  ·  luego: ")
                + (fresh (other) ? label (other) : (nextIdx >= 0 ? q.items[(size_t) nextIdx].e.title : T ("—")))
                + (deckBusy (other) ? T (" (cargando…)") : juce::String());
    if ((timeToMix <= 0.3 || am.mixNow) && ready (other))
    {
        const bool forced = am.mixNow;
        am.mixNow = false;
        am.forceNext = false;
        am.style = cfg.style;
        am.bassSwapped = false;
        startTrack (other);
        am.glideDeck = -1;
        e.params (other).pitch.store (0.0f);
        if (phraseAligned)
            if (auto in = e.getTrack (other); in != nullptr && in->analysis.bpm > 0)
            {
                // la que entra empieza en un comienzo de compás: las frases de las dos quedan alineadas
                const double from = e.state (other).position.load();
                const double db = structure::nextDownbeat (in->analysis.bpm, e.state (other).firstBeat.load(), from);
                if (db - from < 4.0 * 60.0 / in->analysis.bpm) e.send (CmdType::Seek, other, db);
                amLog ("  en frase: sale en " + juce::String (st.position.load(), 2) + " s, entra en " + juce::String (db, 2) + " s");
            }
        e.send (CmdType::Play, other);
        if (compatible && cfg.style != AutomixSettings::FadeNoSync && cfg.style != AutomixSettings::Cut) e.send (CmdType::Sync, other);
        am.savedLow[0] = e.params (0).eqLow.load(); am.savedLow[1] = e.params (1).eqLow.load();
        if (am.style == AutomixSettings::Learned) am.style = learned.ready() && learned.usesBassCut() ? AutomixSettings::BassSwap : AutomixSettings::FadeSync;
        if (am.style == AutomixSettings::BassSwap) e.params (other).eqLow.store (-1.0f);
        if (am.style == AutomixSettings::EchoOut)
        {
            auto& p = e.params (active);
            am.savedFxOn = p.fxOn.load(); am.savedFxType = p.fxType.load(); am.savedFxMix = p.fxMix.load();
            p.fxType.store ((int) FxType::Echo); p.fxMix.store (0.6f); p.fxOn.store (true);
        }
        am.fadingIn = other;
        am.fadeStart = now;
        am.fadeLen = juce::jmax (0.05, juce::jmin (fadeUsed, juce::jmax (2.0, remaining)));
        amLog ("  detalle: pos " + juce::String (st.position.load(), 2) + " fin-sonido " + juce::String (endAt, 2) + " duración " + juce::String (st.duration.load(), 2)
               + " tempo " + juce::String (tempo, 3) + " bpm " + juce::String (bpm, 1) + "/" + juce::String (obpm, 1) + " mezcla " + juce::String (fadeUsed, 1)
               + " forzada " + juce::String (forced ? 1 : 0) + " estilo " + juce::String (cfg.style));
        if (forced) am.fadeLen = juce::jmax (0.05, juce::jmin (juce::jmin (fadeUsed, 3.0), juce::jmax (2.0, remaining)));   // saltar: mezcla corta
        am.xfFrom = xf.load();
        am.xfTo = other == 0 ? 0.0f : 1.0f;
        amLog ("mezcla " + juce::String (forced ? "forzada" : "normal") + " de " + juce::String (deckLetter (active)) + " a "
               + juce::String (deckLetter (other)) + ": quedan " + juce::String (remaining, 1) + " s, dura " + juce::String (am.fadeLen, 1)
               + " s, pos " + juce::String (st.position.load(), 1) + "/" + juce::String (endAt, 1));
    }
    else if (am.mixNow && ! ready (other)) am.status = T ("Esperando a que cargue la siguiente…");
}

void MainComponent::persistCues()
{
    for (int d = 0; d < kNumDecks; ++d)
    {
        auto& st = ctx.engine.state (d);
        const int v = st.cuesVersion.load();
        if (v == lastCuesVersion[(size_t) d]) continue;
        lastCuesVersion[(size_t) d] = v;
        auto t = ctx.engine.getTrack (d);
        if (t == nullptr) continue;
        TrackCues c;
        c.cue = st.cue.load();
        for (int i = 0; i < kNumHotcues; ++i) c.hotcues[(size_t) i] = st.hotcues[(size_t) i].load();
        ctx.library.storeCues (t->file, c);
        if (st.gridVariable.load() && t->analysis.beats.size() >= 2)
        {
            // rejilla variable: se guardan los golpes con el corrimiento manual y el compás elegido
            auto b = t->analysis.beats;
            const double sh = st.gridShift.load();
            for (auto& x : b) x += sh;
            ctx.library.storeVariableGrid (t->file, std::move (b), st.gridBar.load());
        }
        else if (st.bpm.load() > 0)
        {
            ctx.library.storeBeatgrid (t->file, st.bpm.load(), st.firstBeat.load());
            if (! t->analysis.beats.empty()) ctx.library.storeVariableGrid (t->file, {}, 0);   // se fijó a un tempo
            library.updateBeatgrid (t->file, st.bpm.load());
        }
    }
}

// ===================================================================================== modo bar: bloqueo
namespace
{
juce::String pinHash (const juce::String& pin)
{
    juce::uint64 h = 1469598103934665603ULL;
    for (auto c : ("tornadj-bar:" + pin)) { h ^= (juce::uint64) c; h *= 1099511628211ULL; }
    return juce::String::toHexString ((juce::int64) h);
}

class LockOverlay : public juce::Component
{
public:
    LockOverlay (MainComponent& o, AppContext& c) : owner (o), ctx (c)
    {
        for (int i = 0; i < 12; ++i)
        {
            auto* b = keys.add (new juce::TextButton (i < 9 ? juce::String (i + 1) : i == 9 ? T ("Borrar") : i == 10 ? "0" : T ("Abrir")));
            b->onClick = [this, i]
            {
                if (i == 9) pin = pin.dropLastCharacters (1);
                else if (i == 11) tryUnlock();
                else if (pin.length() < 12) pin << (i == 10 ? "0" : juce::String (i + 1));
                repaint();
            };
            addAndMakeVisible (b);
        }
        setAccent (*keys[11], colours::loop);
        setWantsKeyboardFocus (true);
        setInterceptsMouseClicks (true, true);
    }
    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::bg.withAlpha (0.93f));
        auto r = getLocalBounds().withSizeKeepingCentre (380, 470);
        g.setColour (colours::panel); g.fillRoundedRectangle (r.toFloat(), 12.0f);
        g.setColour (colours::text); g.setFont (uiFont (22.0f, true));
        g.drawText (T ("TornaDJ está bloqueado"), r.removeFromTop (60), juce::Justification::centred);
        g.setFont (uiFont (14.0f)); g.setColour (colours::dim);
        g.drawFittedText (T ("La música sigue sonando. Escribe la clave para usarlo."), r.removeFromTop (40).reduced (20, 0), juce::Justification::centred, 2);
        auto box = r.removeFromTop (50).reduced (60, 6);
        g.setColour (colours::well); g.fillRoundedRectangle (box.toFloat(), 6.0f);
        g.setColour (wrong ? colours::rec : colours::text); g.setFont (uiFont (26.0f, true));
        g.drawText (wrong ? T ("Clave equivocada") : juce::String::repeatedString (juce::String::fromUTF8 ("●"), pin.length()), box, juce::Justification::centred);
        g.setFont (uiFont (12.0f)); g.setColour (colours::dim);
        g.drawText (T ("¿Olvidaste la clave? Escribe el código de recuperación que te dio TornaDJ."), getLocalBounds().withSizeKeepingCentre (380, 470).removeFromBottom (30), juce::Justification::centred);
    }
    void resized() override
    {
        auto r = getLocalBounds().withSizeKeepingCentre (380, 470);
        r.removeFromTop (160); r.removeFromBottom (40); r = r.reduced (60, 0);
        const int w = r.getWidth() / 3, h = r.getHeight() / 4;
        for (int i = 0; i < 12; ++i) keys[i]->setBounds (r.getX() + (i % 3) * w + 3, r.getY() + (i / 3) * h + 3, w - 6, h - 6);
    }
    bool keyPressed (const juce::KeyPress& k) override
    {
        const auto ch = k.getTextCharacter();
        if (ch >= '0' && ch <= '9') { if (pin.length() < 12) pin << juce::String::charToString (ch); wrong = false; repaint(); }
        else if (juce::CharacterFunctions::isLetter (ch)) { if (pin.length() < 12) pin << juce::String::charToString (juce::CharacterFunctions::toUpperCase (ch)); repaint(); }
        else if (k == juce::KeyPress::backspaceKey) { pin = pin.dropLastCharacters (1); repaint(); }
        else if (k == juce::KeyPress::returnKey) tryUnlock();
        return true;   // ningún atajo de TornaDJ funciona bloqueado
    }
    void mouseDown (const juce::MouseEvent&) override { grabKeyboardFocus(); }

private:
    void tryUnlock()
    {
        auto* s = ctx.props.getUserSettings();
        if (pinHash (pin) == s->getValue ("lockPin") || pinHash (pin.toUpperCase()) == s->getValue ("lockRecovery"))
        {
            pin.clear();
            juce::MessageManager::callAsync ([o = &owner] { o->unlock(); });
            return;
        }
        pin.clear(); wrong = true; repaint();
        juce::Timer::callAfterDelay (1500, [safe = juce::Component::SafePointer<LockOverlay> (this)] { if (safe != nullptr) { safe->wrong = false; safe->repaint(); } });
    }
    MainComponent& owner;
    AppContext& ctx;
    juce::OwnedArray<juce::TextButton> keys;
    juce::String pin;
    bool wrong = false;
};
} // namespace

void MainComponent::setupLock()
{
    ctx.lockApp = [this]
    {
        auto* s = ctx.props.getUserSettings();
        if (s->getValue ("lockPin").isEmpty())
        {
            // primera vez: elegir la clave y anotar el código de recuperación
            auto* w = new juce::AlertWindow (T ("Bloquear TornaDJ con clave (modo bar)"),
                T ("Con TornaDJ bloqueado la música sigue sonando, pero nadie puede tocar nada (ni cerrarlo) sin la clave. Elige una clave de 4 a 8 números."),
                juce::MessageBoxIconType::NoIcon);
            w->addTextEditor ("p1", {}, T ("Clave"), true);
            w->addTextEditor ("p2", {}, T ("Repite la clave"), true);
            w->addButton (T ("Guardar y bloquear"), 1, juce::KeyPress (juce::KeyPress::returnKey));
            w->addButton (T ("Cancelar"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
            juce::Component::SafePointer<MainComponent> safe (this);
            w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w] (int r)
            {
                if (safe == nullptr || r == 0) return;
                const auto p1 = w->getTextEditorContents ("p1").trim(), p2 = w->getTextEditorContents ("p2").trim();
                if (p1 != p2 || p1.length() < 4 || p1.length() > 8 || ! p1.containsOnly ("0123456789")) { safe->notify (T ("La clave debe tener de 4 a 8 números y escribirse igual las dos veces")); return; }
                juce::String code;
                auto& rnd = juce::Random::getSystemRandom();
                const char* abc = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
                for (int i = 0; i < 8; ++i) code << juce::String::charToString ((juce::juce_wchar) abc[rnd.nextInt (32)]);
                auto* us = safe->ctx.props.getUserSettings();
                us->setValue ("lockPin", pinHash (p1));
                us->setValue ("lockRecovery", pinHash (code));
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, T ("Anota tu código de recuperación"),
                    T ("Si olvidas la clave, este código también desbloquea TornaDJ:\n\n") + code + T ("\n\nGuárdalo en un lugar seguro (no lo dejes junto al computador). Para cambiar la clave: AJUSTES ▾ › Cambiar la clave del bloqueo."));
                safe->lockNow();
            }), true);
            return;
        }
        lockNow();
    };
    if (ctx.props.getUserSettings()->getBoolValue ("locked", false))
        juce::Timer::callAfterDelay (500, [safe = juce::Component::SafePointer<MainComponent> (this)] { if (safe != nullptr) safe->lockNow(); });
}

void MainComponent::lockNow()
{
    if (lockOverlay != nullptr) return;
    // las demás ventanas se esconden (la música y el automix siguen)
    for (int i = juce::Desktop::getInstance().getNumComponents(); --i >= 0;)
        if (auto* c = juce::Desktop::getInstance().getComponent (i); c != nullptr && c != getTopLevelComponent() && c->isVisible() && dynamic_cast<juce::ResizableWindow*> (c) != nullptr)
            c->setVisible (false);
    lockOverlay = std::make_unique<LockOverlay> (*this, ctx);
    addAndMakeVisible (*lockOverlay);
    lockOverlay->setBounds (getLocalBounds());
    lockOverlay->toFront (true);
    lockOverlay->grabKeyboardFocus();
    ctx.props.getUserSettings()->setValue ("locked", true);
}

void MainComponent::unlock()
{
    lockOverlay.reset();
    ctx.props.getUserSettings()->setValue ("locked", false);
    notify (T ("Desbloqueado"));
}

void MainComponent::applyToneCurve (int deck, TrackData::Ptr t)
{
    if (deck < 0 || deck >= kNumDecks) return;
    auto& p = ctx.engine.params (deck);
    tone::Bands corr {};
    juce::String name;
    if (t != nullptr && curveBook != nullptr)
    {
        LibEntry e;
        if (! ctx.library.lookupFast (t->file.getFullPathName(), e)) { e.path = t->file.getFullPathName(); }
        e.analysis = t->analysis;
        corr = curveBook->correctionFor (e, &name);
    }
    for (int k = 0; k < tone::kBands; ++k) p.matchBandDb[(size_t) k].store (corr[(size_t) k]);
    if (deck < 4) toneCurveName[deck] = name;
}

void MainComponent::cdChanged()
{
    if (cdPlayer == nullptr) return;
    const auto d = cdPlayer->disc();
    library.cdChanged();
    if (! d.present()) { cdAnnounced.clear(); return; }
    // solo llegaron los nombres: no se vuelve a avisar. Si antes no se pudo leer y ahora sí, se avisa de nuevo.
    const auto announceKey = d.signature + (d.note.isNotEmpty() ? "|nota" : "");
    if (cdAnnounced == announceKey) return;
    cdAnnounced = announceKey;
    if (d.note.isNotEmpty()) { notify (d.note); return; }
    const bool audio = d.kind == cdsource::Disc::Kind::Audio;
    if (audio) notify (T ("CD de audio en la unidad (") + juce::String ((int) d.tracks.size()) + T (" pistas): está en la biblioteca, en «CD». Cada pista se lee al cargarla."));
    else       notify (T ("Disco de datos «") + d.label + T ("» en la unidad: sus canciones están en la biblioteca, en «CD»."));
    if (demoMode || (ripWindow != nullptr && ripWindow->isVisible())) return;   // ya se está pasando un CD a música
    // ¿qué hacer con él? (AJUSTES: clic derecho en «CD» › Al meter un CD)
    const int action = ctx.props.getUserSettings()->getIntValue ("cdAction", 0);
    if (action == 1) { library.showCd(); return; }
    if (action == 2) { copyCdToLibrary(); return; }
    askCdAction();
}

void MainComponent::askLeveling()
{
    auto* us = ctx.props.getUserSettings();
    if (us->getBoolValue ("levelAsked", false)) return;
    auto* w = new juce::AlertWindow (T ("¿Cómo quieres que suene tu música?"),
        T ("TornaDJ puede ayudar a que tu música suene pareja. Nada de esto cambia tus archivos, solo lo que sale por los parlantes. "
           "Se puede cambiar cuando quieras en AJUSTES ▾ › Ajustes › Lo que TornaDJ hace solo.\n\n"
           "Volumen automático: todas las canciones suenan igual de fuertes (recomendado).\n"
           "Sonido parejo: si una canción tiene muchos más graves o agudos que las de su género, se los corrige un poco (nunca más de 4 dB). "
           "Apágalo si prefieres que cada canción suene exactamente como su archivo."), juce::MessageBoxIconType::QuestionIcon);
    auto* a = new juce::ToggleButton (T ("Volumen automático"));
    auto* t = new juce::ToggleButton (T ("Sonido parejo por género"));
    a->setToggleState (us->getBoolValue ("autoGain", true), juce::dontSendNotification);
    t->setToggleState (us->getBoolValue ("toneMatch", true), juce::dontSendNotification);
    for (auto* b : { a, t }) { b->setName ({}); b->setSize (380, 26); w->addCustomComponent (b); }   // sin nombre: si no, sale escrito dos veces
    w->addButton (T ("Guardar"), 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton (T ("Preguntar más tarde"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
    juce::Component::SafePointer<MainComponent> safe (this);
    w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w, a, t] (int r)
    {
        const bool autoGain = a->getToggleState(), tone = t->getToggleState();
        w->removeCustomComponent (1); w->removeCustomComponent (0);
        delete a; delete t;
        if (safe == nullptr || r != 1) return;
        auto* s = safe->ctx.props.getUserSettings();
        s->setValue ("autoGain", autoGain);
        s->setValue ("toneMatch", tone);
        s->setValue ("levelAsked", true);
        applySavedSettings (safe->ctx);
        if (safe->ctx.curvesChanged) safe->ctx.curvesChanged();
        { const bool d = safe->profileDirty; safe->resetProfileBaseline(); safe->profileDirty = d; }   // es configuración inicial, no un «cambio» que ofrecer guardar
        safe->notify (T ("Guardado: volumen automático ") + (autoGain ? T ("encendido") : T ("apagado")) + T (" · sonido parejo ") + (tone ? T ("encendido") : T ("apagado")));
    }), true);
}

void MainComponent::copyCdToLibrary()
{
    if (cdPlayer == nullptr) return;
    const auto d = cdPlayer->disc();
    if (d.kind == cdsource::Disc::Kind::Audio)
    {
        ctx.openRipCd();   // pasar el CD a música: lee el disco, busca los nombres y lo guarda en FLAC o MP3
        if (ripWindow != nullptr) ripWindow->readDisc();
    }
    else if (d.kind == cdsource::Disc::Kind::Data) library.copyDataCd();
}

void MainComponent::askCdAction()
{
    if (cdPlayer == nullptr) return;
    const auto d = cdPlayer->disc();
    const bool audio = d.kind == cdsource::Disc::Kind::Audio;
    const juce::String what = audio ? T ("un CD de audio (") + juce::String ((int) d.tracks.size()) + T (" pistas)")
                                    : T ("un disco de datos («") + d.label + T ("»)");
    const juce::String msg = T ("Se detectó ") + what + T (".\n\n")
        + (audio ? T ("«Copiar a mi biblioteca» lo pasa a tu disco duro en FLAC o MP3 con los nombres de las canciones (Pasar un CD a música). ")
                 : T ("«Copiar a mi biblioteca» copia sus canciones a Música/") + cdrip::safeName (d.label.isNotEmpty() ? d.label : juce::String ("CD")) + T (" y las añade. "))
        + T ("«Solo reproducir» las deja en la biblioteca, en «CD», mientras el disco esté en la unidad: no se copia nada")
        + (audio ? T (" (cada pista se lee del disco al cargarla, unos segundos).") : T ("."));
    auto* w = new juce::AlertWindow (T ("CD en la unidad"), msg, juce::MessageBoxIconType::QuestionIcon);
    auto* always = new juce::ToggleButton (T ("Hacer siempre esto al meter un CD"));
    always->setName ({});   // la ventana de aviso escribe el nombre del control encima: salía el texto dos veces
    always->setSize (360, 26);
    w->addCustomComponent (always);
    w->addButton (T ("Copiar a mi biblioteca"), 2);
    w->addButton (T ("Solo reproducir"), 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton (T ("Ahora no"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
    juce::Component::SafePointer<MainComponent> safe (this);
    const auto sig = d.signature;
    w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w, always, sig] (int r)
    {
        const bool remember = always->getToggleState();
        w->removeCustomComponent (0);   // es nuestro: se borra aquí
        delete always;
        if (safe == nullptr || safe->cdPlayer == nullptr || safe->cdPlayer->disc().signature != sig) return;   // ya sacaron el disco
        if (remember && r != 0) safe->ctx.props.getUserSettings()->setValue ("cdAction", r);
        if (r == 1) safe->library.showCd();
        if (r == 2) safe->copyCdToLibrary();
        if (remember && r != 0) safe->notify (T ("Hecho. Para que vuelva a preguntar: clic derecho en «CD», en la biblioteca › Al meter un CD"));
    }), true);
}

void MainComponent::loadFile (int deck, const juce::File& file)
{
    if (ctx.engine.state (deck).playing.load())
    {
        notify (T ("El plato ") + juce::String (deckLetter (deck)) + T (" está sonando: páusalo antes de cargar otra canción"));
        return;
    }
    if (cdWanted[(size_t) deck].isNotEmpty() && cdWanted[(size_t) deck] != file.getFullPathName() && cdPlayer != nullptr)
        cdPlayer->forget (juce::File (cdWanted[(size_t) deck]));
    cdWanted[(size_t) deck] = {};
    cdReading[(size_t) deck] = false;
    if (! file.existsAsFile() && cdsource::isCdTrackPath (file.getFullPathName()) && cdPlayer != nullptr)
    {
        // pista de un CD de audio: primero se lee del disco (unos segundos) y después se carga como cualquier canción
        if (! cdPlayer->canProvide (file)) { notify (T ("Ese CD ya no está en la unidad")); return; }
        LibEntry e;
        const auto name = ctx.library.lookupFast (file.getFullPathName(), e) && e.title.isNotEmpty() ? e.title : file.getFileNameWithoutExtension();
        cdWanted[(size_t) deck] = file.getFullPathName();
        cdReading[(size_t) deck] = true;
        decks[(size_t) deck]->setLoadingText (T ("Leyendo «") + name + T ("» del CD…"));
        juce::Component::SafePointer<MainComponent> safe (this);
        const auto path = file.getFullPathName();
        cdPlayer->request (file,
            [safe, deck, path, name] (float f)
            {
                if (safe != nullptr && safe->cdWanted[(size_t) deck] == path)
                    safe->decks[(size_t) deck]->setLoadingText (T ("Leyendo «") + name + T ("» del CD… ") + juce::String (juce::roundToInt (f * 100)) + " %");
            },
            [safe, deck, path, name] (bool ok, const juce::String& err)
            {
                if (safe == nullptr || safe->cdWanted[(size_t) deck] != path) return;   // ya se pidió otra para ese plato
                safe->cdReading[(size_t) deck] = false;
                safe->cdWanted[(size_t) deck] = {};
                if (! ok)
                {
                    safe->decks[(size_t) deck]->setLoadingText ({});
                    safe->notify (T ("No se pudo leer «") + name + T ("» del CD: ") + err);
                    return;
                }
                if (err.isNotEmpty()) safe->notify (T ("«") + name + T ("»: ") + err);
                safe->loadFile (deck, juce::File (path));
            });
        return;
    }
    if (! file.existsAsFile())
    {
        notify (file.getFileName().containsChar ((juce::juce_wchar) 0xFFFD)
                    ? T ("El nombre de este archivo usa la codificación antigua de Windows: Biblioteca › Herramientas › Reparar nombres")
                    : T ("No se encuentra el archivo (¿se movió o se borró?)"));
        return;
    }
    persistCues();
    pendingClip[(size_t) deck] = new video::Clip (file);
    videoDecoder.request (pendingClip[(size_t) deck]);
    decks[(size_t) deck]->setLoadingText (T ("Cargando y analizando «") + file.getFileNameWithoutExtension() + T ("»…"));
    if (watchdog != nullptr) watchdog->setContext (T ("cargar «") + file.getFileName() + T ("» en el plato ") + juce::String (deckLetter (deck)));
    loader.load (deck, file);
}

void MainComponent::openManual()
{
    // el manual va dentro del programa: se extrae (si hace falta) y se abre en el navegador
    const auto dir = Library::dataDirectory().getChildFile ("manual-" TORNADJ_VERSION);
    if (! dir.getChildFile ("index.html").existsAsFile())
    {
        dir.createDirectory();
        for (int i = 0; i < BinaryData::namedResourceListSize; ++i)
        {
            const juce::String orig (BinaryData::originalFilenames[i]);
            if (! orig.startsWith ("manual")) continue;
            int size = 0;
            if (const auto* data = BinaryData::getNamedResource (BinaryData::namedResourceList[i], size))
                dir.getChildFile (orig == "manual.html" ? juce::String ("index.html") : orig).replaceWithData (data, (size_t) size);
        }
    }
    const auto index = dir.getChildFile ("index.html");
   #if JUCE_WINDOWS
    // en Windows, el manual en PDF que trae el instalador (con índice y marcadores); si no está, el HTML
    const auto pdf = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getSiblingFile ("Manual-TornaDJ.pdf");
    if (index.existsAsFile() && openExternal (index.getFullPathName()))
        notify (T ("El manual se abrió en el navegador (si no lo ves, pulsa Alt+Tab)"));
    else if (pdf.existsAsFile() && openExternal (pdf.getFullPathName()))
        notify (T ("El manual se abrió (si no lo ves, pulsa Alt+Tab)"));
    else
        notify (T ("No se pudo abrir el manual. Está en: ") + index.getFullPathName());
   #else
    if (! index.existsAsFile() || ! juce::URL (index).launchInDefaultBrowser())
        notify (T ("No se pudo abrir el navegador. El manual está en: ") + index.getFullPathName());
   #endif
}

void MainComponent::openPerformanceLog()
{
    if (watchdog == nullptr) return;
    const auto f = watchdog->file();
    if (! f.existsAsFile()) { notify (T ("Aún no hay nada anotado en el registro de rendimiento")); return; }
    // se abre con el editor de texto del sistema; si no hay, se muestra la carpeta
    if (! openExternal (f.getFullPathName())) f.revealToUser();
    notify (T ("Registro de rendimiento: ") + juce::String (watchdog->stallsSeen()) + T (" bloqueo(s) en esta sesión. Si algo va mal, mándalo junto con tu informe."));
}

void MainComponent::notify (const juce::String& message)
{
    ctx.notices.add (message);
    if (demoMode) std::cout << "aviso: " << message << std::endl;   // pruebas automáticas
    toast->show (message);
    toast->toFront (false);
}

void MainComponent::notifyImportant (const juce::String& message)
{
    ctx.notices.add (message);
    if (demoMode) std::cout << "aviso importante: " << message << std::endl;
    toast->show (message, true);
    toast->toFront (false);
}

void MainComponent::writeTracklist (const juce::File& rec)
{
    if (recMarks.empty()) return;
    auto stamp = [] (double s)
    {
        const int t = (int) s, h = t / 3600, m = (t / 60) % 60, sec = t % 60;
        return (h > 0 ? juce::String (h) + ":" + juce::String (m).paddedLeft ('0', 2) : juce::String (m)) + ":" + juce::String (sec).paddedLeft ('0', 2);
    };
    // YouTube convierte estas líneas en capítulos si la primera empieza en 0:00
    juce::String txt, cue;
    txt << "0:00 " << (recMarks.front().at > 1.0 ? T ("Intro") + juce::String ("\n") + stamp (recMarks.front().at) + " " : juce::String());
    for (size_t i = 0; i < recMarks.size(); ++i)
    {
        const auto& m = recMarks[i];
        const auto name = (m.artist.isNotEmpty() ? m.artist + " - " : juce::String()) + m.title;
        if (i == 0) txt << name << "\n"; else txt << stamp (m.at) << " " << name << "\n";
    }
    cue << "TITLE \"" << rec.getFileNameWithoutExtension() << "\"\nFILE \"" << rec.getFileName() << "\" WAVE\n";
    for (size_t i = 0; i < recMarks.size(); ++i)
    {
        const auto& m = recMarks[i];
        const int frames = (int) std::lround (m.at * 75.0);
        cue << juce::String::formatted ("  TRACK %02d AUDIO\n", (int) i + 1)
            << "    TITLE \"" << m.title.replace ("\"", "'") << "\"\n    PERFORMER \"" << m.artist.replace ("\"", "'") << "\"\n"
            << juce::String::formatted ("    INDEX 01 %02d:%02d:%02d\n", frames / 75 / 60, (frames / 75) % 60, frames % 75);
    }
    rec.withFileExtension ("txt").replaceWithText (txt);
    rec.withFileExtension ("cue").replaceWithText (cue);
}

// ------------------------------------------------------------------------------------------------
// Guion del evento
void MainComponent::eventTick()
{
    const auto now = juce::Time::getCurrentTime();
    const int nowMin = now.getHours() * 60 + now.getMinutes();
    bool changed = false;
    for (int i = 0; i < (int) eventScript.moments.size(); ++i)
    {
        auto& m = eventScript.moments[(size_t) i];
        if (m.state >= 2) continue;
        int left = m.minuteOfDay - nowMin;
        if (left < -720) left += 1440;          // pasada la medianoche
        if (left < -5) { m.state = 3; changed = true; continue; }
        if (m.state == 0 && left <= 1)
        {
            m.state = 1; changed = true;
            notify (T ("En 1 minuto: ") + (m.label.isNotEmpty() ? m.label : T ("momento del guion")) + (m.path.isNotEmpty() ? T (" · «") + m.title + T ("»") : T (" (¡sin canción!)")));
            // se deja preparada: en la cola del automix o en el plato libre
            if (m.path.isNotEmpty() && juce::File (m.path).existsAsFile())
            {
                if (am.on)
                {
                    const int nx = amQueue->nextIndex();
                    amQueue->add ({ m.path }, nx >= 0 ? nx : -1);
                }
                else
                {
                    const int d = audibleDeck() < 0 ? 0 : 1 - audibleDeck();
                    if (! ctx.engine.state (d).playing.load() && ! deckBusy (d)) loadFile (d, juce::File (m.path));
                }
            }
        }
        if (left <= 0 && now.getSeconds() < 30 && m.state < 2) { triggerMoment (i); changed = true; }
    }
    if (changed) eventPanel->refresh();
    else if (eventPanel->isVisible()) eventPanel->repaint();
}

void MainComponent::triggerMoment (int index)
{
    if (index < 0 || index >= (int) eventScript.moments.size()) return;
    auto& m = eventScript.moments[(size_t) index];
    m.state = 2;
    eventPanel->refresh();
    const auto label = m.label.isNotEmpty() ? m.label : T ("momento del guion");
    if (m.path.isEmpty() || ! juce::File (m.path).existsAsFile()) { notify (T ("¡Es la hora de ") + label + T ("! (no tiene canción asignada)")); return; }
    if (am.on)
    {
        // con automix: pasa a ser la siguiente y se mezcla ya
        int row = -1;
        for (int i = 0; i < (int) amQueue->items.size(); ++i)
            if (amQueue->items[(size_t) i].e.path == m.path && ! amQueue->items[(size_t) i].played) { row = i; break; }
        if (row < 0) { amQueue->add ({ m.path }, amQueue->nextIndex()); for (int i = 0; i < (int) amQueue->items.size(); ++i) if (amQueue->items[(size_t) i].e.path == m.path && ! amQueue->items[(size_t) i].played) { row = i; break; } }
        if (row >= 0) amPanel->onPlayNow (row);
        notify (T ("¡Es la hora de ") + label + T ("!"));
        return;
    }
    const int playing = audibleDeck();
    const int d = playing < 0 ? 0 : 1 - playing;
    if (ctx.engine.state (d).playing.load()) { notify (T ("¡Es la hora de ") + label + T ("! Los dos platos suenan: cárgala tú")); return; }
    auto t = ctx.engine.getTrack (d);
    if (t == nullptr || t->file.getFullPathName() != m.path) loadFile (d, juce::File (m.path));
    if (playing < 0 && m.autoStart) pendingAutoPlay[(size_t) d] = m.path;
    notify (T ("¡Es la hora de ") + label + T ("! «") + m.title + T ("» está en el plato ") + juce::String (deckLetter (d))
            + (playing < 0 && m.autoStart ? T (" y empieza a sonar") : T (": mézclala cuando quieras")));
}

// ------------------------------------------------------------------------------------------------
// Sesión a prueba de cierres: cada 5 s se guarda qué sonaba y dónde; si TornaDJ se cierra de golpe,
// al abrirlo de nuevo ofrece retomar justo ahí.
void MainComponent::saveSessionState()
{
    auto* root = new juce::DynamicObject();
    juce::Array<juce::var> decks;
    bool any = false;
    for (int d = 0; d < kNumDecks; ++d)
    {
        auto* o = new juce::DynamicObject();
        auto t = ctx.engine.getTrack (d);
        auto& st = ctx.engine.state (d);
        o->setProperty ("file", t != nullptr ? t->file.getFullPathName() : juce::String());
        o->setProperty ("pos", st.position.load());
        o->setProperty ("playing", st.playing.load());
        o->setProperty ("pitch", ctx.engine.params (d).pitch.load());
        any = any || (t != nullptr && st.playing.load());
        decks.add (juce::var (o));
    }
    root->setProperty ("decks", decks);
    root->setProperty ("xf", ctx.engine.global().crossfader.load());
    root->setProperty ("automix", am.on);
    root->setProperty ("time", juce::Time::currentTimeMillis());
    const auto dir = Library::dataDirectory();
    const auto json = juce::JSON::toString (juce::var (root));
    // se escribe en segundo plano: en Windows, reemplazar el archivo (antivirus, indexador) llegaba a tardar
    // más de 1 s y congelaba la ventana cada pocos segundos. Una sola escritura a la vez, en orden.
    auto& writing = sessionWriting();
    if (writing.exchange (true)) return;   // la anterior aún no terminó: esta se salta (la próxima, en 5 s)
    launchBackground ([dir, json, any, &writing]
    {
        dir.getChildFile ("sesion.json").replaceWithText (json);
        // la marca «sesión abierta» solo existe mientras algo suena: así un cierre con todo parado no pregunta nada
        if (any) dir.getChildFile ("sesion-abierta").create(); else dir.getChildFile ("sesion-abierta").deleteFile();
        writing.store (false);
    });
}

void MainComponent::offerResume()
{
    const auto dir = Library::dataDirectory();
    if (! dir.getChildFile ("sesion-abierta").existsAsFile()) return;
    dir.getChildFile ("sesion-abierta").deleteFile();
    const auto j = juce::JSON::parse (dir.getChildFile ("sesion.json"));
    auto* decks = j["decks"].getArray();
    if (decks == nullptr) return;
    const auto when = juce::Time ((juce::int64) j["time"]);
    if (juce::Time::getCurrentTime() - when > juce::RelativeTime::hours (6)) return;   // fue hace mucho
    juce::Component::SafePointer<MainComponent> safe (this);
    const auto data = j;
    juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, T ("TornaDJ se cerró de golpe"),
        T ("La música sonaba cuando TornaDJ se cerró (a las ") + clockText (when) + T (").\n¿Retomar donde ibas? Se cargan las mismas canciones en el mismo punto")
        + ((bool) data["automix"] ? T (" y sigue el automix.") : T (".")),
        T ("Retomar"), T ("Empezar de cero"), this, juce::ModalCallbackFunction::create ([safe, data] (int r)
        {
            if (r != 1 || safe == nullptr) return;
            auto* ds = data["decks"].getArray();
            for (int d = 0; d < juce::jmin (kNumDecks, ds->size()); ++d)
            {
                const auto& v = (*ds)[d];
                const juce::File f (v["file"].toString());
                if (! f.existsAsFile()) continue;
                safe->loadFile (d, f);
                safe->ctx.engine.params (d).pitch.store ((float) (double) v["pitch"]);
                safe->resumePos[(size_t) d] = { f.getFullPathName(), (double) v["pos"], (bool) v["playing"] };
            }
            safe->ctx.engine.global().crossfader.store ((float) (double) data["xf"]);
            if ((bool) data["automix"]) juce::Timer::callAfterDelay (2500, [safe] { if (safe != nullptr) safe->setAutomix (true); });
        }));
}

void MainComponent::toggleRecording()
{
    if (ctx.engine.isRecording())
    {
        const auto f = ctx.engine.getRecordingFile();
        ctx.engine.stopRecording();
        sessionLog.end();
        writeTracklist (f);
        if (videoMixer->recorder.isRecording())
        {
            notify (T ("Uniendo el vídeo y el audio de la grabación…"));
            juce::Component::SafePointer<MainComponent> safe (this);
            auto* mixer = videoMixer.get();
            launchBackground ([safe, mixer, f]
            {
                const auto mp4 = mixer->recorder.stop (f);
                juce::MessageManager::callAsync ([safe, mp4]
                {
                    if (safe != nullptr) safe->notify (T ("Vídeo guardado: ") + mp4.getFileName() + T (" (carpeta ") + mp4.getParentDirectory().getFullPathName() + T (")"));
                });
            });
            return;
        }
        notify (T ("Grabación guardada: ") + f.getFileName() + T (" (carpeta ") + f.getParentDirectory().getFullPathName() + T (")"));
        return;
    }
    const auto dir = recordingsFolder();
    dir.createDirectory();
    const auto file = dir.getChildFile ("mezcla-" + juce::Time::getCurrentTime().formatted ("%Y-%m-%d_%H-%M-%S") + ".wav");
    if (! ctx.engine.startRecording (file)) { notify (T ("No se pudo crear el archivo de grabación en ") + dir.getFullPathName()); return; }
    recMarks.clear();
    recStartMs = ctx.engine.audioClock() * 1000.0;
    sessionStartClock = ctx.engine.audioClock();
    sessionLog.begin (ctx.engine.getRecordingFile());
    recOnAirSerial = recCandidateSerial = -1;
    if (videoPanel->recordVideo() && ! videoMixer->recorder.start (file.withFileExtension ("video.tmp.mp4"), video::Mixer::W, video::Mixer::H, video::Mixer::FPS))
        notify (T ("No se pudo iniciar la grabación de vídeo (se graba solo el audio)"));
}

bool MainComponent::keyPressed (const juce::KeyPress& k)
{
    if (lockOverlay != nullptr) return lockOverlay->keyPressed (k);   // bloqueado: ningún atajo
    const int code = k.getKeyCode();
    const auto mods = k.getModifiers();
    static const bool keyLog = juce::SystemStats::getEnvironmentVariable ("TORNADJ_KEYLOG", {}).isNotEmpty();
    if (keyLog)
    {
        auto* peer = getTopLevelComponent() != nullptr ? getTopLevelComponent()->getPeer() : nullptr;
        std::cout << "tecla: " << k.getTextDescription() << " código " << code << " ctrl " << (int) mods.isCommandDown()
                  << " primer plano " << (int) juce::Process::isForegroundProcess() << " ventana con foco " << (int) (peer != nullptr && peer->isFocused())
                  << " minimizada " << (int) (peer != nullptr && peer->isMinimised()) << std::endl;
    }
    // los atajos solo valen con TornaDJ al frente: nunca si escribes en otro programa o está minimizado
    if (! windowHasFocus()) return false;
    auto& e = ctx.engine;
   #if JUCE_WINDOWS
    // teclas multimedia del teclado (en Linux llegan por MPRIS)
    if (code == juce::KeyPress::playKey) { mediaPlayPause (0, "la tecla ⏯"); return true; }
    if (code == juce::KeyPress::stopKey) { if (am.on) setAutomix (false); for (int d = 0; d < kNumDecks; ++d) e.send (CmdType::Pause, d); return true; }
    if (code == juce::KeyPress::fastForwardKey) { if (am.on) automixSkip(); return true; }
    if (code == juce::KeyPress::rewindKey) { automixPrevious(); return true; }
   #endif
    if (code == juce::KeyPress::F1Key) { help->setVisible (! help->isVisible()); help->toFront (false); return true; }
    if (code == juce::KeyPress::escapeKey && help->isVisible()) { help->setVisible (false); return true; }
    if (code == juce::KeyPress::F11Key)
    {
        if (auto* w = dynamic_cast<juce::DocumentWindow*> (getTopLevelComponent())) setTrueFullScreen (*w, ! isTrueFullScreen (*w));
        return true;
    }
    if (code == juce::KeyPress::escapeKey)
        if (auto* w = dynamic_cast<juce::DocumentWindow*> (getTopLevelComponent()); w != nullptr && isTrueFullScreen (*w) && skin != SkinStage) { setTrueFullScreen (*w, false); return true; }
    if (mods.isCommandDown())
    {
        if (code == juce::KeyPress::leftKey || code == juce::KeyPress::rightKey)
        {
            const auto f = library.selectedFile();
            if (canLoad (f.getFullPathName())) loadFile (code == juce::KeyPress::leftKey ? 0 : 1, f);
            else notify (T ("Selecciona primero una canción en la lista"));
            return true;
        }
        // en Linux, con Ctrl la tecla llega en minúscula ('k'): se comparan en mayúscula
        // (por eso Ctrl+K no abría la búsqueda en 4.8.0)
        const auto letter = juce::CharacterFunctions::toUpperCase ((juce::juce_wchar) code);
        if (letter == 'F') { library.focusSearch(); return true; }
        if (letter == 'K') { openPalette(); return true; }
        if (skin == SkinStage)
        {
            // en Escenario solo se puede salir (Ctrl+1…6), y con PIN si lo hay
            if (code >= '1' && code <= '6' && code - '1' != SkinStage) { leaveStage (code - '1'); return true; }
            return false;
        }
        // tamaño del texto de la lista de canciones
        const auto ch = k.getTextCharacter();
        if (code == '+' || code == '=' || ch == '+' || code == juce::KeyPress::numberPadAdd) { library.changeTextSize (1); return true; }
        if (code == '-' || ch == '-' || code == juce::KeyPress::numberPadSubtract) { library.changeTextSize (-1); return true; }
        if (code == '0' || code == juce::KeyPress::numberPad0) { library.changeTextSize (0); return true; }
        if (letter == 'N') { automixSkip(); return true; }
        if (letter == 'B' && mods.isShiftDown()) { setLibraryOnly (! libraryOnly); return true; }
        if (letter == 'B') { automixPrevious(); return true; }
        if (letter == 'M') { setAutomix (! am.on); return true; }
        if (letter == 'R') { toggleRecording(); return true; }
        if (letter == 'L') { videoPanel->toggleLyrics(); return true; }
        if (letter == 'J') { videoPanel->toggleKaraoke(); return true; }
        if (letter == 'E') { showLayoutEditor(); return true; }
        if (letter == 'I') { showActivity (header.get()); return true; }
        if (letter == 'T') { showChecklist(); return true; }
        if (code == ',' || k.getTextCharacter() == ',') { showSettingsWindow (ctx, this); return true; }
        if (code >= '1' && code <= '6') { setSkin (code - '1'); return true; }
        return false;
    }
    if (mods.isAltDown()) return false;
    if (skin == SkinStage) return false;
    // mientras se escribe en un buscador, las letras escriben (no disparan atajos)
    if (dynamic_cast<juce::TextEditor*> (juce::Component::getCurrentlyFocusedComponent()) != nullptr) return false;
    if (code == juce::KeyPress::spaceKey) { automixPlayPause ("la barra espaciadora"); return true; }
    auto& xf = e.global().crossfader;
    // Alt + ← / →: la letra de esta canción 50 ms antes / después (se guarda en su .lrc), en pleno karaoke
    if (mods.isAltDown() && (code == juce::KeyPress::leftKey || code == juce::KeyPress::rightKey))
    {
        videoPanel->nudgeLyrics (code == juce::KeyPress::leftKey ? 50 : -50);
        return true;
    }
    if (code == juce::KeyPress::leftKey)  { xf.store (juce::jlimit (0.0f, 1.0f, xf.load() - 0.05f)); return true; }
    if (code == juce::KeyPress::rightKey) { xf.store (juce::jlimit (0.0f, 1.0f, xf.load() + 0.05f)); return true; }
    if (code == juce::KeyPress::downKey && ! library.isParentOf (juce::Component::getCurrentlyFocusedComponent())) { xf.store (0.5f); return true; }

    // hot cues por teclado: 1-4 plato A, 7-0 plato B; con Mayús se borran
    {
        static const int digitsA[] = { '1', '2', '3', '4' }, digitsB[] = { '7', '8', '9', '0' };
        for (int i = 0; i < 4; ++i)
            for (int d = 0; d < 2; ++d)
                if (code == (d == 0 ? digitsA[i] : digitsB[i]))
                {
                    e.send (mods.isShiftDown() ? CmdType::HotcueClear : CmdType::Hotcue, ctx.layer[(size_t) d], i);
                    return true;
                }
    }
    const auto ch = juce::CharacterFunctions::toUpperCase (k.getTextCharacter());
    struct Map { juce::juce_wchar key; int deck; CmdType cmd; double v; };
    static const Map map[] = {
        { 'Q', 0, CmdType::TogglePlay, 0 }, { 'R', 0, CmdType::LoopAuto, 0 },
        { '1', 0, CmdType::Hotcue, 0 }, { '2', 0, CmdType::Hotcue, 1 }, { '3', 0, CmdType::Hotcue, 2 }, { '4', 0, CmdType::Hotcue, 3 },
        { 'P', 1, CmdType::TogglePlay, 0 }, { 'U', 1, CmdType::LoopAuto, 0 },
        { '7', 1, CmdType::Hotcue, 0 }, { '8', 1, CmdType::Hotcue, 1 }, { '9', 1, CmdType::Hotcue, 2 }, { '0', 1, CmdType::Hotcue, 3 },
    };
    for (const auto& m : map)
        if (ch == m.key) { e.send (m.cmd, ctx.layer[(size_t) m.deck], m.v); return true; }
    if (ch == 'E' || ch == 'I') { ctx.syncDeck (ctx.layer[ch == 'E' ? 0 : 1]); return true; }
    if (ch == 'A' || ch == 'S' || ch == 'K' || ch == 'L')
    {
        const int d = ctx.layer[(ch == 'A' || ch == 'S') ? 0 : 1];
        auto& p = e.params (d);
        if (mods.isShiftDown())
        {
            // Mayús + A/S (o K/L): tempo a 0 % de golpe
            e.send (CmdType::ResetPitch, d);
            notify (T ("Tempo del plato ") + deckLetter (d) + T (" a 0 %"));
            return true;
        }
        const float range = juce::jmax (1.0f, p.pitchRange.load());
        p.pitch.store (juce::jlimit (-range, range, p.pitch.load() + ((ch == 'A' || ch == 'K') ? -0.1f : 0.1f)));
        return true;
    }
    if (ch == 'D' || ch == 'J')
    {
        auto& p = e.params (ctx.layer[ch == 'D' ? 0 : 1]);
        p.pfl.store (! p.pfl.load());
        return true;
    }
    if (ch == 'W' || ch == 'O')
    {
        const int side = ch == 'W' ? 0 : 1;
        if (! cueKeyDown[(size_t) side]) { cueKeyDown[(size_t) side] = true; cueKeyDeck[(size_t) side] = ctx.layer[(size_t) side]; e.send (CmdType::CueDown, cueKeyDeck[(size_t) side]); }
        return true;
    }
    // 4 platos: Z cambia el lado izquierdo (A/C) y M el derecho (B/D)
    if (ctx.fourDecks && (ch == 'Z' || ch == 'M'))
    {
        const int side = ch == 'Z' ? 0 : 1;
        if (ctx.showDeck) ctx.showDeck (ctx.layer[(size_t) side] == side ? side + 2 : side);
        return true;
    }
    return false;
}

void MainComponent::parentHierarchyChanged()
{
    auto* top = getTopLevelComponent();
    if (top == keysOn) return;
    if (keysOn != nullptr) keysOn->removeKeyListener (&globalKeys);
    keysOn = top != this ? top : nullptr;
    if (keysOn != nullptr) keysOn->addKeyListener (&globalKeys);
}

void MainComponent::leaveStage (int toSkin)
{
    // salir de Escenario: libre si no hay PIN; con PIN, se pide
    const auto pin = ctx.props.getUserSettings()->getValue ("stagePin");
    if (pin.isEmpty()) { setSkin (toSkin); return; }
    auto* w = new juce::AlertWindow (T ("Salir del modo escenario"), T ("Escribe el PIN"), juce::MessageBoxIconType::NoIcon);
    w->addTextEditor ("pin", {}, "PIN", true);
    w->addButton (T ("Salir"), 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton (T ("Cancelar"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
    juce::Component::SafePointer<MainComponent> safe (this);
    w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w, pin, toSkin] (int r)
    {
        if (safe != nullptr && r == 1)
        {
            if (w->getTextEditorContents ("pin") == pin) safe->setSkin (toSkin);
            else safe->notify (T ("PIN incorrecto"));
        }
    }), true);
}

bool MainComponent::windowHasFocus() const
{
    if (demoMode) return true;   // las pruebas automáticas simulan teclas sin ventana activa
    auto* top = getTopLevelComponent();
    auto* peer = top != nullptr ? top->getPeer() : nullptr;
    if (peer == nullptr || peer->isMinimised()) return false;
    if (! juce::Process::isForegroundProcess()) return false;
    // la ventana principal (o una propia de TornaDJ, como el editor) tiene el foco del sistema
    return peer->isFocused() || (juce::Component::getCurrentlyFocusedComponent() != nullptr
                                 && juce::Component::getCurrentlyFocusedComponent()->getTopLevelComponent() == top);
}

bool MainComponent::keyStateChanged (bool)
{
    if (lockOverlay != nullptr) return true;
    const int keys[2] = { 'W', 'O' };
    for (int d = 0; d < 2; ++d)
        if (cueKeyDown[(size_t) d] && ! juce::KeyPress::isKeyCurrentlyDown (keys[d]) && ! juce::KeyPress::isKeyCurrentlyDown (keys[d] + 32))
        {
            cueKeyDown[(size_t) d] = false;
            ctx.engine.send (CmdType::CueUp, cueKeyDeck[(size_t) d]);
        }
    return false;
}

void MainComponent::runDemo (const juce::StringArray& files, const juce::File& screenshot)
{
    // prueba del vigilante: TORNADJ_DEMO_STALL=ms bloquea la interfaz ese tiempo a los 4 s
    if (const int st = juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_STALL", "0").getIntValue(); st > 0)
        juce::Timer::callAfterDelay (4000, [st] { juce::Thread::sleep (st); });
    // prueba de la salida de vídeo a pantalla completa: TORNADJ_DEMO_OUTPUT=ms
    if (const int at = juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_OUTPUT", "0").getIntValue(); at > 0)
    {
        juce::Timer::callAfterDelay (at, [this] { if (videoPanel != nullptr) videoPanel->openOutput (true); });
        juce::Timer::callAfterDelay (at + 3000, [this]
        {
            if (auto* w = videoPanel != nullptr ? videoPanel->outputWindow() : nullptr)
                std::cout << "salida de video: " << (w->usingGpu() ? "tarjeta grafica (OpenGL)" : "procesador") << ", fotogramas por GL " << w->gpuFrames() << std::endl;
        });
    }
    // prueba de teclado: TORNADJ_DEMO_KEYS="ms:ctrl+k" — la tecla entra por la ventana, como una de verdad
    if (const auto ks = juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_KEYS", {}); ks.isNotEmpty())
    {
        const int at = ks.upToFirstOccurrenceOf (":", false, false).getIntValue();
        const auto desc = ks.fromFirstOccurrenceOf (":", false, false);
        juce::Timer::callAfterDelay (at, [this, desc]
        {
            juce::Component::unfocusAllComponents();   // como tras pulsar un botón: nada tiene el foco
            auto kp = juce::KeyPress::createFromDescription (desc);
            // en Linux, con Ctrl la letra llega en minúscula
            if (kp.getModifiers().isCtrlDown() && kp.getKeyCode() >= 'A' && kp.getKeyCode() <= 'Z')
                kp = juce::KeyPress (kp.getKeyCode() + 32, kp.getModifiers(), 0);
            std::cout << "tecla simulada: " << desc << std::endl;
            if (auto* peer = getPeer()) peer->handleKeyPress (kp);
        });
    }
    demoMode = true;
    // REVISIÓN AUTOMÁTICA de todas las ventanas (antes de cada entrega): TORNADJ_SMOKE=informe.txt
    // Abre cada ventana como lo hace su menú, comprueba que aparece, con tamaño y título, la cierra y anota
    // «OK» o «FALLA». Al terminar escribe el informe y cierra TornaDJ.
    if (const auto smoke = juce::SystemStats::getEnvironmentVariable ("TORNADJ_SMOKE", {}); smoke.isNotEmpty())
    {
        struct Step { juce::String name; std::function<void()> open; };
        auto steps = std::make_shared<std::vector<Step>>();
        auto add = [steps] (const char* n, std::function<void()> f) { steps->push_back ({ juce::String::fromUTF8 (n), std::move (f) }); };
        add ("Ajustes", [this] { showSettingsWindow (ctx, this, 0); });
        add ("Lista de comprobación", [this] { showChecklist(); });
        add ("Asistente de configuración", [this] { showFirstRunWizard(); });
        add ("Radios", [this] { ctx.openRadios(); });
        add ("Importar de otros programas", [this] { ctx.openImport(); });
        add ("Efectos externos (plugins)", [this] { ctx.openPlugins(); });
        add ("Control por voz", [this] { ctx.openVoice(); });
        add ("Controladoras", [this] { ctx.openControllers(); });
        add ("Asistente DJ", [this] { ctx.openAssistant(); });
        add ("Inteligencia artificial", [this] { ctx.openAi(); });
        add ("Control desde el celular", [this] { ctx.openRemote(); });
        add ("Luces", [this] { ctx.openLights(); });
        add ("Sincronizar con otros programas", [this] { ctx.openSync(); });
        add ("Escuela", [this] { ctx.openSchool(); });
        add ("Editor de mezclas", [this] { ctx.openMixEditor(); });
        add ("Música libre", [this] { ctx.openFreeMusic(); });
        add ("Pasar un CD a tu música", [this] { ctx.openRipCd(); });
        add ("Restaurar vinilos y casetes", [this] { ctx.openRestore ({}); });
        add ("Sonido parejo por género", [this] { ctx.openSoundLab ({}); });
        add ("Ecualizador del master", [this] { showMasterEq(); });
        add ("Convertidor de audio", [this] { showConverter ({}); });
        add ("Estudio de jingles", [this] { showJingleStudio(); });
        add ("Salud de las canciones", [this] { healthCenter->showReport(); });
        add ("Peticiones", [this] { ctx.openRequests(); });
        add ("Mapa de energía", [this] { ctx.openEnergy(); });
        add ("Karaoke", [this] { ctx.openKaraoke(); });
        add ("Vinilo de control", [this] { ctx.openVinyl(); });
        add ("Mini reproductor", [this] { showMiniPlayer(); });
        if (const auto only = juce::SystemStats::getEnvironmentVariable ("TORNADJ_SMOKE_ONLY", {}); only.isNotEmpty())
            steps->erase (std::remove_if (steps->begin(), steps->end(), [&] (const Step& st) { return ! st.name.containsIgnoreCase (only); }), steps->end());
        auto results = std::make_shared<juce::StringArray>();
        // cada acceso directo de Ajustes («Abrir») tiene que encontrar una acción de TornaDJ
        for (const auto& [title, cmd] : settingsLauncherCommands (ctx))
        {
            bool ok = false;
            for (auto& it : commandsFor (cmd)) if (it.run && it.group != T ("Canción") && it.group != T ("A la cola")) { ok = true; break; }
            results->add ((ok ? juce::String ("OK     ") : juce::String::fromUTF8 ("FALLA  ")) + juce::String::fromUTF8 ("Ajustes › acceso directo «") + title + juce::String::fromUTF8 ("»")
                          + (ok ? juce::String() : juce::String::fromUTF8 (" (no abre nada)")));
        }
        // perfiles: un ajuste de verdad cuenta como cambio; el tamaño de una ventana o la pestaña abierta, no
        {
            auto* us = ctx.props.getUserSettings();
            const auto fp0 = profileFingerprint();
            const bool hadStats = us->containsKey ("statsMode"), hadTab = us->containsKey ("sideTab");
            const auto oldStats = us->getValue ("statsMode", "0"), oldTab = us->getValue ("sideTab");
            us->setValue ("statsMode", oldStats == "1" ? "2" : "1");
            const bool sees = profileFingerprint() != fp0;
            if (hadStats) us->setValue ("statsMode", oldStats); else us->removeValue ("statsMode");
            us->setValue ("winGeom.smoketest", "1 2 3 4"); us->setValue ("sideTab", "99");
            const bool ignores = profileFingerprint() == fp0;
            us->removeValue ("winGeom.smoketest");
            if (hadTab) us->setValue ("sideTab", oldTab); else us->removeValue ("sideTab");
            results->add ((sees && ignores ? juce::String ("OK     ") : juce::String::fromUTF8 ("FALLA  "))
                          + juce::String::fromUTF8 ("Perfiles: detecta cambios de ajustes y no cuenta tamaños de ventana ni pestañas"));
            results->add ((profileLabel().startsWith (T ("Perfil: ")) ? juce::String ("OK     ") : juce::String::fromUTF8 ("FALLA  "))
                          + juce::String::fromUTF8 ("Perfiles: arriba se muestra «") + profileLabel() + juce::String::fromUTF8 ("»"));
        }
        auto before = std::make_shared<juce::Array<juce::Component*>>();
        auto index = std::make_shared<size_t> (0);
        auto next = std::make_shared<std::function<void()>>();
        juce::Component::SafePointer<MainComponent> safe (this);
        *next = [safe, steps, results, before, index, next, smoke]
        {
            if (safe == nullptr) return;
            if (*index >= steps->size())
            {
                int bad = 0; for (auto& r : *results) if (r.startsWith ("FALLA")) ++bad;
                results->insert (0, juce::String::fromUTF8 ("TornaDJ " TORNADJ_VERSION " · revisión automática de ventanas · ")
                                    + juce::String (results->size()) + juce::String::fromUTF8 (" probadas · ") + juce::String (bad) + juce::String::fromUTF8 (" con fallas"));
                juce::File (smoke).replaceWithText (results->joinIntoString ("\n") + "\n");
                std::cout << results->joinIntoString ("\n") << std::endl;
                juce::JUCEApplicationBase::quit();
                return;
            }
            const auto& st = (*steps)[*index];
            std::cout << "revisando: " << st.name << std::endl;
            before->clear();
            for (int i = 0; i < juce::Desktop::getInstance().getNumComponents(); ++i)
                if (auto* c = juce::Desktop::getInstance().getComponent (i); c != nullptr && c->isVisible()) before->add (c);
            try { st.open(); }
            catch (...) { results->add (juce::String::fromUTF8 ("FALLA  ") + st.name + juce::String::fromUTF8 (" (error al abrir)")); }
            juce::Timer::callAfterDelay (1500, [safe, steps, results, before, index, next]
            {
                if (safe == nullptr) return;
                const auto& st2 = (*steps)[*index];
                juce::Component* found = nullptr;
                for (int i = 0; i < juce::Desktop::getInstance().getNumComponents(); ++i)
                    if (auto* c = juce::Desktop::getInstance().getComponent (i); c != nullptr && c->isVisible() && ! before->contains (c)) { found = c; break; }
                if (found == nullptr)
                    results->add (juce::String::fromUTF8 ("FALLA  ") + st2.name + juce::String::fromUTF8 (" (no apareció ninguna ventana nueva)"));
                else
                {
                    const auto b = found->getScreenBounds();
                    const bool small = st2.name.startsWith ("Mini");   // el mini reproductor es una barra pequeña a propósito
                    const bool sized = b.getWidth() >= 200 && b.getHeight() >= (small ? 40 : 120);
                    const auto* disp = juce::Desktop::getInstance().getDisplays().getDisplayForRect (b);
                    const bool notHuge = small || disp == nullptr || b.getWidth() < disp->totalArea.getWidth() || b.getHeight() < disp->totalArea.getHeight();
                    auto* dw = dynamic_cast<juce::DocumentWindow*> (found);
                    const bool ownBar = small || dw == nullptr || ! dw->isUsingNativeTitleBar();
                    results->add ((sized && notHuge && ownBar ? juce::String ("OK     ") : juce::String::fromUTF8 ("FALLA  ")) + st2.name + "  ·  «" + found->getName() + juce::String::fromUTF8 ("»  ·  ")
                                  + juce::String (b.getWidth()) + "x" + juce::String (b.getHeight())
                                  + (notHuge ? juce::String() : juce::String::fromUTF8 (" (abrió a pantalla completa: debe abrir en tamaño normal)"))
                                  + (ownBar ? juce::String() : juce::String::fromUTF8 (" (con la barra del sistema)")));
                    // ¿algo queda cortado? (un control visible que se sale de su contenedor, fuera de las zonas con barra)
                    {
                        juce::StringArray cut;
                        std::function<void (juce::Component&)> scan = [&] (juce::Component& parent)
                        {
                            if (dynamic_cast<juce::Viewport*> (&parent) != nullptr || dynamic_cast<juce::ListBox*> (&parent) != nullptr
                                || dynamic_cast<juce::TextEditor*> (&parent) != nullptr || dynamic_cast<juce::Button*> (&parent) != nullptr
                                || dynamic_cast<juce::PopupMenu::CustomComponent*> (&parent) != nullptr) return;
                            for (auto* ch : parent.getChildren())
                            {
                                if (! ch->isVisible() || ch->getWidth() <= 0 || ch->getHeight() <= 0) continue;
                                const auto bb = ch->getBounds();
                                if ((bb.getBottom() > parent.getHeight() + 2 || bb.getRight() > parent.getWidth() + 2) && &parent != found
                                    && dynamic_cast<juce::ResizableBorderComponent*> (ch) == nullptr)
                                {
                                    const auto nm = ch->getName().isNotEmpty() ? ch->getName()
                                                  : (dynamic_cast<juce::Button*> (ch) != nullptr ? dynamic_cast<juce::Button*> (ch)->getButtonText() : juce::String (typeid (*ch).name()));
                                    cut.addIfNotAlreadyThere (nm.substring (0, 40) + " (" + juce::String (bb.getBottom() - parent.getHeight()) + " px)");
                                }
                                scan (*ch);
                            }
                        };
                        scan (*found);
                        if (! cut.isEmpty())
                            results->add (juce::String::fromUTF8 ("FALLA  ") + st2.name + juce::String::fromUTF8 (" · contenido cortado: ") + cut.joinIntoString (", ").substring (0, 300));
                    }
                    // el botón del medio del título: pantalla completa de verdad y otra vez al tamaño normal
                    if (dw != nullptr && ! small && dw->isResizable())
                    {
                        juce::Component::SafePointer<juce::DocumentWindow> sw (dw);
                        auto pressFull = [] (juce::DocumentWindow* w)   // el botón «pantalla completa» del título
                        {
                            for (auto* c : w->getChildren())
                                if (auto* bt = dynamic_cast<juce::Button*> (c); bt != nullptr && bt->isVisible() && bt->getTooltip().startsWith (juce::String::fromUTF8 ("Pantalla completa")))
                                { bt->triggerClick(); return true; }
                            return false;
                        };
                        if (! pressFull (dw)) results->add (juce::String::fromUTF8 ("FALLA  ") + st2.name + juce::String::fromUTF8 (" (sin botón de pantalla completa en el título)"));
                        juce::Timer::callAfterDelay (1200, [safe, sw, b, results, st2name = st2.name, index, next, pressFull]
                        {
                            if (safe == nullptr || sw == nullptr) { ++*index; (*next)(); return; }
                            const auto* d = juce::Desktop::getInstance().getDisplays().getDisplayForRect (sw->getScreenBounds());
                            const bool full = d != nullptr && sw->getScreenBounds() == d->totalArea;
                            pressFull (sw.getComponent());
                            juce::Timer::callAfterDelay (1200, [safe, sw, b, full, results, st2name, index, next]
                            {
                                if (safe == nullptr) return;
                                const bool back = sw != nullptr && std::abs (sw->getScreenBounds().getWidth() - b.getWidth()) <= 8
                                                                && std::abs (sw->getScreenBounds().getHeight() - b.getHeight()) <= 8;
                                results->add ((full && back ? juce::String ("OK     ") : juce::String::fromUTF8 ("FALLA  ")) + st2name
                                              + juce::String::fromUTF8 (" · pantalla completa y vuelta al tamaño normal")
                                              + (full ? juce::String() : juce::String::fromUTF8 (" (no tapó la pantalla entera)"))
                                              + (back ? juce::String() : juce::String::fromUTF8 (" (no volvió a su tamaño: ") + b.toString() + " → "
                                                                          + (sw != nullptr ? sw->getScreenBounds().toString() : juce::String()) + ")"));
                                if (sw != nullptr) sw->closeButtonPressed();
                                ++*index;
                                juce::Timer::callAfterDelay (700, [next] { (*next)(); });
                            });
                        });
                        return;
                    }
                    if (dw != nullptr) dw->closeButtonPressed();
                    else if (found->isCurrentlyModal()) found->exitModalState (0);
                    else found->setVisible (false);
                }
                ++*index;
                juce::Timer::callAfterDelay (700, [next] { (*next)(); });
            });
        };
        juce::Timer::callAfterDelay (4000, [next] { (*next)(); });
    }
    if (files.size() == 1 && juce::File (files[0]).isDirectory())   // prueba del automix
    {
        library.addFavourite (juce::File (files[0]));
        juce::StringArray paths;
        for (const auto& it : juce::RangedDirectoryIterator (juce::File (files[0]), false, "*", juce::File::findFiles))
            if (isSupportedAudioFile (it.getFile())) paths.add (it.getFile().getFullPathName());
        paths.sortNatural();
        amQueue->settings.style = juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_STYLE", "0").getIntValue();
        amQueue->settings.mixSeconds = juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_MIX", "0").getDoubleValue();
        amQueue->settings.order = juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_ORDER", "0").getIntValue();
        if (juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_KEEPQUEUE", {}).isEmpty()) amQueue->replaceWith (paths);
        setSideTab (0, false);
        // prueba: canciones que quedaron en los platos de antes (TORNADJ_DEMO_LEFTOVER=ab|mid|ba|b)
        if (const auto lo = juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_LEFTOVER", {}); lo.isNotEmpty() && paths.size() >= 3)
        {
            juce::Timer::callAfterDelay (300, [this, lo, paths]
            {
                if (lo == "ab" || lo == "mid") { loadFile (0, juce::File (paths[0])); loadFile (1, juce::File (paths[1])); }
                if (lo == "ba") { loadFile (0, juce::File (paths[1])); loadFile (1, juce::File (paths[0])); }
                if (lo == "b") loadFile (1, juce::File (paths[0]));
            });
            if (lo == "mid") juce::Timer::callAfterDelay (2200, [this] { ctx.engine.send (CmdType::Seek, 0, 20.0); });
        }
        juce::Timer::callAfterDelay (3000, [this] { setAutomix (true); });
        // prueba: parar el automix, (pausar), añadir canciones y volver a encenderlo: TORNADJ_DEMO_RESTART="ms[:pausa]"
        const auto rs = juce::StringArray::fromTokens (juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_RESTART", {}), ":", "");
        if (rs.size() >= 1 && rs[0].getIntValue() > 0)
        {
            const int at = rs[0].getIntValue();
            const bool pause = rs.contains ("pausa");
            juce::Timer::callAfterDelay (at - 2000, [this, pause]
            {
                setAutomix (false);
                if (pause) for (int d = 0; d < 2; ++d) ctx.engine.send (CmdType::Pause, d);
                std::cout << "automix parado" << (pause ? " y platos en pausa" : "") << std::endl;
            });
            juce::Timer::callAfterDelay (at - 1000, [this, paths]
            {
                juce::StringArray more; for (auto& p : paths) more.add (p);   // «carga más música»: las mismas otra vez al final
                if (juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_RESTART", {}).contains ("vaciar"))
                {
                    // vaciar la cola y cargar otra lista (al revés: la primera nueva es la última vieja)
                    amQueue->clear();
                    more.clear(); for (int i = paths.size() - 1; i >= 0; --i) more.add (paths[i]);
                }
                amQueue->add (more);
                juce::String q; for (auto& it : amQueue->items) q << (it.played ? "[x] " : "[ ] ") << juce::File (it.e.path).getFileNameWithoutExtension() << "  ";
                std::cout << "cola antes de encender: " << q << " actual=" << amQueue->current << std::endl;
            });
            juce::Timer::callAfterDelay (at, [this] { setAutomix (true); });
            juce::Timer::callAfterDelay (at + 5000, [this]
            {
                juce::String q; for (auto& it : amQueue->items) q << (it.played ? "[x] " : "[ ] ") << juce::File (it.e.path).getFileNameWithoutExtension() << "  ";
                std::cout << "cola 5 s después: " << q << " actual=" << amQueue->current << std::endl;
                for (int d = 0; d < 2; ++d) if (auto t = ctx.engine.getTrack (d)) std::cout << "plato " << d << ": " << t->file.getFileName() << (ctx.engine.state (d).playing.load() ? " SUENA" : " parado") << std::endl;
            });
        }
        juce::Timer::callAfterDelay (1800, [this]
        {
            juce::String s;
            for (auto& it : amQueue->items) s << (it.played ? "[x] " : "[ ] ") << juce::File (it.e.path).getFileName() << "  ";
            std::cout << "cola a los 9 s: " << s << " actual=" << amQueue->current << std::endl;
            for (int d = 0; d < 2; ++d) if (auto t = ctx.engine.getTrack (d)) std::cout << "plato " << d << ": " << t->file.getFileName() << (ctx.engine.state (d).playing.load() ? " SUENA" : " parado") << std::endl;
        });
        const int stopAt = juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_STOPAT", "0").getIntValue();
        if (stopAt > 0) juce::Timer::callAfterDelay (stopAt, [this] { std::cout << "parar automix" << std::endl; setAutomix (false); });
        // prueba de la cola de stems con un Demucs de prueba (TORNADJ_TEST_STEMQUEUE=archivo de resultados):
        // la biblioteca prepara stems de una canción; a mitad, el karaoke necesita otra en el plato B.
        // Debe ir primero la del karaoke, la de la biblioteca esperar y seguir después, y nunca dos Demucs a la vez.
        if (const auto qt = juce::SystemStats::getEnvironmentVariable ("TORNADJ_TEST_STEMQUEUE", {}); qt.isNotEmpty())
        {
            juce::Timer::callAfterDelay (2500, [this]
            {
                setAutomix (false);
                for (int d = 0; d < kNumDecks; ++d) ctx.engine.send (CmdType::Pause, d);
                if (ctx.prepareStems) ctx.prepareStems ({ juce::File ("/tmp/demolib/h_320.mp3").getFullPathName() });
            });
            juce::Timer::callAfterDelay (5500, [this]
            {
                if (ctx.setKaraoke) ctx.setKaraoke (true);
                loadFile (1, juce::File ("/tmp/demolib/h_64.mp3"));
            });
            juce::Timer::callAfterDelay (52000, [this, qt]
            {
                juce::String r;
                auto t = ctx.engine.getTrack (1);
                const auto* st = t != nullptr ? t->stems.load() : nullptr;
                r << ((st != nullptr && st->method == "Demucs" && st->readyFraction() >= 0.999f) ? "OK     " : "FALLA  ")
                  << juce::String::fromUTF8 ("la del karaoke (plato B) tiene sus stems de IA completos: ")
                  << (st != nullptr ? st->method + " " + juce::String ((int) (st->readyFraction() * 100)) + " %" : juce::String ("ninguno")) << "\n";
                r << (stems::hasDemucsCache (juce::File ("/tmp/demolib/h_320.mp3")) ? "OK     " : "FALLA  ")
                  << juce::String::fromUTF8 ("la de la biblioteca también terminó (después)\n");
                r << (ctx.engine.params (1).stem[0].load() < 0.01f ? "OK     " : "FALLA  ") << juce::String::fromUTF8 ("voz quitada en el plato B\n");
                r << juce::String::fromUTF8 ("aviso del plato B: ") << ctx.stemStatus[1] << "\n";
                juce::File (qt).replaceWithText (r);
            });
        }
        // prueba del karaoke con stems de IA ya guardados (TORNADJ_TEST_KARAOKE=archivo de resultados):
        // carga una canción, le crea stems «guardados», enciende el karaoke como «Siguiente cantante» y la vuelve
        // a cargar; a los 6 s comprueba que la voz se quitó con los de IA, que el botón KARAOKE está encendido y el aviso.
        if (const auto kt = juce::SystemStats::getEnvironmentVariable ("TORNADJ_TEST_KARAOKE", {}); kt.isNotEmpty())
            juce::Timer::callAfterDelay (5000, [this, kt]
            {
                auto t = ctx.engine.getTrack (0);
                if (t == nullptr) { juce::File (kt).replaceWithText ("FALLA  no había canción en el plato A\n"); return; }
                const auto f = t->file;
                const auto dir = stems::demucsCacheDir (f);
                dir.createDirectory();
                juce::WavAudioFormat wav;
                const int n = (int) std::lround (t->durationSeconds() * 44100.0);
                for (auto* nm : { "vocals", "drums", "bass" })
                {
                    auto out = dir.getChildFile (juce::String (nm) + ".wav");
                    out.deleteFile();
                    std::unique_ptr<juce::OutputStream> os (out.createOutputStream());
                    if (auto w = std::unique_ptr<juce::AudioFormatWriter> (wav.createWriterFor (os.get(), 44100.0, 2, 16, {}, 0)))
                    {
                        os.release();
                        juce::AudioBuffer<float> z (2, 44100); z.clear();
                        for (int done = 0; done < n; done += 44100) w->writeFromAudioSampleBuffer (z, 0, juce::jmin (44100, n - done));
                    }
                }
                // como «Siguiente cantante»: karaoke encendido, automix apagado, se pausa lo que suena y se carga en el otro plato
                if (ctx.setKaraoke) ctx.setKaraoke (true);
                setAutomix (false);
                for (int d = 0; d < kNumDecks; ++d) ctx.engine.send (CmdType::Pause, d);
                juce::Timer::callAfterDelay (400, [this, f] { loadFile (1, f); });
                juce::Timer::callAfterDelay (6000, [this, kt]
                {
                    juce::String r;
                    auto t2 = ctx.engine.getTrack (1);
                    const auto* st = t2 != nullptr ? t2->stems.load() : nullptr;
                    const bool hq = st != nullptr && st->method == "Demucs" && st->readyFraction() >= 0.999f;
                    r << (hq ? "OK     " : "FALLA  ") << juce::String::fromUTF8 ("stems de IA guardados cargados al momento: ") << (st != nullptr ? st->method : juce::String ("ninguno")) << "\n";
                    r << (ctx.engine.params (1).stem[0].load() < 0.01f ? "OK     " : "FALLA  ") << juce::String::fromUTF8 ("voz quitada (sin mirar la pestaña VÍDEO)\n");
                    r << (ctx.karaoke ? "OK     " : "FALLA  ") << juce::String::fromUTF8 ("karaoke encendido\n");
                    r << (! ctx.stemStatus[1].startsWith (T ("Preparando")) ? "OK     " : "FALLA  ") << juce::String::fromUTF8 ("aviso: ") << ctx.stemStatus[1] << "\n";
                    juce::File (kt).replaceWithText (r);
                });
            });
        if (juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_LIBONLY", {}).isNotEmpty())
            juce::Timer::callAfterDelay (2000, [this] { sideWidthPx = 520; wavesHeightPx = 70; setLibraryOnly (true); });
        // prueba del convertidor: TORNADJ_DEMO_CONVERT=carpeta (convierte toda la biblioteca a MP3 192 con volumen igualado)
        if (const auto conv = juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_CONVERT", {}); conv.isNotEmpty())
            juce::Timer::callAfterDelay (3000, [this, conv]
            {
                auto* us = ctx.props.getUserSettings();
                us->setValue ("convFolder", conv);
                us->setValue ("convFormat", 2); us->setValue ("convLoud", true);
                juce::StringArray ps; for (auto& e : ctx.library.allEntries()) ps.add (e.path);
                showConverter (ps);
            });
        if (juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_REC", {}).isNotEmpty())
        {
            const int wait = juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_WAIT", "60000").getIntValue();
            juce::Timer::callAfterDelay (3500, [this] { toggleRecording(); });
            juce::Timer::callAfterDelay (juce::jmax (8000, wait - 3000), [this] { toggleRecording(); });
        }
        // prueba de doble clic en la cola: TORNADJ_DEMO_PLAYNOW="ms:fila"
        const auto pn = juce::StringArray::fromTokens (juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_PLAYNOW", {}), ":", "");
        if (pn.size() == 2)
            juce::Timer::callAfterDelay (pn[0].getIntValue(), [this, pn] { std::cout << "doble clic en la fila " << pn[1] << std::endl; amPanel->onPlayNow (pn[1].getIntValue()); });
        // prueba de reordenar en marcha: TORNADJ_DEMO_REORDER="ms:desde:hasta"
        const auto ro = juce::StringArray::fromTokens (juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_REORDER", {}), ":", "");
        if (ro.size() == 3)
            juce::Timer::callAfterDelay (ro[0].getIntValue(), [this, ro]
            {
                std::cout << "reordenar: " << ro[1] << " -> " << ro[2] << std::endl;
                amQueue->move (ro[1].getIntValue(), ro[2].getIntValue());
            });
        const int wait = juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_WAIT", "60000").getIntValue();
        // prueba de la pausa del sistema con la tarjeta colgada (HDMI): TORNADJ_DEMO_SYSPAUSE=ms
        if (const int at = juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_SYSPAUSE", "0").getIntValue(); at > 0)
            juce::Timer::callAfterDelay (at, [this]
            {
                AudioEngine::testStallUntil().store (juce::Time::getMillisecondCounter() + 2500);
                mediaPlayPause (0, "teclas multimedia o el sistema (MPRIS)");
            });
        // ventanas con la cola del automix llena: TORNADJ_DEMO_WINDOW=checklist|health
        if (const auto win = juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_WINDOW", {}); win.isNotEmpty())
        {
            // prueba del control remoto con la cola llena: el servidor se abre ya (puerto 8765)
            if (win == "remote")
                juce::Timer::callAfterDelay (3000, [this] { if (! requestServer.isRunning()) requestServer.start (8765); ctx.openRemote(); });
            juce::Timer::callAfterDelay (wait - 2500, [this, win]
            {
                if (win == "checklist") showChecklist();
                else if (win == "jingles") showJingleStudio();
                else if (win == "school") ctx.openSchool();
                else if (win == "editor") ctx.openMixEditor();
                else if (win == "video") setSideTab (2, true);
                else if (win == "picker") pickLibrarySong (ctx, *this, [this] (const juce::String& p) { notify (p); });
                else if (win == "eq") { auto* us = ctx.props.getUserSettings(); us->setValue ("masterEq", "4,3,1,0,-1,-1,0,1,3,3"); us->setValue ("masterEqOn", true); us->setValue ("masterEqPreset", 3); loadMasterEq (ctx); showMasterEq(); }
                else if (win == "health") healthCenter->showReport();
                else if (win == "reparar")   // revisa la salud y abre «Intentar reparar» con la primera canción con problemas
                {
                    juce::StringArray ps; for (const auto& e : ctx.library.allEntries()) ps.add (e.path);
                    healthCenter->check (ps, T ("la prueba"), false);
                    juce::Timer::callAfterDelay (1800, [this]
                    {
                        for (const auto& e : ctx.library.allEntries())
                            if (e.health >= 1) { healthCenter->openRepair (e.path); break; }
                    });
                }
                else if (win == "sonido") { juce::StringArray ps; for (auto& e : ctx.library.allEntries()) ps.add (e.path); ctx.openSoundLab (ps); }
            });
            if (win == "restaurar")   // pronto: la prueba restaura y guarda antes de la captura
                juce::Timer::callAfterDelay (3000, [this] { ctx.openRestore (juce::StringArray (juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_FILE", {}))); });
            juce::Timer::callAfterDelay (wait - 300, [screenshot, win]
            {
                for (int i = juce::Desktop::getInstance().getNumComponents(); --i >= 0;)
                    if (auto* dw = dynamic_cast<juce::ResizableWindow*> (juce::Desktop::getInstance().getComponent (i)))
                        if (dw->getContentComponent() != nullptr && dynamic_cast<MainComponent*> (dw->getContentComponent()) == nullptr && dw->isVisible())
                        {
                            auto img = dw->getContentComponent()->createComponentSnapshot (dw->getContentComponent()->getLocalBounds());
                            juce::FileOutputStream out (screenshot.getSiblingFile (screenshot.getFileNameWithoutExtension() + "-" + win + ".png"));
                            if (out.openedOk()) { out.setPosition (0); out.truncate(); juce::PNGImageFormat().writeImageToStream (img, out); }
                            break;
                        }
            });
        }
        juce::Timer::callAfterDelay (wait, [this, screenshot]
        {
            auto img = createComponentSnapshot (getLocalBounds());
            juce::FileOutputStream out (screenshot);
            if (out.openedOk()) { out.setPosition (0); out.truncate(); juce::PNGImageFormat().writeImageToStream (img, out); }
            int sonadas = 0;
            for (auto& it : amQueue->items) if (it.played) ++sonadas;
            std::cout << "automix: en cola=" << (int) amQueue->items.size() << " sonadas=" << sonadas << " lanzadas=" << (int) am.played.size()
                      << " actual=" << amQueue->current << " crossfader=" << ctx.engine.global().crossfader.load()
                      << " estado=" << am.status.toStdString() << std::endl;
            stopEverything(); juce::JUCEApplication::getInstance()->quit();
        });
        return;
    }
    for (int d = 0; d < juce::jmin (2, files.size()); ++d) loadFile (d, juce::File (files[d]));
    if (files.size() > 0) library.addFavourite (juce::File (files[0]).getParentDirectory());
    auto& e = ctx.engine;
    // pruebas de la tanda 3
    const auto env = [] (const char* n) { return juce::SystemStats::getEnvironmentVariable (n, {}); };
    if (env ("TORNADJ_DEMO_FOUR").isNotEmpty())
    {
        setFourDecks (true);
        if (files.size() > 1 && env ("TORNADJ_DEMO_RADIO").isEmpty()) loadFile (2, juce::File (files[1]));
        juce::Timer::callAfterDelay (6500, [this] { ctx.showDeck (2); ctx.engine.send (CmdType::Play, 2); ctx.engine.send (CmdType::Sync, 2); });
    }
    if (const auto url = env ("TORNADJ_DEMO_RADIO"); url.isNotEmpty())
        juce::Timer::callAfterDelay (1500, [this, url, env]
        {
            radio::Station s; s.name = "Radio de prueba"; s.url = url; s.country = "Colombia";
            loadRadio (env ("TORNADJ_DEMO_FOUR").isNotEmpty() ? 2 : 1, s);
        });
    if (const auto preset = env ("TORNADJ_DEMO_PRESET"); preset.isNotEmpty())
    {
        const juce::File f (preset);
        const int n = ctx.midi.applyPreset (presets::parseMixxx (f.loadFileAsString(), f.getFileName()), true);
        std::cout << "preset: " << n << " controles asignados" << std::endl;
        for (int i = 0; i < (int) ctx.midi.actions().size(); ++i)
            if (ctx.midi.binding (i).type >= 0) std::cout << "  " << ctx.midi.actions()[(size_t) i].name << " = " << ctx.midi.describe (i) << std::endl;
        std::cout << "codificador de vídeo: " << video::bestEncoder() << std::endl;
    }
    if (env ("TORNADJ_DEMO_LYRICS").isNotEmpty())
        juce::Timer::callAfterDelay (4000, [this] { if (auto t = ctx.engine.getTrack (0)) makeLyrics (t->file); });
    if (const auto ask = env ("TORNADJ_DEMO_ASK"); ask.isNotEmpty())
        juce::Timer::callAfterDelay (3000, [this, ask]
        {
            ctx.props.getUserSettings()->setValue ("assistantLast", ask);
            ctx.props.getUserSettings()->setValue ("assistantUseAi", false);
            ctx.openAssistant();
            if (auto* c = windowContent (*assistantWindow))
                for (auto* ch : c->getChildren())
                    if (auto* b = dynamic_cast<juce::TextButton*> (ch); b != nullptr && b->getButtonText() == T ("Armar el set")) b->triggerClick();
        });
    if (env ("TORNADJ_DEMO_VOICE").isNotEmpty())
        juce::Timer::callAfterDelay (5500, [this] { setVoiceEnabled (true); });
    // prueba de perfiles: guarda uno con «Ondas verticales», vuelve a la Clásica y lo carga
    if (env ("TORNADJ_DEMO_PROFILE").isNotEmpty())
        juce::Timer::callAfterDelay (4000, [this]
        {
            useView (ViewLayout::preset (3));
            ctx.props.getUserSettings()->setValue ("brandName", "Bar La Prueba");
            const bool saved = saveProfile ("Prueba perfil");
            setSkin (SkinClassic); view = ViewLayout::preset (0);
            ctx.props.getUserSettings()->setValue ("brandName", "otro");
            const auto f = Library::dataDirectory().getChildFile ("perfiles").getChildFile ("Prueba perfil.tdjperfil");
            const bool applied = applyProfile (f);
            std::cout << "perfil: guardado=" << saved << " cargado=" << applied << " vista=" << skinName (skin) << " verticales=" << view.verticalWaves
                      << " marca=" << ctx.props.getUserSettings()->getValue ("brandName") << std::endl;
        });
    if (const auto q = env ("TORNADJ_DEMO_SEARCH"); q.isNotEmpty())
        juce::Timer::callAfterDelay (2500, [this, q] { library.setSearchText (q); });
    // prueba del saludo por voz: TORNADJ_DEMO_GREETING=archivo.wav (a los 3 s) y se anota cuánto baja la música
    if (const auto gf = env ("TORNADJ_DEMO_GREETING"); gf.isNotEmpty())
    {
        juce::Timer::callAfterDelay (3000, [this, gf] { announcer->playFile (juce::File (gf)); });
        for (int k = 1; k <= 16; ++k)
            juce::Timer::callAfterDelay (2000 + k * 300, [this, k]
            {
                std::cout << "saludo t=" << (2.0 + k * 0.3) << " duck=" << ctx.engine.duckNow.load() << " jingle=" << ctx.engine.jinglePlaying.load()
                          << " duckLevel=" << ctx.engine.global().duckLevel.load() << " master=" << ctx.engine.masterPeakL.exchange (0.0f) << std::endl;
            });
    }
    // prueba de la revisión de salud: TORNADJ_DEMO_HEALTH=a.mp3:b.mp3 (empieza a los 3 s, sin abrir el informe)
    if (const auto hp = env ("TORNADJ_DEMO_HEALTH"); hp.isNotEmpty())
        juce::Timer::callAfterDelay (3000, [this, hp] { healthCenter->check (juce::StringArray::fromTokens (hp, ":", {}), T ("la prueba"), false); });
    if (const auto win = env ("TORNADJ_DEMO_WINDOW"); win.isNotEmpty())
    {
        const int shotAt = juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_WAIT", "9500").getIntValue();
        // prueba del ripeo completo (con TORNADJ_CDPARANOIA de mentira): lee a los 4 s y ripea a los 7 s
        if (win == "riprun")
        {
            juce::Timer::callAfterDelay (4000, [this] { ctx.openRipCd(); ripWindow->readDisc(); });
            juce::Timer::callAfterDelay (7000, [this] { ripWindow->startRip(); });
        }
        // TORNADJ_DEMO_OPENAT: abrir la ventana antes (pruebas de minimizar / maximizar / cerrar)
        const int openAt = juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_OPENAT", juce::String (shotAt - 2500)).getIntValue();
        juce::Timer::callAfterDelay (openAt, [this, win]
        {
            if (win == "layout") showLayoutEditor();
            else if (win == "help") { help->setVisible (true); help->toFront (false); }
            else if (win == "settings") showSettingsWindow (ctx, this, juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_TAB", "0").getIntValue());
            else if (win == "checklist") showChecklist();
            else if (win == "jingles") showJingleStudio();
            else if (win == "wizard") showFirstRunWizard();
            else if (win == "eq") { auto* us = ctx.props.getUserSettings(); us->setValue ("masterEq", "4,3,1,0,-1,-1,0,1,3,3"); us->setValue ("masterEqOn", true); us->setValue ("masterEqPreset", 3); loadMasterEq (ctx); showMasterEq(); }
            else if (win == "radio") ctx.openRadios();
            else if (win == "import") ctx.openImport();
            else if (win == "plugins") ctx.openPlugins();
            else if (win == "voice") ctx.openVoice();
            else if (win == "controllers") ctx.openControllers();
            else if (win == "assistant") ctx.openAssistant();
            else if (win == "ai") ctx.openAi();
            else if (win == "remote") { if (! requestServer.isRunning()) requestServer.start (8765); ctx.openRemote(); }
            else if (win == "lights")
            {
                juce::String err; lightsSender.designer().mode = lights::Mode::Auto;
                lightsSender.start (lights::Output::ArtNet, "127.0.0.1", 0, err);
                ctx.openLights();
            }
            else if (win == "sync") { juce::String err; clockSender.startOsc ("127.0.0.1", 7000, err); ctx.openSync(); }
            else if (win == "school") ctx.openSchool();
            else if (win == "editor") ctx.openMixEditor();
            else if (win == "free") ctx.openFreeMusic();
            else if (win == "rip") { ctx.openRipCd(); ripWindow->readDisc(); }
            else if (win == "restaurar") ctx.openRestore (juce::StringArray (juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_FILE", {})));
            else if (win == "sonido") { juce::StringArray ps; for (auto& e : ctx.library.allEntries()) ps.add (e.path); ctx.openSoundLab (ps); }
            else if (win == "smartlist") library.smartListDialog();
            else if (win == "health") healthCenter->showReport();
            else if (win == "brand") videoPanel->showBrandEditor();
            else if (win == "vsampler")
            {
                video::Sources::Sample a; a.file = juce::File (juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_IMAGE", {})); a.loop = true; a.place = 1;
                if (a.file.existsAsFile()) videoMixer->sources().loadSample (0, a);
                video::Sources::Sample v; v.file = juce::File (juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_CLIP", {})); v.place = 1; v.beatSync = true;
                if (v.file.existsAsFile()) videoMixer->sources().loadSample (1, v);
                videoPanel->openVideoSampler();
                juce::Timer::callAfterDelay (800, [this] { videoMixer->sources().trigger (0); });
            }
            else if (win == "kbreak") videoMixer->sources().setKaraokeBreak ({}, { "Ana", "Luis", "Marta", "Pedro", "Sofía" }, true);
            else if (win == "vinyl") { ctx.engine.params (0).vinylOn.store (true); ctx.openVinyl(); }
            else if (win == "identify") IdentifyPanel::show (ctx, ctx.engine.getTrack (0) != nullptr ? ctx.engine.getTrack (0)->file : juce::File(), {}, {}, 0, {});
        });
        juce::Timer::callAfterDelay (shotAt - 300, [screenshot, win]
        {
            for (int i = juce::Desktop::getInstance().getNumComponents(); --i >= 0;)
                if (auto* dw = dynamic_cast<juce::ResizableWindow*> (juce::Desktop::getInstance().getComponent (i)))
                    if (dw->getContentComponent() != nullptr && dynamic_cast<MainComponent*> (dw->getContentComponent()) == nullptr && dw->isVisible())
                    {
                        auto img = dw->getContentComponent()->createComponentSnapshot (dw->getContentComponent()->getLocalBounds());
                        juce::FileOutputStream out (screenshot.getSiblingFile (screenshot.getFileNameWithoutExtension() + "-" + win + ".png"));
                        if (out.openedOk()) { out.setPosition (0); out.truncate(); juce::PNGImageFormat().writeImageToStream (img, out); }
                        break;
                    }
        });
    }
    juce::Timer::callAfterDelay (5000, [this, &e]
    {
        e.params (0).pitch.store (1.5f);
        e.send (CmdType::Play, 0);
        e.send (CmdType::Play, 1);
        e.send (CmdType::Hotcue, 0, 0);
        e.params (1).eqLow.store (-0.6f);
        e.params (1).filter.store (0.25f);
        e.params (0).fxOn.store (true);
        e.global().crossfader.store (0.35f);
        e.params (0).pfl.store (true);
    });
    juce::Timer::callAfterDelay (7000, [&e] { e.send (CmdType::Sync, 1); e.send (CmdType::Hotcue, 0, 1); e.send (CmdType::LoopAuto, 1); });
    if (juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_REC", {}).isNotEmpty())
    {
        ctx.props.getUserSettings()->setValue ("vRecord", true);
        juce::Timer::callAfterDelay (6000, [this] { toggleRecording(); });
        // durante la grabación de prueba, una mezcla de A a B con el crossfader (para el editor)
        juce::Timer::callAfterDelay (6200, [&e] { e.global().crossfader.store (0.0f); });
        for (int i = 0; i <= 30; ++i) juce::Timer::callAfterDelay (9000 + i * 100, [&e, i] { e.global().crossfader.store (i / 30.0f); });
        juce::Timer::callAfterDelay (14000, [this] { toggleRecording(); });
    }
    juce::Timer::callAfterDelay (8000, [this, &e]
    {
        decks[0]->showStemsTab (true);
        if (juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_BIGVIDEO", {}).isNotEmpty()) setBigVideo (true);
        const auto tab = juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_TAB", {});
        if (tab.isNotEmpty()) setSideTab (tab.getIntValue(), true);
        if (juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_KARAOKE", {}).isNotEmpty())
        {
            ctx.karaoke = true;
            videoMixer->showLyrics.store (true);
            videoMixer->setLyrics (0, Lyrics::parse ("[00:00.00]Esta es la letra de prueba\n[00:04.00]que sale en el karaoke\n[00:08.00]con su barrido de color\n[00:12.00]y la siguiente línea debajo"));
        }
        if (const auto out = juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_STREAM", {}); out.isNotEmpty() && videoPanel != nullptr)
            videoPanel->streamForTest (out, 5.0);
        if (const auto pq = juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_PALETTE", {}); pq.isNotEmpty())
        {
            ctx.tasks.begin (T ("Stems de IA: Ritmo 128")); ctx.tasks.progress (1, 0.42f, T ("trozo 5 de 12"));
            const int t2 = ctx.tasks.begin (T ("Letras de 12 canciones")); ctx.tasks.end (t2, T ("9 nuevas, 3 sin encontrar"));
            if (pq == "actividad") showActivity (header.get());
            else { palette->setBounds (getLocalBounds()); palette->open (pq); }
        }
        if (juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_BRAND", {}).isNotEmpty())
        {
            video::Mixer::Brand b;
            const auto mode = juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_BRAND", {});
            b.name = T ("Bar La Esquina"); b.tagline = T ("Bogotá · @laesquina");
            b.logo = juce::ImageCache::getFromMemory (BinaryData::icon256_png, BinaryData::icon256_pngSize);
            if (mode == "largo")
            {
                // lema largo y logo alargado con transparencia (pruebas del ajuste del texto y de la forma)
                b.tagline = T ("Bogotá · Calle 85 con 15 · Reservas 300 123 4567 · @laesquinabar · Jueves de salsa, viernes de crossover");
                juce::Image wide (juce::Image::ARGB, 1600, 600, true);
                { juce::Graphics g (wide); g.setColour (juce::Colour (0xffd4af37)); g.fillRoundedRectangle (40, 40, 1520, 520, 120);
                  g.setColour (juce::Colours::black); g.setFont (juce::FontOptions (380.0f, juce::Font::bold)); g.drawText ("LA ESQUINA", wide.getBounds(), juce::Justification::centred); }
                b.logo = wide; b.logoRound = false;
            }
            if (juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_BRANDCORNER", {}).isNotEmpty()) b.corner = 3;
            b.onScreen = true; b.onStream = false; b.corner = 0;
            videoMixer->setBrand (b);
        }
        e.params (0).stem[1].store (0.0f);    // sin batería
        e.params (1).keyShift.store (1.0f);
        e.send (CmdType::SamplerTrigger, 0, 1);
    });
    const int shotDelay = juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_WAIT", "9500").getIntValue();
    if (juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_MINI", {}).isNotEmpty())
        juce::Timer::callAfterDelay (shotDelay - 1500, [this, screenshot]
        {
            showMiniPlayer();
            juce::Timer::callAfterDelay (1000, [this, screenshot]
            {
                auto img = mini->createComponentSnapshot (mini->getLocalBounds());
                juce::FileOutputStream out (screenshot.getSiblingFile (screenshot.getFileNameWithoutExtension() + "-mini.png"));
                if (out.openedOk()) { out.setPosition (0); out.truncate(); juce::PNGImageFormat().writeImageToStream (img, out); }
                if (auto* dw = dynamic_cast<juce::DocumentWindow*> (getTopLevelComponent())) dw->setMinimised (false);
            });
        });
    juce::Timer::callAfterDelay (shotDelay, [this, screenshot]
    {
        for (int d = 0; d < kNumDecks; ++d)
            if (auto& rx = radioRx[(size_t) d]; rx != nullptr)
                std::cout << "radio plato " << deckLetter (d) << ": estado=" << rx->status().toStdString() << " cuadros=" << rx->framesReceived.load()
                          << " suena=" << ctx.engine.state (d).playing.load() << " tiempo=" << ctx.engine.state (d).position.load()
                          << " cortes=" << rx->stream->underruns.load() << std::endl;
        for (int d = 0; d < 2; ++d)
            if (auto t = ctx.engine.getTrack (d))
            {
                juce::StringArray secs; for (auto& s : t->analysis.sections) secs.add (structure::name (s.kind) + "@" + juce::String ((int) s.start));
                std::cout << "estructura " << deckLetter (d) << ": " << secs.joinIntoString (" ") << std::endl;
                if (Lyrics::cachedFileFor (t->file).existsAsFile()) std::cout << "letra " << deckLetter (d) << ": " << Lyrics::cachedFileFor (t->file).loadFileAsString().replace ("\n", " | ") << std::endl;
            }
        if (voiceState.heard.isNotEmpty())
            std::cout << "voz: oí «" << voiceState.heard.toStdString() << "» → " << voiceState.lastAction.toStdString()
                      << " · master=" << ctx.engine.global().master.load() << " · cola=" << (int) amQueue->items.size() << std::endl;
        if (ctx.fourDecks)
            std::cout << "4 platos: capas " << deckLetter (ctx.layer[0]) << "/" << deckLetter (ctx.layer[1]) << " C suena=" << ctx.engine.state (2).playing.load()
                      << " tempo C=" << ctx.engine.state (2).bpm.load() * ctx.engine.state (2).tempo.load() << std::endl;
        auto img = createComponentSnapshot (getLocalBounds());
        juce::FileOutputStream out (screenshot);
        if (out.openedOk()) { out.setPosition (0); out.truncate(); juce::PNGImageFormat().writeImageToStream (img, out); }
        if (juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_VIDEOSHOT", {}).isNotEmpty())
        {
            auto save = [&] (const juce::Image& im, const juce::String& suffix)
            {
                juce::FileOutputStream o (screenshot.getSiblingFile (screenshot.getFileNameWithoutExtension() + suffix));
                if (im.isValid() && o.openedOk()) { o.setPosition (0); o.truncate(); juce::PNGImageFormat().writeImageToStream (im, o); }
            };
            save (videoMixer->latest(), "-video.png");
            save (videoMixer->latestStream(), "-stream.png");
            save (videoMixer->latestScaled(), "-scaled.png");
        }
        std::cout << "tanda6: master=" << ctx.engine.global().master.load() << " xf=" << ctx.engine.global().crossfader.load() << " automix=" << am.on
                  << " luces=" << (int) lightsSender.framesSent.load() << " osc=" << (int) clockSender.oscSent.load() << " plato=" << liveDeck.load() << " cola=" << (int) amQueue->items.size() << std::endl;
        if (juce::SystemStats::getEnvironmentVariable ("TORNADJ_SHOT_SETTINGS", {}).isEmpty())
        {
            const int hold = juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_HOLD", "0").getIntValue();
            juce::Timer::callAfterDelay (juce::jmax (1, hold), [this] { stopEverything(); juce::JUCEApplication::getInstance()->quit(); });
            return;
        }
        // capturas de la ventana de ajustes (solo para la documentación)
        auto snapDialog = [screenshot] (const juce::String& suffix)
        {
            for (int i = juce::Desktop::getInstance().getNumComponents(); --i >= 0;)
                if (auto* dw = dynamic_cast<juce::DocumentWindow*> (juce::Desktop::getInstance().getComponent (i));
                    dw != nullptr && dw->getName().startsWith ("Ajustes"))
                {
                    auto* c = dw->getContentComponent();
                    auto im = c->createComponentSnapshot (c->getLocalBounds());
                    juce::FileOutputStream o (screenshot.getSiblingFile (screenshot.getFileNameWithoutExtension() + suffix + ".png"));
                    if (o.openedOk()) { o.setPosition (0); o.truncate(); juce::PNGImageFormat().writeImageToStream (im, o); }
                    return dw;
                }
            return (juce::DocumentWindow*) nullptr;
        };
        showSettingsWindow (ctx, this, 2);
        juce::Timer::callAfterDelay (1500, [snapDialog, this]
        {
            // prueba: la ventana de ajustes se puede maximizar
            for (int i = juce::Desktop::getInstance().getNumComponents(); --i >= 0;)
                if (auto* w = dynamic_cast<juce::DocumentWindow*> (juce::Desktop::getInstance().getComponent (i)); w != nullptr && w->getName().startsWith ("Ajustes"))
                {
                    const auto before = w->getBounds();
                    w->setFullScreen (true);
                    std::cout << "ajustes: botones=" << w->getDesktopWindowStyleFlags() << " maximizable=" << ((w->getDesktopWindowStyleFlags() & juce::ComponentPeer::windowHasMaximiseButton) != 0)
                              << " antes=" << before.toString() << " maximizada=" << w->isFullScreen() << std::endl;
                }
            if (auto* dw = snapDialog ("-midi"))
                if (auto* tabs = dynamic_cast<juce::TabbedComponent*> (windowContent (*dw))) tabs->setCurrentTabIndex (1);
            juce::Timer::callAfterDelay (800, [snapDialog, this]
            {
                if (auto* dw = snapDialog ("-mezcla"))
                    if (auto* tabs = dynamic_cast<juce::TabbedComponent*> (windowContent (*dw))) tabs->setCurrentTabIndex (0);
                juce::Timer::callAfterDelay (800, [snapDialog, this]
                {
                    if (auto* dw = snapDialog ("-audio"))
                        if (auto* tabs = dynamic_cast<juce::TabbedComponent*> (windowContent (*dw))) tabs->setCurrentTabIndex (3);
                    juce::Timer::callAfterDelay (1500, [snapDialog] { snapDialog ("-componentes"); });
                    juce::Timer::callAfterDelay (2200, [this] { stopEverything(); juce::JUCEApplication::getInstance()->quit(); });
                });
            });
        });
    });
}
void MainComponent::automixSkip()
{
    if (! am.on) setAutomix (true);
    if (am.on) { am.mixNow = true; amLog ("saltar a la siguiente"); }
}
} // namespace torna
