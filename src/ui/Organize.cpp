// TornaDJ — orden y organización: perfiles de evento, lista de comprobación antes del evento
// y asistente de primera configuración.
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "MainComponent.h"
#include "Fullscreen.h"
#include "../engine/Platform.h"
#include "../engine/StemSeparator.h"
#include "../engine/FFmpeg.h"
#include "library/Health.h"
#include "SettingsWindow.h"
#include "PartyWindows.h"
#include "engine/Components.h"
#include "engine/Lyrics.h"
#include "ai/AiTools.h"
#include "BinaryData.h"
#include "library/Export.h"
#include "voice/VoiceEngine.h"
#include "net/Http.h"

namespace torna
{
// =================================================================================== perfiles
namespace
{
juce::File profilesFolder() { return Library::dataDirectory().getChildFile ("perfiles"); }

/** Lo que NO va en un perfil: tus carpetas, el hardware de este equipo, claves y contraseñas. */
bool keepOutOfProfile (const juce::String& key)
{
    static const juce::StringArray never { "folders", "favFolders", "lastFolder", "recursive", "audioDevice", "miniPos", "miniOnTop",
                                           "assistantLast", "schoolDone", "jamendoKey", "acoustidKey", "firstRunDone", "activeProfile",
                                           "nativeTitleBar", "earDose", "earDoseDay", "stagePin", "remotePin", "wizardVersion", "levelAsked",
                                           "setupMode", "setupAreas", "profileStdDirty", "profileNoOffer", "profileAutoSave", "profileModel", "masterEqUser", "wheelControls",
                                           "treeOpenness", "menus5016Seen" };
    const auto k = key.toLowerCase();
    // también: la clave del modo bar (un perfil o «de fábrica» nunca desbloquea), el mando MIDI y el dibujo de este
    // equipo, y cualquier carpeta o ruta de este computador
    return never.contains (key) || k.contains ("pass") || k.contains ("token") || k.contains ("secret") || k.startsWith ("window")
        || k.startsWith ("lock") || k.startsWith ("wingeom") || k.startsWith ("midi") || k.startsWith ("winrenderer") || k.contains ("folder") || k.contains ("path")
        || k.contains ("pin");
}
}

namespace
{
/** Ajustes que cambian solos al usar TornaDJ (pestaña abierta, dosis del día…): van en el perfil, pero no cuentan como «cambios». */
bool volatileForProfile (const juce::String& key)
{
    static const juce::StringArray v { "sideTab", "earDate", "licColShown", "healthListen", "keylock0", "keylock1", "customLayout", "libOnly" };
    return v.contains (key) || key.startsWith ("schoolBest");
}
}

juce::Array<juce::File> MainComponent::savedProfiles()
{
    auto files = profilesFolder().findChildFiles (juce::File::findFiles, false, "*.tdjperfil");
    files.sort();
    return files;
}

bool MainComponent::saveProfile (const juce::String& name, const juce::File& to)
{
    auto* s = ctx.props.getUserSettings();
    s->setValue ("customLayout", view.toJson());   // la vista actual, aunque no se haya guardado todavía
    auto* root = new juce::DynamicObject();
    root->setProperty ("app", "TornaDJ");
    root->setProperty ("tipo", "perfil");
    root->setProperty ("nombre", name);
    root->setProperty ("creado", juce::Time::getCurrentTime().toISO8601 (true));
    auto* settings = new juce::DynamicObject();
    const auto& all = s->getAllProperties();
    for (int i = 0; i < all.size(); ++i)
        if (! keepOutOfProfile (all.getAllKeys()[i])) settings->setProperty (all.getAllKeys()[i], all.getAllValues()[i]);
    root->setProperty ("ajustes", juce::var (settings));
    root->setProperty ("automix", amQueue->settingsVar());
    root->setProperty ("luces", juce::JSON::parse (Library::dataDirectory().getChildFile ("luces.json")));
    // el logo viaja dentro del perfil: así se puede llevar a otro equipo
    if (const juce::File logo (s->getValue ("brandLogo")); logo.existsAsFile() && logo.getSize() < 3 * 1024 * 1024)
    {
        juce::MemoryBlock mb; logo.loadFileAsData (mb);
        root->setProperty ("logo", mb.toBase64Encoding());
        root->setProperty ("logoNombre", logo.getFileName());
    }
    const auto file = to != juce::File() ? to : profilesFolder().getChildFile (juce::File::createLegalFileName (name) + ".tdjperfil");
    file.getParentDirectory().createDirectory();
    return file.replaceWithText (juce::JSON::toString (juce::var (root), true));
}

bool MainComponent::applyProfile (const juce::File& f)
{
    const auto j = juce::JSON::parse (f);
    if (j["tipo"].toString() != "perfil") { notify (T ("Ese archivo no es un perfil de evento de TornaDJ")); return false; }
    auto* s = ctx.props.getUserSettings();
    if (auto* o = j["ajustes"].getDynamicObject())
        for (const auto& p : o->getProperties())
            if (! keepOutOfProfile (p.name.toString())) s->setValue (p.name.toString(), p.value);
    if (j.hasProperty ("logo"))
    {
        juce::MemoryBlock mb;
        if (mb.fromBase64Encoding (j["logo"].toString()))
        {
            auto dst = Library::dataDirectory().getChildFile ("marca").getChildFile (j["logoNombre"].toString().isNotEmpty() ? j["logoNombre"].toString() : juce::String ("logo.png"));
            dst.getParentDirectory().createDirectory();
            if (dst.replaceWithData (mb.getData(), mb.getSize())) s->setValue ("brandLogo", dst.getFullPathName());
        }
    }
    if (j["luces"].isArray())
    {
        Library::dataDirectory().getChildFile ("luces.json").replaceWithText (juce::JSON::toString (j["luces"]));
        lightsSender.setFixtures (LightsWindow::loadFixtures());
    }
    if (j["automix"].isObject()) { amQueue->setSettingsVar (j["automix"]); amQueue->save(); if (amPanel != nullptr) amPanel->refresh (am.on, am.status); }
    s->setValue ("activeProfile", j["nombre"].toString());
    afterProfileApplied (j["nombre"].toString());
    return true;
}

void MainComponent::afterProfileApplied (const juce::String& name)
{
    auto* s = ctx.props.getUserSettings();
    s->saveIfNeeded();
    // aplicarlo ya, sin reiniciar
    applySavedSettings (ctx);
    {
        auto& d = lightsSender.designer();
        d.mode = (lights::Mode) s->getIntValue ("lightsMode", 0);
        d.master = (float) s->getDoubleValue ("lightsMaster", 1.0);
        d.strobeOnDrop = s->getBoolValue ("lightsStrobe", true);
        lightsWindow.reset();   // se vuelve a abrir con lo nuevo
    }
    videoPanel->reloadFromSettings();
    if (s->getBoolValue ("fourDecks", false) != ctx.fourDecks) setFourDecks (s->getBoolValue ("fourDecks", false));
    if (const auto cl = s->getValue ("customLayout"); cl.isNotEmpty()) view = ViewLayout::fromJson (cl);
    setSkin (s->getIntValue ("skin", SkinClassic), false);
    resized();
    s->removeValue ("profileStdDirty");
    resetProfileBaseline();
    notify (T ("Perfil «") + name + T ("» cargado: vista, marca, luces, automix y ajustes"));
}

// ------------------------------------------------------------------ modelo de perfiles
juce::String MainComponent::profileFingerprint()
{
    const auto& all = ctx.props.getUserSettings()->getAllProperties();
    juce::StringArray parts;
    for (int i = 0; i < all.size(); ++i)
    {
        const auto k = all.getAllKeys()[i];
        if (keepOutOfProfile (k) || volatileForProfile (k)) continue;
        parts.add (k + "=" + all.getAllValues()[i]);
    }
    parts.sort (false);
    return parts.joinIntoString ("\n");
}

void MainComponent::resetProfileBaseline()
{
    profileBaseline = profileLastFp = profileFingerprint();
    profileHaveBaseline = true;
    profileDirty = false;
    profileStableSince = 0;
}

juce::String MainComponent::profileLabel() const
{
    const auto active = ctx.props.getUserSettings()->getValue ("activeProfile");
    return T ("Perfil: ") + (active.isEmpty() ? T ("Estándar") : active) + (profileDirty ? T (" (con cambios sin guardar)") : juce::String());
}

void MainComponent::checkProfileChanges()
{
    if (demoMode) return;
    auto* s = ctx.props.getUserSettings();
    // el asistente no cuenta: lo que se elige ahí es la configuración inicial, no «cambios»
    if (wizardWindow != nullptr) { profileHaveBaseline = false; return; }
    if (! profileHaveBaseline)
    {
        const auto active = activeProfileName (false);
        if (! s->getBoolValue ("profileModel", false))
        {
            // primera vez con perfiles nuevos: quien ya usaba TornaDJ sin perfil tiene ajustes suyos
            s->setValue ("profileModel", true);
            if (active.isEmpty() && s->getIntValue ("wizardVersion", 0) >= 2 && profileFingerprint().isNotEmpty())
                s->setValue ("profileStdDirty", true);
        }
        resetProfileBaseline();
        profileDirty = active.isEmpty() && s->getBoolValue ("profileStdDirty", false);
        return;
    }
    const auto fp = profileFingerprint();
    const auto now = juce::Time::getMillisecondCounter();
    const auto active = s->getValue ("activeProfile");
    if (fp == profileBaseline)
    {
        profileLastFp = fp;
        if (active.isNotEmpty()) profileDirty = false;   // se deshizo el cambio
        if (profileOfferPending) { profileOfferPending = false; offerSaveProfile(); }
        return;
    }
    // esperar a que deje de cambiar (al arrastrar un control cambia muchas veces)
    if (fp != profileLastFp || profileStableSince == 0) { profileLastFp = fp; profileStableSince = now; return; }
    if (now - profileStableSince < 2000) return;

    if (active.isNotEmpty() && activeProfileName (true).isNotEmpty())
    {
        if (s->getBoolValue ("profileAutoSave", true) && saveProfile (active)) { resetProfileBaseline(); return; }
        profileDirty = true;
        return;
    }
    // «Estándar»: no se toca nunca; se recuerda que hay cambios y se ofrece guardarlos (una vez por sesión)
    profileDirty = true;
    s->setValue ("profileStdDirty", true);
    profileBaseline = profileLastFp = fp;
    if (! profileOffered && ! s->getBoolValue ("profileNoOffer", false)) { profileOffered = true; profileOfferPending = true; }
    if (profileOfferPending) { profileOfferPending = false; offerSaveProfile(); }
}

void MainComponent::offerSaveProfile()
{
    // nunca en mitad de la música ni encima de otra pregunta: se espera a que no suene nada
    bool playing = false;
    for (int d = 0; d < kNumDecks; ++d) playing = playing || ctx.engine.state (d).playing.load();
    if (playing || isLocked() || juce::ModalComponentManager::getInstance()->getNumModalComponents() > 0) { profileOfferPending = true; return; }
    auto* w = new juce::AlertWindow (T ("¿Guardar tus cambios en un perfil?"),
        T ("Estás en «Estándar», el perfil de fábrica, que nunca cambia. Lo que acabas de cambiar ya funciona y se mantiene "
           "aunque cierres TornaDJ, pero no está guardado en ningún perfil.\n\n"
           "Si lo guardas como perfil (por ejemplo «Boda» o «Bar viernes»), a partir de ahí lo que cambies se guarda solo en ese perfil "
           "y puedes volver a él cuando quieras desde VISTA ▾ › Perfiles de evento, o pulsando «Perfil:» arriba."),
        juce::MessageBoxIconType::QuestionIcon);
    w->addTextEditor ("n", T ("Mi perfil"), T ("Nombre del perfil:"));
    w->addButton (T ("Guardar como perfil"), 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton (T ("Ahora no"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
    w->addButton (T ("No volver a preguntar"), 2);
    juce::Component::SafePointer<MainComponent> safe (this);
    w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w] (int r)
    {
        if (safe == nullptr) return;
        if (r == 2)
        {
            safe->ctx.props.getUserSettings()->setValue ("profileNoOffer", true);
            safe->notify (T ("No se volverá a preguntar. Para guardar un perfil: pulsa «Perfil:» arriba o VISTA ▾ › Perfiles de evento"));
        }
        if (r != 1) return;
        const auto n = w->getTextEditorContents ("n").trim();
        if (n.isNotEmpty()) safe->saveNewProfile (n);
    }), true);
}

bool MainComponent::saveNewProfile (const juce::String& n)
{
    auto* s = ctx.props.getUserSettings();
    if (! saveProfile (n)) { notify (T ("No se pudo guardar el perfil")); return false; }
    s->setValue ("activeProfile", juce::File::createLegalFileName (n));
    s->removeValue ("profileStdDirty");
    resetProfileBaseline();
    notify (T ("Perfil «") + n + T ("» guardado. Desde ahora, lo que cambies se guarda solo en él"));
    return true;
}

void MainComponent::askNewProfileName()
{
    auto* w = new juce::AlertWindow (T ("Nuevo perfil de evento"),
                                     T ("Guarda la vista, la marca (logo y nombre), las luces, el automix y los ajustes de sonido y vídeo.\n"
                                        "Ejemplos: «Boda», «Bar viernes», «Karaoke miércoles», «Fiesta infantil»."), juce::MessageBoxIconType::NoIcon);
    w->addTextEditor ("n", {}, T ("Nombre:"));
    w->addButton (T ("Guardar"), 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton (T ("Cancelar"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
    juce::Component::SafePointer<MainComponent> safe (this);
    w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w] (int r)
    {
        if (safe == nullptr || r != 1) return;
        const auto n = w->getTextEditorContents ("n").trim();
        if (n.isNotEmpty()) safe->saveNewProfile (n);
    }), true);
}

void MainComponent::showProfilesMenu (juce::Component* target)
{
    juce::PopupMenu m;
    addProfilesMenu (m);
    // el submenú «Perfiles de evento» directamente
    juce::PopupMenu::MenuItemIterator it (m);
    while (it.next())
        if (auto* sub = it.getItem().subMenu.get()) { sub->showMenuAsync (juce::PopupMenu::Options().withTargetComponent (target)); return; }
}

juce::String MainComponent::activeProfileName (bool tell)
{
    auto* s = ctx.props.getUserSettings();
    const auto active = s->getValue ("activeProfile");
    if (active.isEmpty()) return {};
    for (const auto& f : savedProfiles())
        if (f.getFileNameWithoutExtension() == active) return active;
    // se borró el archivo (a mano o desde otro equipo): se olvida el nombre; los ajustes siguen como estaban
    s->removeValue ("activeProfile");
    s->saveIfNeeded();
    if (tell)
        notify (T ("El perfil «") + active + T ("» ya no existe. Sigues con los ajustes que tenía; para volver a lo normal: VISTA ▾ › Perfiles de evento › Estándar (de fábrica)."));
    return {};
}

void MainComponent::applyFactoryProfile()
{
    auto* s = ctx.props.getUserSettings();
    // copia de lo que hay ahora, por si quieres volver
    const auto backup = T ("Antes de volver a lo de fábrica ") + juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H-%M");
    saveProfile (backup);
    const auto keys = s->getAllProperties().getAllKeys();
    for (const auto& k : keys)
        if (! keepOutOfProfile (k)) s->removeValue (k);
    amQueue->resetSettings();
    if (amPanel != nullptr) amPanel->refresh (am.on, am.status);
    s->removeValue ("activeProfile");
    view = ViewLayout();
    afterProfileApplied (T ("Estándar (de fábrica)"));
    notify (T ("Perfil «Estándar (de fábrica)» cargado. Lo que tenías quedó guardado como el perfil «") + backup + T ("»."));
}

void MainComponent::deleteProfile (const juce::File& f)
{
    const auto name = f.getFileNameWithoutExtension();
    juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, T ("Borrar el perfil"),
        T ("¿Borrar el perfil «") + name + T ("»? Va a la papelera. Los ajustes que tienes ahora no cambian."),
        T ("Borrar"), T ("Cancelar"), nullptr,
        juce::ModalCallbackFunction::create ([this, f, name] (int r)
        {
            if (r == 0) return;
            if (! f.moveToTrash()) f.deleteFile();
            activeProfileName (false);
            notify (T ("Perfil «") + name + T ("» borrado"));
        }));
}

