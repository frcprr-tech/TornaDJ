// TornaDJ — cola de automix (estilo «lista de automix» de los programas de DJ) y su panel.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Ui.h"
#include "library/Library.h"

namespace torna
{
/** Opciones del automix (todas configurables desde el panel). */
struct AutomixSettings
{
    enum Order { AsAdded = 0, Shuffle, SmartShuffle, TitleAZ, ArtistAZ, BpmUp, BpmDown, Harmonic, NewestFirst, ShortFirst, BestRated, MostPlayed, LeastPlayed, OrderCount };
    enum WhenDone { Stop = 0, Repeat, Similar, Backup };
    enum Style { FadeSync = 0, FadeNoSync, BassSwap, EchoOut, Cut, Learned, StyleCount };
    int order = AsAdded;
    bool removePlayed = false;      // quitar de la cola lo que ya sonó
    int whenDone = Stop;
    bool skipDamaged = true;        // las marcadas como «dañadas» (y no aceptadas) no suenan
    // modo bar: canciones explícitas fuera de un horario (p. ej. de 6:00 a 21:00, horario familiar)
    bool explicitFilter = false;
    int explicitFrom = 6, explicitTo = 21;
    juce::String backupList;        // lista de respaldo: entra sola si se acaba la cola (nunca silencio)
    bool explicitBlockedNow() const
    {
        if (! explicitFilter) return false;
        const int h = juce::Time::getCurrentTime().getHours();
        return explicitFrom <= explicitTo ? (h >= explicitFrom && h < explicitTo) : (h >= explicitFrom || h < explicitTo);
    }
    static bool isExplicit (const LibEntry& e)
    {
        const auto t = (e.tags + " " + e.title + " " + e.comment).toLowerCase();
        return t.contains ("explicit") || t.contains (juce::String::fromUTF8 ("explícit")) || t.contains ("explicita");
    }
    int warnSongs = 5;              // aviso cuando queden estas canciones…
    int warnMinutes = 15;           // …o estos minutos (lo que llegue primero); 0 = sin aviso
    double mixSeconds = 0;          // 0 = automático (16 tiempos)
    int mixBars = 0;                // si > 0, la mezcla dura estos compases (4 tiempos cada uno) según el BPM
    // modo tanda: bloques por género que se alternan («4 de salsa, 3 de merengue…»)
    bool tandas = false;
    int tandaSize = 3;
    juce::String tandaGenres;       // orden de los géneros, separados por comas (vacío = en el orden en que aparecen)
    /** Duración de la mezcla en segundos para un BPM dado (0 = automático). */
    double mixLengthFor (double bpm) const
    {
        if (mixBars > 0 && bpm > 0) return mixBars * 4.0 * 60.0 / bpm;
        return mixSeconds;
    }
    static juce::String genreKey (const juce::String& genre);
    int style = FadeSync;
    bool skipSilence = true;        // empieza en el primer sonido y mezcla antes del silencio final
    bool letFinish = false;         // «Dejar que la canción termine»: mezcla corta, solo en el final real (sin entrar en el outro)
    bool tempoGlide = true;         // tras la mezcla vuelve poco a poco al tempo original
    bool avoidSameArtist = true;    // en los aleatorios, no repetir artista seguido
    bool preAnalyze = true;         // analiza en segundo plano lo que viene en la cola
    bool phraseMix = true;          // mezcla en los cambios de frase (al empezar el outro o cada 8 compases)

    static juce::String orderName (int o);
    static juce::String styleName (int s);
};

/** La cola: canciones en orden; marca las sonadas. Vive en el hilo de mensajes y se guarda en automix.json. */
/** Lo que el automix aprende de tus mezclas a mano: cuánto duran, cuánto antes del final empiezas
    y si quitas los graves de la que entra. Se guarda en estilo.json. */
struct LearnedStyle
{
    struct Mix { double duration = 8, startBeforeEnd = 20; bool bassCut = false; };
    std::vector<Mix> mixes;
    void add (const Mix& m) { mixes.push_back (m); if (mixes.size() > 60) mixes.erase (mixes.begin()); save(); }
    bool ready() const { return mixes.size() >= 3; }
    double medianDuration() const;
    double medianStart() const;
    bool usesBassCut() const;
    void load();
    void save() const;
};

class AutomixQueue
{
public:
    /** played: ya empezó a sonar en esta sesión. finished: sonó hasta mezclarse con la siguiente o terminar.
        Al cerrar TornaDJ solo se recuerda «finished»: una canción que se quedó a medias (o que solo estaba
        preparada) vuelve a la cola la próxima vez en vez de desaparecer. */
    struct Item { LibEntry e; bool played = false; bool finished = false; };
    explicit AutomixQueue (Library& l) : library (l) { load(); }
    ~AutomixQueue() { save(); }