void MainComponent::addProfilesMenu (juce::PopupMenu& m)
{
    juce::PopupMenu p;
    const auto active = activeProfileName (true);
    p.addItem (T ("Estándar (de fábrica)"), true, active.isEmpty(), [this]
    {
        juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, T ("Volver a lo de fábrica"),
            T ("La vista, la marca, el automix y los ajustes vuelven a como vienen de fábrica. Tu música, listas, "
               "curvas, restauraciones y carpetas no se tocan. Lo que tienes ahora se guarda antes como un perfil, por si quieres volver."),
            T ("Volver a lo de fábrica"), T ("Cancelar"), nullptr,
            juce::ModalCallbackFunction::create ([this] (int r) { if (r != 0) applyFactoryProfile(); }));
    });
    p.addSeparator();
    juce::PopupMenu del;
    for (const auto& f : savedProfiles())
    {
        const auto name = f.getFileNameWithoutExtension();
        p.addItem (name, true, name == active, [this, f] { applyProfile (f); });
        del.addItem (name, [this, f] { deleteProfile (f); });
    }
    if (del.getNumItems() == 0) p.addItem (T ("(todavía no hay perfiles guardados)"), false, false, nullptr);
    p.addSeparator();
    if (active.isNotEmpty())
        p.addItem (T ("Actualizar «") + active + T ("» con lo que tengo ahora"), [this, active]
        {
            const bool ok = saveProfile (active);
            if (ok) resetProfileBaseline();
            notify (ok ? T ("Perfil «") + active + T ("» actualizado") : T ("No se pudo guardar el perfil"));
        });
    p.addItem (T ("Guardar lo actual como perfil nuevo…"), [this] { askNewProfileName(); });
    if (active.isNotEmpty())
    {
        if (profileDirty)
            p.addItem (T ("Descartar los cambios (volver a cargar «") + active + T ("»)"), [this, active]
            {
                for (const auto& f : savedProfiles()) if (f.getFileNameWithoutExtension() == active) { applyProfile (f); return; }
            });
        const bool autoSave = ctx.props.getUserSettings()->getBoolValue ("profileAutoSave", true);
        p.addItem (T ("Guardar solo los cambios en el perfil activo (si no, se marcan «sin guardar» y tú decides)"), true, autoSave, [this, autoSave]
        {
            ctx.props.getUserSettings()->setValue ("profileAutoSave", ! autoSave);
            notify (! autoSave ? T ("Lo que cambies se guardará solo en el perfil activo")
                               : T ("Los cambios se marcarán «sin guardar»: usa «Actualizar» para guardarlos o «Descartar» para volver atrás"));
        });
    }
    else
        p.addItem (T ("Ofrecer guardar los cambios de «Estándar» como perfil"), true, ! ctx.props.getUserSettings()->getBoolValue ("profileNoOffer", false), [this]
        {
            auto* us = ctx.props.getUserSettings();
            us->setValue ("profileNoOffer", ! us->getBoolValue ("profileNoOffer", false));
        });
    p.addItem (T ("Exportar un perfil (para otro equipo)…"), [this]
    {
        auto fc = std::make_shared<juce::FileChooser> (T ("Exportar el perfil actual"),
                      juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile (
                          juce::File::createLegalFileName (ctx.props.getUserSettings()->getValue ("activeProfile", T ("Mi perfil"))) + ".tdjperfil"), "*.tdjperfil");
        fc->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting, [this, fc] (const juce::FileChooser& c)
        {
            auto f = c.getResult();
            if (f == juce::File()) return;
            f = f.withFileExtension ("tdjperfil");
            notify (saveProfile (ctx.props.getUserSettings()->getValue ("activeProfile", f.getFileNameWithoutExtension()), f) ? T ("Perfil exportado: ") + f.getFileName() : T ("No se pudo exportar"));
        });
    });
    p.addItem (T ("Importar un perfil…"), [this]
    {
        auto fc = std::make_shared<juce::FileChooser> (T ("Importar un perfil de evento"), juce::File::getSpecialLocation (juce::File::userDocumentsDirectory), "*.tdjperfil");
        fc->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this, fc] (const juce::FileChooser& c)
        {
            const auto f = c.getResult();
            if (! f.existsAsFile()) return;
            const auto dst = profilesFolder().getChildFile (f.getFileName());
            profilesFolder().createDirectory();
            if (f != dst) f.copyFileTo (dst);
            applyProfile (dst);
        });
    });
    if (del.getNumItems() > 0) p.addSubMenu (T ("Borrar un perfil"), del);
    p.addItem (T ("Abrir la carpeta de perfiles"), [] { profilesFolder().createDirectory(); openExternal (profilesFolder().getFullPathName()); });
    m.addSubMenu (T ("Perfiles de evento") + (active.isNotEmpty() ? T ("  (") + active + ")" : juce::String()), p);
}