    std::vector<Item> items;
    AutomixSettings settings;
    int current = -1;                          // la que suena ahora (índice en items)

    void add (const juce::StringArray& paths, int insertAt = -1);
    void remove (std::vector<int> rows);
    void move (int from, int to);
    void clear() { items.clear(); current = -1; changed(); }
    void clearPlayed();
    void replaceWith (const juce::StringArray& paths);
    void applyOrder();                         // reordena lo pendiente según settings.order
    int nextIndex() const;                     // siguiente pendiente (-1 si no hay)
    void markPlaying (const juce::File& f);    // al empezar a sonar
    double remainingSeconds() const;
    /** Lo que queda de la cola, para verlo siempre (y en el celular). nowLeft = lo que le falta a la que suena. */
    struct Stats { int pending = 0, played = 0, damaged = 0; double seconds = 0; juce::Time endsAt; };
    Stats stats (double nowLeft) const;
    void refill();                             // «seguir con canciones parecidas» cuando se acaba
    int addSimilar (int count);                // añade parecidas a la que suena (sanas); devuelve cuántas
    bool isDamaged (int index) const;          // dañada según la revisión de salud (y «saltar dañadas» activo)
    juce::StringArray paths() const;
    bool refreshFromLibrary();
    void describeUnknown();                 // actualiza títulos, BPM y duración cuando la biblioteca los conoce

    void save() const;
    void load();
    juce::var settingsVar() const;              // ajustes del automix (para los perfiles de evento)
    void setSettingsVar (const juce::var&);
    void resetSettings() { settings = AutomixSettings(); save(); }   // como vienen de fábrica (perfil «Estándar»)
    std::function<void()> onChange;
    void changed() { save(); if (onChange) onChange(); }
    /** Al cerrar: guardar ya, en este hilo. */
    void saveNow() const;
    mutable bool syncSave = false;
private:
    Library& library;
};

/** Panel de automix: cola con arrastrar y soltar, encendido, saltar y todos los ajustes. */
class AutomixPanel : public juce::Component,
                     public juce::ListBoxModel,
                     public juce::DragAndDropTarget
{
public:
    AutomixPanel (AppContext& c, AutomixQueue& q);
    void paint (juce::Graphics&) override;
    void resized() override;
    void refresh (bool on, const juce::String& status);
    /** Segundos que le faltan a la canción que suena (lo pone la ventana principal). */
    double nowLeft = 0;
    std::function<void (bool)> onToggle;
    std::function<void()> onSkip;
    std::function<void()> onListsChanged;
    std::function<void (int row)> onPlayNow;   // doble clic: sonar ya (mezclando si el automix está encendido)

    // ListBoxModel
    int getNumRows() override { return (int) queue.items.size(); }
    void paintListBoxItem (int row, juce::Graphics&, int w, int h, bool selected) override;
    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override;
    void listBoxItemClicked (int row, const juce::MouseEvent&) override;
    void deleteKeyPressed (int lastRowSelected) override;
    juce::var getDragSourceDescription (const juce::SparseSet<int>& rows) override;

    // DragAndDropTarget (canciones desde la biblioteca o reordenar dentro de la cola)
    bool isInterestedInDragSource (const SourceDetails&) override;
    void itemDragMove (const SourceDetails&) override;
    void itemDragExit (const SourceDetails&) override { dropRow = -1; repaint(); }
    void itemDropped (const SourceDetails&) override;
    void paintOverChildren (juce::Graphics&) override;

private:
    void settingsMenu();
    void playNext (int row);
    void rowMenu (int row);
    int rowAt (juce::Point<int> p) const;
    AppContext& ctx;
    AutomixQueue& queue;
    juce::ListBox list { "automix", this };
    juce::TextButton power { "AUTOMIX" }, skip { T ("Siguiente ⏭") }, gear { T ("Ajustes ▾") };
    juce::Slider mixLen;        // duración de la mezcla en vivo
    juce::Label mixLenLabel;
    void updateMixLenText();
    juce::String statusText;
    int dropRow = -1, refreshCount = 0;
    bool isOn = false;
};
} // namespace torna