// =================================================================================== lista de comprobación
namespace
{
struct CheckItem
{
    int level = 0;                  // 0 bien · 1 revisar · 2 problema
    juce::String title, detail, fixText;
    std::function<void()> fix;
};

class ChecklistContent : public juce::Component
{
public:
    ChecklistContent (std::function<std::vector<CheckItem>()> c) : compute (std::move (c))
    {
        again.setButtonText (T ("Comprobar otra vez"));
        again.onClick = [this] { refresh(); };
        addAndMakeVisible (again);
        view.setViewedComponent (&list, false);
        view.setScrollBarsShown (true, false);
        addAndMakeVisible (view);
        setSize (820, 640);
        refresh();
    }
    void refresh()
    {
        items = compute();
        buttons.clear();
        for (size_t i = 0; i < items.size(); ++i)
        {
            auto* b = buttons.add (new juce::TextButton (items[i].fixText));
            b->setVisible (items[i].fix != nullptr && items[i].fixText.isNotEmpty());
            auto fn = items[i].fix;
            b->onClick = [this, fn] { if (fn) fn(); juce::Timer::callAfterDelay (1500, [safe = juce::Component::SafePointer<ChecklistContent> (this)] { if (safe != nullptr) safe->refresh(); }); };
            list.addChildComponent (b);
        }
        resized();
        repaint();
    }
    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        int bad = 0, warn = 0;
        for (auto& it : items) { bad += it.level == 2; warn += it.level == 1; }
        g.setFont (uiFont (20.0f, true));
        g.setColour (bad > 0 ? colours::rec : warn > 0 ? colours::cue : colours::loop);
        g.drawText (bad > 0 ? T ("Hay ") + juce::String (bad) + T (" cosa(s) que arreglar antes del evento")
                    : warn > 0 ? T ("Todo funciona; ") + juce::String (warn) + T (" cosa(s) para revisar")
                               : T ("Todo listo para el evento"), 20, 14, getWidth() - 220, 30, juce::Justification::centredLeft);
    }
    void resized() override
    {
        again.setBounds (getWidth() - 190, 14, 170, 30);
        view.setBounds (getLocalBounds().withTrimmedTop (56));
        const int w = view.getMaximumVisibleWidth();
        int y = 0;
        rowH.clear();
        for (size_t i = 0; i < items.size(); ++i)
        {
            const int h = items[i].detail.length() > 90 ? 62 : 48;
            rowH.push_back (h);
            if (auto* b = buttons[(int) i]) b->setBounds (w - 200, y + (h - 28) / 2, 180, 28);
            y += h;
        }
        list.items = &items; list.heights = &rowH;
        list.setSize (w, juce::jmax (y, 10));
    }
private:
    struct List : juce::Component
    {
        const std::vector<CheckItem>* items = nullptr;
        const std::vector<int>* heights = nullptr;
        void paint (juce::Graphics& g) override
        {
            if (items == nullptr) return;
            int y = 0;
            for (size_t i = 0; i < items->size(); ++i)
            {
                const auto& it = (*items)[i];
                const int h = (*heights)[i];
                if (i % 2 == 1) { g.setColour (colours::well.withAlpha (0.5f)); g.fillRect (0, y, getWidth(), h); }
                const auto c = it.level == 2 ? colours::rec : it.level == 1 ? colours::cue : colours::loop;
                g.setColour (c);
                g.fillEllipse (20.0f, y + h / 2.0f - 9.0f, 18.0f, 18.0f);
                g.setColour (juce::Colours::black);
                g.setFont (uiFont (12.0f, true));
                g.drawText (it.level == 2 ? T ("✕") : it.level == 1 ? "!" : T ("✓"), 20, y + h / 2 - 9, 18, 18, juce::Justification::centred);
                g.setColour (colours::text);
                g.setFont (uiFont (14.5f, true));
                g.drawText (it.title, 52, y + 5, getWidth() - 270, 20, juce::Justification::centredLeft);
                g.setColour (colours::dim);
                g.setFont (uiFont (12.5f));
                g.drawFittedText (it.detail, 52, y + 25, getWidth() - 270, h - 28, juce::Justification::topLeft, 2);
                y += h;
            }
        }
    } list;
    std::function<std::vector<CheckItem>()> compute;
    std::vector<CheckItem> items;
    std::vector<int> rowH;
    juce::OwnedArray<juce::TextButton> buttons;
    juce::TextButton again;
    juce::Viewport view;
};

class ToolWindow : public juce::DocumentWindow
{
public:
    ToolWindow (const juce::String& title, juce::Component* content, std::function<void()> onClose)
        : juce::DocumentWindow (title, colours::panel, juce::DocumentWindow::allButtons), closed (std::move (onClose))
    {
        setUsingNativeTitleBar (true);
        setContentOwned (content, true);
        setResizable (true, false);
        setupToolWindow (*this);
    }
    void closeButtonPressed() override { if (closed) juce::MessageManager::callAsync (closed); }
    std::function<void()> closed;
};
} // namespace

void MainComponent::showChecklist()
{
    if (checklistWindow != nullptr) { checklistWindow->toFront (true); return; }
    juce::Component::SafePointer<MainComponent> safe (this);
    auto compute = [safe]() -> std::vector<CheckItem>
    {
        std::vector<CheckItem> out;
        if (safe == nullptr) return out;
        auto& self = *safe;
        auto& ctx = self.ctx;
        auto* s = ctx.props.getUserSettings();
        auto openSettings = [safe] (int tab) { return [safe, tab] { if (safe != nullptr) showSettingsWindow (safe->ctx, safe.getComponent(), tab); }; };
        // sonido
        if (auto* dev = ctx.devices.getCurrentAudioDevice())
        {
            const double ms = 1000.0 * dev->getCurrentBufferSizeSamples() / juce::jmax (1.0, dev->getCurrentSampleRate());
            out.push_back ({ ms > 25.0 ? 1 : 0, T ("Tarjeta de sonido: ") + dev->getName(),
                             juce::String (dev->getCurrentSampleRate() / 1000.0, 1) + T (" kHz, latencia ") + juce::String (ms, 1) + " ms"
                                 + (ms > 25.0 ? T (". Algo alta para mezclar a mano: baja el tamaño del búfer en Ajustes › Sonido.") : juce::String()),
                             T ("Ajustes de sonido"), openSettings (0) });
            const int ins = dev->getActiveInputChannels().countNumberOfSetBits();
            out.push_back ({ ins > 0 ? 0 : 1, T ("Micrófono"), ins > 0 ? juce::String (ins) + T (" entrada(s) activa(s) en la tarjeta")
                                                                     : T ("No hay ninguna entrada activa: el micrófono del sampler y del karaoke no sonará."),
                             T ("Activar una entrada"), openSettings (0) });
        }
        else out.push_back ({ 2, T ("Tarjeta de sonido"), T ("No hay salida de audio: elige tu tarjeta de sonido."), T ("Elegir la tarjeta"), openSettings (0) });
        const int hm = ctx.engine.global().headphoneMode.load();
        out.push_back ({ hm == 0 ? 1 : 0, T ("Auriculares"), hm == 0 ? T ("Sin salida de auriculares: no podrás preescuchar la siguiente canción (el automix no la necesita).")
                                                                      : T ("Preescucha configurada"), T ("Configurar"), openSettings (1) });
        // disco y memoria
        {
            const auto rec = recordingsFolder();
            const auto free = juce::File::getSpecialLocation (juce::File::userMusicDirectory).getBytesFreeOnVolume();
            const double gb = free / 1073741824.0;
            out.push_back ({ gb < 2 ? 2 : gb < 10 ? 1 : 0, T ("Espacio en disco"), juce::String (gb, 1) + T (" GB libres (una noche grabando audio ocupa ~1 GB; con vídeo, 5-10 GB)."),
                             T ("Abrir grabaciones"), [rec] { rec.createDirectory(); openExternal (rec.getFullPathName()); } });
            const juce::int64 avail = platform::availableMemoryKb(), total = platform::totalMemoryKb();   // Linux y Windows
            if (total > 0)
                out.push_back ({ avail < 1024 * 1024 ? 1 : 0, T ("Memoria (RAM)"), juce::String (avail / 1048576.0, 1) + T (" GB libres de ") + juce::String (total / 1048576.0, 1)
                                 + (avail < 1024 * 1024 ? T (" GB: cierra el navegador y otros programas.") : T (" GB")), {}, nullptr });
        }
        // componentes
        const bool ff = ffmpeg::available(), dm = stems::findDemucs().existsAsFile(), wh = aitools::lyricsInstalled();   // solo mirar archivos: nada de ejecutar programas en la interfaz
        out.push_back ({ ff ? 0 : 1, T ("FFmpeg (vídeo, MP3/M4A, emisión)"), ff ? T ("Instalado") : T ("Falta: sin él no hay vídeo ni grabación MP4."), T ("Componentes"), openSettings (3) });
        out.push_back ({ dm ? 0 : 1, T ("Demucs (stems de IA para el karaoke)"), dm ? T ("Instalado") : T ("Falta: el karaoke no podrá quitar la voz sin tocar la música."), T ("Componentes"), openSettings (3) });
        out.push_back ({ wh ? 0 : 1, T ("Whisper (letras de canciones sin letra)"), wh ? T ("Instalado") : T ("Opcional: escribe la letra de las canciones que no la tienen en Internet."), T ("Componentes"), openSettings (3) });
        // la música del evento: la cola del automix (dañadas, archivos que faltan, karaokes sin stems o letra, vídeos pesados)
        {
            int missing = 0, damaged = 0, unchecked = 0, noStems = 0, noLyrics = 0, heavyVideo = 0;
            juce::StringArray paths;
            for (const auto& it : safe->amQueue->items)
            {
                if (it.played) continue;
                paths.add (it.e.path);
                const juce::File f (it.e.path);
                if (! f.existsAsFile()) { ++missing; continue; }
                LibEntry le;
                if (safe->ctx.library.lookup (f, le))
                {
                    if (le.health < 0) ++unchecked;
                    else if (le.health >= 2 && ! le.healthOk) ++damaged;
                    for (const auto& is : health::decode (le.healthInfo).issues) if (is.kind == health::Issue::VideoHeavy) { ++heavyVideo; break; }
                }
                else ++unchecked;
                if (safe->ctx.karaoke)
                {
                    if (! stems::hasDemucsCache (f)) ++noStems;
                    if (! Lyrics::existsFor (f)) ++noLyrics;
                }
            }
            if (! paths.isEmpty())
            {
                const int lvl = missing + damaged > 0 ? 2 : (unchecked + noStems + noLyrics + heavyVideo > 0 ? 1 : 0);
                juce::StringArray d;
                d.add (juce::String (paths.size()) + T (" canciones por sonar"));
                if (missing) d.add (juce::String (missing) + T (" archivos ya no existen"));
                if (damaged) d.add (juce::String (damaged) + T (" dañadas (el automix las salta)"));
                if (unchecked) d.add (juce::String (unchecked) + T (" sin revisar"));
                if (safe->ctx.karaoke && noStems) d.add (juce::String (noStems) + T (" karaokes sin stems de IA"));
                if (safe->ctx.karaoke && noLyrics) d.add (juce::String (noLyrics) + T (" sin letra"));
                if (heavyVideo) d.add (juce::String (heavyVideo) + T (" vídeos pesados (conviene prepararlos a 720p)"));
                auto ctxp = &safe->ctx;
                out.push_back ({ lvl, T ("La música del evento (cola del automix)"), d.joinIntoString (" · ") + ".",
                                 unchecked > 0 ? T ("Revisar la música") : T ("Ver el informe"),
                                 [ctxp, paths, unchecked] { if (unchecked > 0) ctxp->checkHealth (paths, T ("la música del evento")); else ctxp->healthReport(); } });
            }
        }
        // guion del evento
        {
            juce::StringArray paths, missing, noLyrics, noStems;
            for (auto& m : self.eventScript.moments)
            {
                if (m.path.isEmpty()) continue;
                paths.addIfNotAlreadyThere (m.path);
                const juce::File f (m.path);
                if (! f.existsAsFile()) { missing.add (m.label.isNotEmpty() ? m.label : f.getFileName()); continue; }
                if (! Lyrics::existsFor (f)) noLyrics.add (m.path);
                if ((ctx.marks.get (m.path) & MediaMarks::HqStems) == 0) noStems.add (m.path);
            }
            if (paths.isEmpty())
                out.push_back ({ 0, T ("Guion del evento"), T ("Sin momentos con canción (pestaña EVENTO: entrada, vals, hora loca…)."), {}, nullptr });
            else
            {
                out.push_back ({ missing.isEmpty() ? 0 : 2, T ("Guion del evento: ") + juce::String (paths.size()) + T (" canciones"),
                                 missing.isEmpty() ? T ("Todos los archivos están en su sitio") : T ("No se encuentran: ") + missing.joinIntoString (", "),
                                 T ("Abrir el guion"), [safe] { if (safe != nullptr) safe->setSideTab (3, true); } });
                if (! noLyrics.isEmpty())
                    out.push_back ({ 1, T ("Canciones del guion sin letra: ") + juce::String (noLyrics.size()), T ("Para mostrar la letra en el vídeo hay que buscarla (se guarda para siempre)."),
                                     T ("Buscar las letras"), [safe, noLyrics] { if (safe != nullptr && safe->ctx.fetchLyrics) safe->ctx.fetchLyrics (noLyrics); } });
                if (! noStems.isEmpty())
                    out.push_back ({ 1, T ("Canciones del guion sin stems de IA: ") + juce::String (noStems.size()), T ("Para el karaoke de calidad (quitar solo la voz) conviene prepararlas antes."),
                                     dm ? T ("Preparar stems") : juce::String(), dm ? std::function<void()> ([safe, noStems] { if (safe != nullptr && safe->library.onPrepareStems) safe->library.onPrepareStems (noStems); }) : nullptr });
            }
        }
        // automix y biblioteca
        {
            int missing = 0; double secs = 0; int pending = 0;
            for (auto& it : self.amQueue->items) { if (it.played) continue; ++pending; secs += it.e.duration; if (! juce::File (it.e.path).existsAsFile()) ++missing; }
            out.push_back ({ missing > 0 ? 2 : pending == 0 ? 1 : 0, T ("Cola del automix"),
                             pending == 0 ? T ("Vacía: arrastra canciones o una lista a la pestaña AUTOMIX.")
                                          : juce::String (pending) + T (" canciones, ") + juce::String ((int) (secs / 60)) + T (" min")
                                            + (missing > 0 ? T (". ¡") + juce::String (missing) + T (" archivo(s) no se encuentran!") : juce::String()),
                             T ("Abrir el automix"), [safe] { if (safe != nullptr) safe->setSideTab (0, true); } });
            int total = 0, notAnalyzed = 0;
            for (const auto& e : ctx.library.allEntries()) { ++total; notAnalyzed += e.analyzed ? 0 : 1; }
            out.push_back ({ notAnalyzed > 0 ? 1 : 0, T ("Biblioteca: ") + juce::String (total) + T (" canciones"),
                             notAnalyzed > 0 ? juce::String (notAnalyzed) + T (" sin analizar (BPM, tono, silencios): el automix mezcla mejor con todo analizado.") : T ("Todo analizado"),
                             notAnalyzed > 0 ? T ("Analizar ahora") : juce::String(), [safe] { if (safe != nullptr) safe->library.analyzeLibrary(); } });
        }
        // vídeo y público
        {
            const bool karaoke = ctx.karaoke;
            const bool out2 = self.videoPanel->outputVisible();
            out.push_back ({ karaoke && ! out2 ? 1 : 0, T ("Pantalla de vídeo"), out2 ? T ("La salida de vídeo está abierta") :
                                 karaoke ? T ("El karaoke está encendido pero la ventana de vídeo para el público no está abierta.") : T ("Cerrada (ábrela si vas a usar proyector o TV)."),
                             out2 ? juce::String() : T ("Abrir la salida"), [safe] { if (safe != nullptr) safe->videoPanel->openOutput (false); } });
            const bool req = self.requestServer.isRunning();
            out.push_back ({ 0, T ("Peticiones y control desde el celular"), req ? T ("Encendido: el código QR está en FIESTA ▾ › Peticiones del público") : T ("Apagado (opcional)"),
                             req ? juce::String() : T ("Peticiones…"), [safe] { if (safe != nullptr && safe->ctx.openRequests) safe->ctx.openRequests(); } });
            const bool lim = s->getBoolValue ("limitOn", false);
            out.push_back ({ 0, T ("Límite de volumen por horario"), lim ? T ("Activo de ") + s->getValue ("limitFrom") + T (" a ") + s->getValue ("limitTo") : T ("Apagado"),
                             T ("Configurar"), openSettings (5) });
        }
        const auto prof = self.activeProfileName (false);
        out.push_back ({ 0, T ("Perfil de evento"), prof.isNotEmpty() ? T ("Cargado: «") + prof + T ("»") : T ("Ninguno (VISTA ▾ › Perfiles de evento: guarda vista, marca, luces y automix)."), {}, nullptr });
        return out;
    };
    checklistWindow = std::make_unique<ToolWindow> (T ("Lista de comprobación antes del evento"), new ChecklistContent (compute),
                                                    [safe] { if (safe != nullptr) safe->checklistWindow.reset(); });
    checklistWindow->centreAroundComponent (this, checklistWindow->getWidth(), checklistWindow->getHeight());
    checklistWindow->setVisible (true);
}

// =================================================================================== asistente de configuración
// Primer arranque (y AJUSTES ▾ › Asistente de configuración). Tres caminos:
//   Esencial      — sonido, música, grabaciones, CD/USB y una vista más limpia. Nada pesado que descargar.
//   Profesional   — además controladora, vídeo y segunda pantalla, componentes de IA, luces y emisión.
//   Personalizado — se marcan las partes (con «Marcar todo» es la configuración completa).
// El modo NO bloquea nada: todas las funciones siguen en los menús. Todo paso se puede saltar.
namespace
{
using Task = components::Installer::Task;

/** Instala en segundo plano, una detrás de otra, las tareas elegidas (sigue aunque se cierre el asistente). */
void runInstallQueue (juce::Component::SafePointer<MainComponent> owner, std::shared_ptr<std::vector<std::pair<Task, juce::String>>> q)
{
    if (owner == nullptr || q->empty()) return;
    auto& inst = components::sharedInstaller();
    if (inst.isBusy())   // otra instalación en marcha (Ajustes o la ventana de IA): esperar
    {
        juce::Timer::callAfterDelay (4000, [owner, q] { runInstallQueue (owner, q); });
        return;
    }
    const auto [task, name] = q->front();
    q->erase (q->begin());
    owner->notify (T ("Instalando ") + name + T ("… (en segundo plano; puedes seguir usando TornaDJ)"));
    const bool started = inst.start (task, {}, [owner, q, name] (bool ok, const juce::String& summary)
    {
        if (owner == nullptr) return;
        owner->notify ((ok ? T ("✓ ") : T ("✗ ")) + name + T (": ") + summary + (q->empty() ? juce::String() : T ("  ·  Sigue: ") + q->front().second));
        juce::Timer::callAfterDelay (1500, [owner, q] { runInstallQueue (owner, q); });
    });
    if (! started) { q->insert (q->begin(), { task, name }); juce::Timer::callAfterDelay (4000, [owner, q] { runInstallQueue (owner, q); }); }
}

class WizardContent : public juce::Component, private juce::Timer
{
public:
    enum PageId { Welcome = 0, Sound, Music, Cd, Controller, VideoScreen, Ai, Extras, View, Done, Leveling, NumPageIds };
    enum Mode { Essential = 0, Professional, Custom };

    WizardContent (MainComponent& o, AppContext& c, std::function<void()> finish) : owner (o), ctx (c), done (std::move (finish))
    {
        auto* s = ctx.props.getUserSettings();
        // ---- equipo: qué modo conviene
        cores = juce::SystemStats::getNumCpus();
        ramGb = juce::SystemStats::getMemorySizeInMegabytes() / 1024.0;
        avx = juce::SystemStats::hasAVX();
        weakPc = ramGb < 6.0 || cores < 4 || ! avx;
        mode = s->getIntValue ("setupMode", weakPc ? Essential : Professional);
        if (const auto dm = juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_MODE", {}); dm.isNotEmpty()) mode = dm.getIntValue();   // solo en pruebas

        const char* modeNames[] = { "Esencial", "Profesional", "Personalizado" };
        for (int i = 0; i < 3; ++i)
        {
            auto* b = modeBtns.add (new juce::ToggleButton (T (modeNames[i])));
            b->setRadioGroupId (78);
            b->setToggleState (mode == i, juce::dontSendNotification);
            b->onClick = [this, i] { if (modeBtns[i]->getToggleState()) { mode = i; rebuildPages(); resized(); repaint(); } };
            addChildComponent (b);
        }
        const char* areaNames[] = { "Sonido", "Música y grabaciones", "CD y USB", "Controladora", "Vídeo y segunda pantalla", "Componentes de IA", "Luces y emisión en directo", "Vista" };
        const juce::StringArray savedAreas = juce::StringArray::fromTokens (s->getValue ("setupAreas", "1,1,1,0,0,0,0,1"), ",", {});
        for (int i = 0; i < 8; ++i)
        {
            auto* b = areas.add (new juce::ToggleButton (T (areaNames[i])));
            b->setToggleState (savedAreas[i].getIntValue() != 0, juce::dontSendNotification);
            b->onClick = [this] { rebuildPages(); repaint(); };
            addChildComponent (b);
        }
        allBtn.setButtonText (T ("Marcar todo (configuración completa)"));
        allBtn.onClick = [this] { for (auto* a : areas) a->setToggleState (true, juce::dontSendNotification); rebuildPages(); repaint(); };
        addChildComponent (allBtn);
        skipBtn.setButtonText (T ("Ya conozco TornaDJ, saltar"));
        skipBtn.setTooltip (T ("Cierra el asistente sin cambiar nada. Se vuelve a abrir en AJUSTES ▾ › Asistente de configuración"));
        skipBtn.onClick = [this] { if (done) done(); };
        addChildComponent (skipBtn);

        // ---- sonido
        audio = std::make_unique<juce::AudioDeviceSelectorComponent> (ctx.devices, 0, 2, 2, 8, false, false, true, false);
        addChildComponent (*audio);
        testBtn.setButtonText (T ("Probar sonido"));
        testBtn.setTooltip (T ("Suena un tono corto por la salida elegida"));
        testBtn.onClick = [this] { ctx.devices.playTestSound(); };
        addChildComponent (testBtn);

        // ---- cómo suena la música (decide el usuario): volumen automático y sonido parejo
        levelAuto.setButtonText (T ("Volumen automático: todas las canciones suenan igual de fuertes"));
        levelAuto.setToggleState (s->getBoolValue ("autoGain", true), juce::dontSendNotification);
        levelTone.setButtonText (T ("Sonido parejo por género: corrige un poco graves y agudos para que suenen parecido"));
        levelTone.setToggleState (s->getBoolValue ("toneMatch", true), juce::dontSendNotification);
        for (auto* b : { &levelAuto, &levelTone })
        {
            b->onClick = [this]
            {
                auto* us = ctx.props.getUserSettings();
                us->setValue ("autoGain", levelAuto.getToggleState());
                us->setValue ("toneMatch", levelTone.getToggleState());
                us->setValue ("levelAsked", true);
                applySavedSettings (ctx);
                if (ctx.curvesChanged) ctx.curvesChanged();
            };
            addChildComponent (b);
        }

        // ---- música, vídeos y grabaciones
        folderBtn.setButtonText (T ("Elegir la carpeta de mi música…"));
        folderBtn.onClick = [this] { pickFolder (T ("¿Dónde está tu música?"), juce::File::userMusicDirectory, 0); };
        videoBtn.setButtonText (T ("Elegir la carpeta de mis vídeos musicales…"));
        videoBtn.onClick = [this] { pickFolder (T ("¿Dónde están tus vídeos musicales?"), juce::File::userMoviesDirectory, 1); };
        recBtn.setButtonText (T ("Cambiar la carpeta de mis grabaciones…"));
        recBtn.onClick = [this] { pickFolder (T ("¿Dónde guardo tus grabaciones (REC)?"), juce::File::userMusicDirectory, 2); };
        for (auto* b : { &folderBtn, &videoBtn, &recBtn }) addChildComponent (b);

        // ---- CD y USB
        burnToolsBtn.setButtonText (T ("Instalar las herramientas de grabación de CD"));
        burnToolsBtn.onClick = [this]
        {
            auto q = std::make_shared<std::vector<std::pair<Task, juce::String>>>();
            q->push_back ({ Task::InstallBurnTools, T ("las herramientas de grabación de CD") });
            runInstallQueue (&owner, q);
        };
        addChildComponent (burnToolsBtn);
        cdRefreshBtn.setButtonText (T ("Volver a buscar"));
        cdRefreshBtn.onClick = [this] { scanHardware(); repaint(); };
        addChildComponent (cdRefreshBtn);

        // ---- controladora
        midiBtn.setButtonText (T ("Abrir Controladoras (presets de más de 200 modelos)…"));
        midiBtn.onClick = [this] { showSettingsWindow (ctx, &owner, 3); };
        addChildComponent (midiBtn);
        midiRefreshBtn.setButtonText (T ("Volver a buscar"));
        midiRefreshBtn.onClick = [this] { scanHardware(); repaint(); };
        addChildComponent (midiRefreshBtn);

        // ---- vídeo y segunda pantalla
        videoSetBtn.setButtonText (T ("Abrir Vídeo y karaoke…"));
        videoSetBtn.onClick = [this] { showSettingsWindow (ctx, &owner, 1); };
        addChildComponent (videoSetBtn);

        // ---- IA
        struct AiItem { Task task; const char* name; const char* what; int mb; };
        const AiItem items[] = {
            { Task::InstallFfmpeg,      "FFmpeg",                       "vídeo, karaoke con vídeo, MP3/M4A y emisión en directo", 120 },
            { Task::InstallDemucs,      "Demucs (stems)",               "separa voz, batería, bajo y melodía: karaoke de verdad", 2600 },
            { Task::InstallLyricsAi,    "Whisper (letras)",             "escribe y sincroniza la letra de las canciones que no la tienen", 1600 },
            { Task::InstallPiper,       "Voces naturales (Piper)",      "el locutor y los saludos con voz humana", 150 },
            { Task::InstallOllama,      "Asistente DJ (Ollama)",        "arma un set con una frase («una hora de salsa para empezar suave»)", 2500 },
            { Task::InstallVoice,       "Control por voz (Vosk)",       "«TornaDJ, siguiente canción», sin Internet", 300 },
            { Task::InstallFingerprint, "Identificar canciones",        "reconoce canciones sin etiquetas por su sonido (AcoustID)", 5 } };
        for (const auto& it : items)
        {
            aiTasks.push_back (it.task);
            aiNames.add (T (it.name));
            aiMb.push_back (it.mb);
            auto* b = aiBoxes.add (new juce::ToggleButton (T (it.name) + T (" — ") + T (it.what) + T ("  (") + sizeText (it.mb) + T (")")));
            b->onClick = [this] { repaint(); };
            addChildComponent (b);
        }
        installBtn.setButtonText (T ("Instalar lo marcado (en segundo plano)"));
        setAccent (installBtn, colours::loop);
        installBtn.onClick = [this] { installSelected(); };
        addChildComponent (installBtn);
        aiSetBtn.setButtonText (T ("Abrir Componentes…"));
        aiSetBtn.onClick = [this] { showSettingsWindow (ctx, &owner, 4); };
        addChildComponent (aiSetBtn);

        // ---- luces y emisión
        lightsBtn.setButtonText (T ("Luces, emisión de audio y peticiones…"));
        lightsBtn.onClick = [this] { showSettingsWindow (ctx, &owner, 2); };
        streamBtn.setButtonText (T ("Emitir el vídeo en directo (YouTube, Twitch…)…"));
        streamBtn.onClick = [this] { showSettingsWindow (ctx, &owner, 1); };
        addChildComponent (lightsBtn); addChildComponent (streamBtn);

        // ---- vista
        const char* names[] = { "Clásica: la de siempre, todo a la vista", "Pro: ondas grandes para mezclar a mano", "Karaoke: vídeo grande y letra",
                                "Escenario: botones grandes para quien no es DJ", "Táctil: todo más grande, para dedos" };
        for (int i = 0; i < 5; ++i)
        {
            auto* b = skins.add (new juce::ToggleButton (T (names[i])));
            b->setRadioGroupId (77);
            b->setToggleState (owner.getSkin() == i, juce::dontSendNotification);
            b->onClick = [this, i] { if (skins[i]->getToggleState()) owner.setSkin (i); };
            addChildComponent (b);
        }
        essentialBox.setButtonText (T ("Vista esencial, más limpia: sin la pestaña VÍDEO, sin los pads de STEMS y sin EN VIVO (siguen en los menús)"));
        essentialBox.setToggleState (owner.isEssentialView(), juce::dontSendNotification);
        essentialBox.onClick = [this] { essentialTouched = true; owner.setEssentialView (essentialBox.getToggleState()); };
        addChildComponent (essentialBox);

        // ---- final
        checkBtn.setButtonText (T ("Abrir la lista de comprobación"));
        checkBtn.onClick = [this] { owner.showChecklist(); };
        manualBtn.setButtonText (T ("Abrir el manual"));
        manualBtn.onClick = [this] { owner.openManual(); };
        addChildComponent (checkBtn); addChildComponent (manualBtn);

        back.setButtonText (T ("‹ Atrás")); next.setButtonText (T ("Siguiente ›"));
        setAccent (next, colours::loop);
        back.onClick = [this] { show (pos - 1); };
        next.onClick = [this] { if (pos >= (int) pages.size() - 1) { saveChoices(); if (done) done(); } else show (pos + 1); };
        addAndMakeVisible (back); addAndMakeVisible (next);
        logo = juce::ImageCache::getFromMemory (BinaryData::icon256_png, BinaryData::icon256_pngSize);

        scanHardware();
        checkOllama();
        setSize (820, 640);
        rebuildPages();
        show (juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_PAGE", "0").getIntValue());   // 0 normalmente (otro, solo en pruebas)
        startTimer (2000);   // los ✓ de los componentes se actualizan mientras se instalan
    }
    ~WizardContent() override { saveChoices(); }

    void show (int p)
    {
        pos = juce::jlimit (0, (int) pages.size() - 1, p);
        const int id = pages[(size_t) pos];
        if (id == Ai) refreshAi();
        if (id == View && ! essentialTouched)
        {
            // el modo propone la vista: Esencial → limpia; Profesional → completa (se puede cambiar aquí mismo)
            const bool want = mode == Essential;
            if (mode != Custom && want != owner.isEssentialView()) owner.setEssentialView (want, true);
            essentialBox.setToggleState (owner.isEssentialView(), juce::dontSendNotification);
        }
        if (id == Done) saveChoices();
        for (int i = 0; i < 3; ++i) modeBtns[i]->setVisible (id == Welcome);
        for (auto* a : areas) a->setVisible (id == Welcome && mode == Custom);
        allBtn.setVisible (id == Welcome && mode == Custom);
        skipBtn.setVisible (id == Welcome);
        audio->setVisible (id == Sound); testBtn.setVisible (id == Sound);
        levelAuto.setVisible (id == Leveling); levelTone.setVisible (id == Leveling);
        if (id == Leveling) ctx.props.getUserSettings()->setValue ("levelAsked", true);
        folderBtn.setVisible (id == Music); recBtn.setVisible (id == Music);
        videoBtn.setVisible (id == Music && wantsVideo());
        burnToolsBtn.setVisible (id == Cd && burnMissing.isNotEmpty()); cdRefreshBtn.setVisible (id == Cd);
        midiBtn.setVisible (id == Controller); midiRefreshBtn.setVisible (id == Controller);
        videoSetBtn.setVisible (id == VideoScreen);
        for (auto* b : aiBoxes) b->setVisible (id == Ai);
        installBtn.setVisible (id == Ai); aiSetBtn.setVisible (id == Ai);
        lightsBtn.setVisible (id == Extras); streamBtn.setVisible (id == Extras);
        for (auto* b : skins) b->setVisible (id == View);
        essentialBox.setVisible (id == View);
        checkBtn.setVisible (id == Done); manualBtn.setVisible (id == Done);
        back.setVisible (pos > 0);
        next.setButtonText (pos == (int) pages.size() - 1 ? T ("Terminar") : pos == 0 ? T ("Empezar ›") : T ("Siguiente ›"));
        resized(); repaint();
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        const int id = pages[(size_t) pos];
        const int n = (int) pages.size();
        g.setColour (colours::dim);
        g.setFont (uiFont (12.0f, true));
        g.drawText (T ("PASO ") + juce::String (pos + 1) + T (" DE ") + juce::String (n)
                    + (pos > 0 ? T ("   ·   ") + modeName().toUpperCase() : juce::String()), 30, 18, 420, 18, juce::Justification::centredLeft);
        for (int i = 0; i < n; ++i)
        {
            g.setColour (i <= pos ? colours::loop : colours::line);
            g.fillRoundedRectangle (getWidth() - 30.0f - (n - i) * 30.0f, 22.0f, 24.0f, 6.0f, 3.0f);
        }
        g.setColour (colours::text);
        g.setFont (uiFont (24.0f, true));
        g.drawText (title (id), 30, 44, getWidth() - 60, 36, juce::Justification::centredLeft);
        g.setFont (uiFont (14.5f));
        g.setColour (colours::text.withAlpha (0.85f));
        auto body = [&] (const juce::String& t, int y, int h, int w = -1)
        { g.drawFittedText (t, 30, y, w < 0 ? getWidth() - 60 : w, h, juce::Justification::topLeft, 40, 1.0f); };

        switch (id)
        {
            case Welcome:
            {
                body (T ("Elige cómo vas a usar TornaDJ. Nada queda bloqueado: todas las funciones siguen en los menús y este asistente "
                         "se vuelve a abrir en AJUSTES ▾ › Asistente de configuración."), 86, 44, getWidth() - 220);
                g.drawImageWithin (logo, getWidth() - 160, 84, 120, 120, juce::RectanglePlacement::centred);
                const char* desc[] = {
                    "Mezclar, automix, biblioteca, grabar la mezcla, pasar CD a música, quemar CD y copiar a USB o carpetas. Vista más limpia y nada pesado que descargar.",
                    "Todo lo anterior más controladora, vídeo y karaoke en segunda pantalla, componentes de IA (stems, letras, voces, asistente, control por voz), luces y emisión.",
                    "Tú eliges qué partes configurar. Con «Marcar todo» es la configuración completa." };
                g.setFont (uiFont (13.0f));
                for (int i = 0; i < 3; ++i)
                {
                    g.setColour (colours::text.withAlpha (0.72f));
                    g.drawFittedText (T (desc[i]), 60, modeBtns[i]->getBottom() + 2, getWidth() - (i == 0 ? 240 : 100), 36, juce::Justification::topLeft, 2, 1.0f);
                }
                // recomendación según el equipo
                g.setFont (uiFont (13.0f, true));
                g.setColour (weakPc ? colours::cue : colours::loop);
                const juce::String pc = T ("Tu equipo: ") + juce::String (cores) + T (" núcleos, ") + juce::String (ramGb, 1) + T (" GB de RAM")
                                        + (avx ? juce::String() : T (", sin AVX")) + T (".  ");
                g.drawFittedText (pc + (weakPc ? T ("Recomendado: Esencial (la IA iría muy lenta o no funcionaría en este equipo).")
                                               : T ("Puede con todo: Profesional o Personalizado.")),
                                  30, getHeight() - 104, getWidth() - 60, 36, juce::Justification::topLeft, 2);
                break;
            }
            case Sound:
                body (T ("Elige la salida. Pulsa «Probar sonido»: debe oírse un tono corto. Si tienes una tarjeta de DJ con 4 salidas, en AJUSTES ▾ › Ajustes › Sonido › "
                         "Mezcla y auriculares mandas la preescucha a los canales 3 y 4."), 86, 60);
                break;
            case Leveling:
                body (T ("TornaDJ puede ayudar a que tu música suene pareja. Nada de esto cambia tus archivos: solo lo que sale por los parlantes, "
                         "y se puede cambiar cuando quieras en AJUSTES ▾ › Ajustes › Lo que TornaDJ hace solo."), 86, 50);
                g.setColour (colours::text.withAlpha (0.75f));
                body (T ("Volumen automático: sube un poco las canciones grabadas bajito y baja las muy fuertes. Recomendado casi siempre."),
                      levelAuto.getBottom() + 2, 40, getWidth() - 90);
                body (T ("Sonido parejo: si una canción tiene muchos más graves o agudos que las de su género, se los corrige un poco (nunca más de 4 dB). "
                         "Útil con música de muchas fuentes (discos, casetes, Internet). Si prefieres que cada canción suene exactamente como su archivo, apágalo."),
                      levelTone.getBottom() + 2, 60, getWidth() - 90);
                break;
            case Music:
            {
                juce::String t = T ("TornaDJ analiza en segundo plano lo que añadas: BPM, tono, silencios y volumen. Puedes añadir más carpetas después con «+ Añadir carpeta».");
                body (t, 86, 60);
                g.setColour (colours::text.withAlpha (0.85f));
                juce::String info = T ("Las grabaciones (REC) se guardan en:\n") + recordingsFolder().getFullPathName();
                if (! chosen.isEmpty()) info << T ("\n\nAñadidas:\n") << chosen.joinIntoString ("\n");
                body (info, recBtn.getBottom() + 14, getHeight() - recBtn.getBottom() - 90);
                break;
            }
            case Cd:
            {
                juce::String t;
                if (drives.isEmpty()) t = T ("No se encontró ninguna unidad de CD/DVD. Si tienes una externa, conéctala y pulsa «Volver a buscar». "
                                             "Sin unidad igualmente puedes copiar música a USB o carpetas.");
                else t = T ("Unidad de CD/DVD encontrada: ") + drives.joinIntoString (", ") + T (".\n")
                         + (burnMissing.isEmpty() ? T ("✓ Todo listo para pasar CD a música (MÚSICA ▾ › Pasar un CD a mi música) y grabar CD.")
                                                  : T ("Para grabar CD falta instalar una herramienta libre (") + burnMissing + T ("): pulsa el botón de abajo (pedirá tu contraseña)."));
                t << T ("\n\nCopiar a USB o a una carpeta: clic derecho en una lista o selección › Exportar. Para el coche: en MP3 y con números en orden. "
                        "Grabar un CD: clic derecho › Grabar en CD (de audio, hasta 80 min; o de datos en MP3, horas de música).");
                body (t, 86, 150);
                break;
            }
            case Controller:
            {
                juce::String t = midiIns.isEmpty() ? T ("No hay ninguna controladora MIDI conectada. Conéctala por USB y pulsa «Volver a buscar»; si no tienes, puedes saltar este paso.")
                                                   : T ("Conectadas:\n•  ") + midiIns.joinIntoString ("\n•  ")
                                                     + T ("\n\nEn Controladoras eliges el preset de tu modelo (más de 200, los libres de Mixxx) o asignas cada botón con «Aprender».");
                body (t, 86, 150);
                break;
            }
            case VideoScreen:
            {
                juce::String t = T ("Pantallas conectadas: ") + juce::String (screens) + T (".\n")
                                 + (screens > 1 ? T ("✓ Puedes mandar el vídeo y el karaoke a la segunda pantalla o proyector: pestaña VÍDEO › Salida (se abre a pantalla completa en la otra pantalla).")
                                                : T ("Solo hay una pantalla. Conecta el proyector o la TV antes del evento: la salida de vídeo se abre en la segunda pantalla."))
                                 + T ("\n\nLos vídeos musicales (MP4, MKV, WEBM…) van a la biblioteca como cualquier canción: suenan y se ven. ")
                                 + T ("En Vídeo y karaoke ajustas la letra en pantalla, las transiciones y tu marca (logo y nombre).");
                body (t, 86, 140);
                break;
            }
            case Ai:
            {
                const juce::int64 freeB = juce::File::getSpecialLocation (juce::File::userHomeDirectory).getBytesFreeOnVolume();
                int sel = 0;
                for (size_t i = 0; i < aiTasks.size(); ++i) if (aiBoxes[(int) i]->getToggleState() && aiBoxes[(int) i]->isEnabled()) sel += aiMb[i];
                body (T ("Gratis y libres; funcionan en tu equipo, sin enviar nada a Internet. Marca lo que quieras: se instala en segundo plano, una cosa detrás de otra, "
                         "aunque cierres el asistente. Los marcados con ✓ ya están instalados."), 86, 44);
                g.setFont (uiFont (13.0f, true));
                const double freeGb = freeB / 1073741824.0;
                g.setColour (sel / 1024.0 > freeGb - 2.0 ? colours::cue : colours::dim);
                g.drawText (T ("Seleccionado: ") + sizeText (sel) + T ("  ·  Libre en el disco: ") + juce::String (freeGb, 1) + T (" GB")
                            + (weakPc ? T ("  ·  Ojo: en este equipo la IA puede ir muy lenta") : juce::String()),
                            30, installBtn.getY() - 26, getWidth() - 60, 20, juce::Justification::centredLeft);
                break;
            }
            case Extras:
                body (T ("Luces al ritmo: DMX (Art-Net, sACN) y tiras WLED siguen la música.\n"
                         "Emisión: tu mezcla como radio por Internet (Icecast) o el vídeo en directo en YouTube, Twitch o Facebook.\n"
                         "Peticiones: un código QR para que el público pida canciones desde el celular.\n\n"
                         "Todo es opcional; si no lo usas, salta este paso."), 86, 150);
                break;
            case View:
                body (T ("Todas las vistas tienen las mismas funciones. Puedes crear la tuya arrastrando paneles (VISTA ▾ › Editor de vista, Ctrl+E)."), 86, 44);
                break;
            default:
            {
                juce::StringArray pend;
                if (ctx.devices.getCurrentAudioDevice() == nullptr) pend.add (T ("Elegir la tarjeta de sonido (AJUSTES ▾ › Ajustes › Sonido)."));
                if (ctx.library.allEntries().empty() && chosen.isEmpty()) pend.add (T ("Añadir la carpeta de tu música (+ Añadir carpeta, en la biblioteca)."));
                if (hasPage (Cd) && ! drives.isEmpty() && burnMissing.isNotEmpty()) pend.add (T ("Instalar la herramienta de grabación de CD (") + burnMissing + T (")."));
                if (hasPage (Ai))
                {
                    const auto* inst = &components::sharedInstaller();
                    if (inst->isBusy()) pend.add (T ("Hay componentes instalándose en segundo plano: te avisa al terminar cada uno."));
                }
                juce::String t = pend.isEmpty() ? T ("✓ Todo listo. ") : T ("Queda pendiente:\n•  ") + pend.joinIntoString ("\n•  ") + T ("\n\n");
                t << T ("Antes de cada evento, la lista de comprobación (Ctrl+T) revisa sonido, micrófono, disco, componentes, el guion y la cola del automix. ")
                  << T ("Para cada tipo de evento guarda un perfil: VISTA ▾ › Perfiles de evento.\n\n")
                  << T ("Atajos más útiles: Ctrl+K busca cualquier canción o acción; F1 muestra todos los atajos.");
                body (t, 86, 190);
                break;
            }
        }
    }

    void resized() override
    {
        const int w = getWidth() - 60;
        for (int i = 0; i < modeBtns.size(); ++i) modeBtns[i]->setBounds (30, 150 + i * 66, 260, 26);
        // personalizado: las partes en dos columnas, debajo de los modos
        for (int i = 0; i < areas.size(); ++i) areas[i]->setBounds (60 + (i % 2) * 300, 352 + (i / 2) * 26, 290, 24);
        allBtn.setBounds (60, 352 + 4 * 26 + 2, 300, 28);
        skipBtn.setBounds (30, getHeight() - 56, 240, 36);
        audio->setBounds (20, 140, w + 20, 150);
        testBtn.setBounds (30, 300, 180, 34);
        levelAuto.setBounds (30, 150, w, 28);
        levelTone.setBounds (30, 230, w, 28);
        folderBtn.setBounds (30, 150, 380, 34);
        videoBtn.setBounds (30, 190, 380, 34);
        recBtn.setBounds (30, videoBtn.isVisible() ? 230 : 190, 380, 34);
        burnToolsBtn.setBounds (30, 250, 380, 34);
        cdRefreshBtn.setBounds (420, 250, 160, 34);
        if (! burnToolsBtn.isVisible()) cdRefreshBtn.setBounds (30, 250, 160, 34);
        midiBtn.setBounds (30, 250, 420, 34); midiRefreshBtn.setBounds (460, 250, 160, 34);
        videoSetBtn.setBounds (30, 240, 300, 34);
        for (int i = 0; i < aiBoxes.size(); ++i) aiBoxes[i]->setBounds (30, 140 + i * 34, w, 30);
        installBtn.setBounds (30, 140 + aiBoxes.size() * 34 + 34, 330, 34);
        aiSetBtn.setBounds (370, installBtn.getY(), 200, 34);
        lightsBtn.setBounds (30, 250, 380, 34); streamBtn.setBounds (30, 292, 380, 34);
        for (int i = 0; i < skins.size(); ++i) skins[i]->setBounds (30, 140 + i * 36, w, 30);
        essentialBox.setBounds (30, 140 + 5 * 36 + 16, w, 30);
        checkBtn.setBounds (30, 290, 260, 36); manualBtn.setBounds (300, 290, 200, 36);
        next.setBounds (getWidth() - 170, getHeight() - 56, 140, 36);
        back.setBounds (getWidth() - 320, getHeight() - 56, 140, 36);
    }

private:
    void timerCallback() override
    {
        if (! isShowing()) return;
        const int id = pages[(size_t) pos];
        if (id == Ai) { refreshAi(); repaint(); }
        if (++ticks % 5 == 0) checkOllama();
    }

    juce::String modeName() const { return mode == Essential ? T ("Esencial") : mode == Professional ? T ("Profesional") : T ("Personalizado"); }
    static juce::String sizeText (int mb) { return mb >= 1000 ? juce::String (mb / 1024.0, 1) + T (" GB aprox.") : juce::String (mb) + T (" MB aprox."); }
    bool hasPage (int id) const { return std::find (pages.begin(), pages.end(), id) != pages.end(); }
    bool wantsVideo() const { return hasPage (VideoScreen); }

    juce::String title (int id) const
    {
        switch (id)
        {
            case Welcome:     return T ("Bienvenido a TornaDJ");
            case Sound:       return T ("Tu tarjeta de sonido");
            case Music:       return T ("Tu música y tus grabaciones");
            case Cd:          return T ("CD y memorias USB");
            case Controller:  return T ("Controladora");
            case VideoScreen: return T ("Vídeo y segunda pantalla");
            case Ai:          return T ("Componentes de IA");
            case Extras:      return T ("Luces y emisión en directo");
            case View:        return T ("¿Cómo quieres ver TornaDJ?");
            case Leveling:    return T ("¿Cómo quieres que suene tu música?");
            default:          return T ("¡Listo!");
        }
    }

    void rebuildPages()
    {
        const int cur = pages.empty() ? Welcome : pages[(size_t) pos];
        pages.clear();
        pages.push_back (Welcome);
        if (mode == Essential) for (int p : { Sound, Leveling, Music, Cd, View }) pages.push_back (p);
        else if (mode == Professional) for (int p : { Sound, Leveling, Music, Cd, Controller, VideoScreen, Ai, Extras, View }) pages.push_back (p);
        else
        {
            const int map[] = { Sound, Music, Cd, Controller, VideoScreen, Ai, Extras, View };
            for (int i = 0; i < 8; ++i)
            {
                if (areas[i]->getToggleState()) pages.push_back (map[i]);
                if (map[i] == Sound && areas[i]->getToggleState()) pages.push_back (Leveling);   // va con el sonido
            }
        }
        pages.push_back (Done);
        const auto it = std::find (pages.begin(), pages.end(), cur);
        pos = it == pages.end() ? 0 : (int) (it - pages.begin());
        for (auto* a : areas) a->setVisible (cur == Welcome && mode == Custom);
        allBtn.setVisible (cur == Welcome && mode == Custom);
    }

    void saveChoices()
    {
        auto* s = ctx.props.getUserSettings();
        s->setValue ("setupMode", mode);
        juce::StringArray a;
        for (auto* b : areas) a.add (b->getToggleState() ? "1" : "0");
        s->setValue ("setupAreas", a.joinIntoString (","));
    }

    void scanHardware()
    {
        // solo mirar: nada de ejecutar programas en la interfaz (en Windows cuesta ~1 s cada uno)
        drives = exporter::opticalDrives();
        burnMissing = drives.isEmpty() ? juce::String() : exporter::missingBurnTools (exporter::CdMode::Audio);
        midiIns.clear();
        for (const auto& d : juce::MidiInput::getAvailableDevices())
            if (! d.name.containsIgnoreCase ("Midi Through") && ! d.name.containsIgnoreCase ("Microsoft GS")) midiIns.add (d.name);
        screens = juce::Desktop::getInstance().getDisplays().displays.size();
        if (pages.size() > 0) show (pos);
    }

    void refreshAi()
    {
        const bool have[] = { ffmpeg::available(), stems::findDemucs().existsAsFile(), aitools::lyricsInstalled(), aitools::piperInstalled(),
                              ollamaOk, voice::pythonProgram().existsAsFile(), platform::findProgram ("fpcalc").existsAsFile() };
        for (int i = 0; i < aiBoxes.size(); ++i)
        {
            auto* b = aiBoxes[i];
            const juce::String base = b->getButtonText().fromFirstOccurrenceOf ("✓ ", false, false);
            const juce::String clean = base.isEmpty() ? b->getButtonText() : base;
            b->setButtonText (have[i] ? T ("✓ ") + clean : clean);
            if (have[i]) b->setToggleState (false, juce::dontSendNotification);
            b->setEnabled (! have[i]);
        }
    }

    void checkOllama()
    {
        juce::Component::SafePointer<WizardContent> safe (this);
        const auto url = ctx.props.getUserSettings()->getValue ("ollamaUrl", "http://127.0.0.1:11434");
        launchBackground ([safe, url]
        {
            const auto r = net::get (url + "/api/tags", {}, 3);
            const bool ok = r.ok();
            juce::MessageManager::callAsync ([safe, ok] { if (safe != nullptr) safe->ollamaOk = ok; });
        }, 15);
    }

    void installSelected()
    {
        auto q = std::make_shared<std::vector<std::pair<Task, juce::String>>>();
        for (int i = 0; i < aiBoxes.size(); ++i)
        {
            if (! aiBoxes[i]->getToggleState() || ! aiBoxes[i]->isEnabled()) continue;
            q->push_back ({ aiTasks[(size_t) i], aiNames[i] });
            if (aiTasks[(size_t) i] == Task::InstallOllama)
            {
                components::sharedInstaller().ollamaModel = ctx.props.getUserSettings()->getValue ("ollamaModel", "qwen2.5:3b");
                q->push_back ({ Task::PullOllamaModel, T ("el modelo del asistente DJ") });
            }
            if (aiTasks[(size_t) i] == Task::InstallPiper)
                components::sharedInstaller().voiceToDownload = ctx.props.getUserSettings()->getValue ("piperVoice", "es_MX-claude-high");
        }
        if (q->empty()) { owner.notify (T ("No has marcado nada para instalar")); return; }
        for (auto* b : aiBoxes) b->setToggleState (false, juce::dontSendNotification);
        runInstallQueue (&owner, q);
        repaint();
    }

    void pickFolder (const juce::String& question, juce::File::SpecialLocationType start, int kind)
    {
        chooser = std::make_unique<juce::FileChooser> (question, kind == 2 ? recordingsFolder().getParentDirectory() : juce::File::getSpecialLocation (start));
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories, [this, kind] (const juce::FileChooser& fc)
        {
            const auto f = fc.getResult();
            if (! f.isDirectory()) return;
            if (kind == 2)
            {
                recordingsFolderRef() = f;
                ctx.props.getUserSettings()->setValue ("recFolder", f.getFullPathName());
                owner.notify (T ("Las grabaciones se guardarán en ") + f.getFullPathName());
            }
            else
            {
                owner.addMusicFolder (f);   // los vídeos (MP4, MKV, WEBM…) van a la misma biblioteca: suenan y se ven
                chosen.add (f.getFullPathName() + (kind == 1 ? T ("  (vídeos)") : juce::String()));
            }
            repaint();
        });
    }

    MainComponent& owner;
    AppContext& ctx;
    std::function<void()> done;
    std::vector<int> pages;
    int pos = 0, mode = Essential, cores = 1, screens = 1, ticks = 0;
    double ramGb = 0;
    bool avx = true, weakPc = false, essentialTouched = false, ollamaOk = false;
    juce::OwnedArray<juce::ToggleButton> modeBtns, areas, skins, aiBoxes;
    juce::TextButton allBtn, skipBtn, testBtn, folderBtn, videoBtn, recBtn, burnToolsBtn, cdRefreshBtn, midiBtn, midiRefreshBtn, videoSetBtn,
                     installBtn, aiSetBtn, lightsBtn, streamBtn, checkBtn, manualBtn, back, next;
    juce::ToggleButton essentialBox, levelAuto, levelTone;
    std::unique_ptr<juce::AudioDeviceSelectorComponent> audio;
    std::vector<Task> aiTasks;
    juce::StringArray aiNames;
    std::vector<int> aiMb;
    juce::StringArray chosen, drives, midiIns;
    juce::String burnMissing;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::Image logo;
};
} // namespace

void MainComponent::showFirstRunWizard()
{
    if (wizardWindow != nullptr) { wizardWindow->toFront (true); return; }
    juce::Component::SafePointer<MainComponent> safe (this);
    auto close = [safe]
    {
        if (safe == nullptr) return;
        auto* us = safe->ctx.props.getUserSettings();
        us->setValue ("firstRunDone", true);
        us->setValue ("wizardVersion", 2);   // el asistente nuevo ya se vio: no vuelve a abrirse solo
        juce::MessageManager::callAsync ([safe] { if (safe != nullptr) safe->wizardWindow.reset(); });
    };
    wizardWindow = std::make_unique<ToolWindow> (T ("Asistente de configuración de TornaDJ"), new WizardContent (*this, ctx, close), close);
    wizardWindow->centreAroundComponent (this, wizardWindow->getWidth(), wizardWindow->getHeight());
    wizardWindow->setVisible (true);
}

void MainComponent::addMusicFolder (const juce::File& f)
{
    library.addFavourite (f);
    library.showFolder (f);
    notify (T ("Carpeta añadida: ") + f.getFileName() + T (". Se analiza en segundo plano."));
}
} // namespace torna
