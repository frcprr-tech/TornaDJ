#pragma once
#include "library/EqCurves.h"
#include "SoundLabWindow.h"
#include "RestoreWindow.h"
#include <set>

#include "Ui.h"
#include "library/CdSource.h"
#include "DeckView.h"
#include "MixerView.h"
#include "WaveformView.h"
#include "LibraryView.h"
#include "engine/TrackLoader.h"
#include "engine/StemSeparator.h"
#include "SamplerView.h"
#include "VideoView.h"
#include "AutomixPanel.h"
#include "MiniPlayer.h"
#include "EventPanel.h"
#include "RequestsWindow.h"
#include "AnnouncerPanel.h"
#include "EnergyWindow.h"
#include "KaraokeWindow.h"
#include "LayerTabs.h"
#include "RadioWindow.h"
#include "ImportWindow.h"
#include "PluginHost.h"
#include "VoiceWindow.h"
#include "Mpris.h"
#include "ControllerWindow.h"
#include "VinylWindow.h"
#include "AssistantWindow.h"
#include "AiWindow.h"
#include "PartyWindows.h"
#include "SchoolWindow.h"
#include "MixEditorWindow.h"
#include "mix/MixEdit.h"
#include "midi/Hid.h"
#include "Workspace.h"
#include "ViewLayout.h"
#include "FreeMusicWindow.h"
#include "RipWindow.h"
#include "free/FreeMusic.h"
#include "engine/AppAudio.h"

namespace torna
{
class MainComponent : public juce::Component,
                      public juce::DragAndDropContainer,
                      private juce::Timer
{
public:
    MainComponent (AudioEngine& engine, Library& library, juce::AudioDeviceManager& devices,
                   juce::ApplicationProperties& props, MidiMapper& midi);
    ~MainComponent() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;
    bool keyStateChanged (bool isKeyDown) override;
    void parentHierarchyChanged() override;
    bool windowHasFocus() const;
    void leaveStage (int toSkin);

    void loadFile (int deck, const juce::File& file);
    void notify (const juce::String& message);
    void notifyImportant (const juce::String& message);   // dura 25 s y no lo tapan otros avisos
    void openPerformanceLog();
    void queueWarningTick();
    bool queueWarned = false;
    juce::String queueWarning;

    /** Modo demostración para capturas automáticas: carga, reproduce, sincroniza y guarda una imagen. */
    void runDemo (const juce::StringArray& files, const juce::File& screenshot);

private:
    class Header;
    class Toast;
    class HelpOverlay;
    void timerCallback() override;
    void persistCues();
    void toggleRecording();
    void automixTick();
    void setAutomix (bool on);
    void updateStemStatus();

    AppContext ctx;
    TrackLoader loader;
    std::unique_ptr<Header> header;
    WaveformView waves;
    std::array<std::unique_ptr<DeckView>, kNumDecks> decks;
    std::array<std::unique_ptr<LayerTabs>, 2> layerTabs;
public:
    /** Modo de 4 platos (C y D aparecen como un segundo «piso» a cada lado). */
    void setFourDecks (bool on);
private:
    MixerView mixer;
    LibraryView library;
    SamplerView sampler;
    std::unique_ptr<stems::StemWorker> stemWorker;
    video::Decoder videoDecoder;
    std::unique_ptr<video::Mixer> videoMixer;
    std::unique_ptr<VideoPanel> videoPanel;
    std::array<video::Clip::Ptr, kNumDecks> pendingClip;
public:
    void openManual();
    // --- orden y organización (Organize.cpp) ---
    static juce::Array<juce::File> savedProfiles();
    bool saveProfile (const juce::String& name, const juce::File& to = {});
    bool applyProfile (const juce::File& f);
    void addProfilesMenu (juce::PopupMenu& m);
    juce::String activeProfileName (bool tell);   // el perfil activo, o vacío si su archivo ya no existe (lo olvida y avisa)
    void applyFactoryProfile();                    // perfil «Estándar (de fábrica)», con copia de lo actual antes
    void deleteProfile (const juce::File& f);
    void afterProfileApplied (const juce::String& name);
    // modelo de perfiles: «Estándar» (de fábrica, nunca cambia) o un perfil tuyo, que guarda solo lo que cambias
    juce::String profileFingerprint();
    void resetProfileBaseline();
    void checkProfileChanges();                  // cada ~1,5 s desde el refresco
    void offerSaveProfile();
    bool saveNewProfile (const juce::String& name);
    void askNewProfileName();
    juce::String profileLabel() const;           // «Perfil: Boda» · «Perfil: Estándar (con cambios sin guardar)»
    void showProfilesMenu (juce::Component* target);
    void addMusicFolder (const juce::File& folder);
    void setEcoMode (bool on);
    void applyRenderer (bool tell);   // Windows: Direct2D o software
private:
    std::unique_ptr<juce::DocumentWindow> checklistWindow, wizardWindow, masterEqWindow, converterWindow, jingleWindow;
    juce::String profileBaseline, profileLastFp;
    bool profileHaveBaseline = false, profileDirty = false, profileOffered = false, profileOfferPending = false;
    juce::uint32 profileStableSince = 0, profileLastCheck = 0;
    std::unique_ptr<Broadcaster> broadcaster;
    std::atomic<bool> batchBusy { false }, batchCancel { false };
    struct Played { int serial = -1; double seconds = 0; bool logged = false; };
    std::array<Played, kNumDecks> playedFor;
    bool historyStarted = false;
    bool bigVideo = false;
    // «solo la biblioteca» (como VirtualDJ) y los bordes que se arrastran: ancho del panel derecho y alto de las ondas
    bool libraryOnly = false;
    int sideWidthPx = 0, wavesHeightPx = 0, splitDrag = 0, splitStart = 0;
    juce::Rectangle<int> sideSplit, wavesSplit;
public:
    void setLibraryOnly (bool on);
    bool isLibraryOnly() const { return libraryOnly; }
    void resetPanelSizes();
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
private:
public:
    /** Vistas («skins»): la misma TornaDJ con otra distribución. Ninguna quita funciones. */
    enum Skin { SkinClassic = 0, SkinPro, SkinKaraoke, SkinStage, SkinTouch, SkinCustom, SkinCount };
    static juce::String skinName (int s);
    void setSkin (int s, bool remember = true);
    /** Vista esencial (más limpia): la elige el asistente en el modo Esencial; VISTA ▾ la quita o la pone. */
    void setEssentialView (bool on, bool remember = true);
    bool isEssentialView() const { return ctx.essentialView; }
    int getSkin() const { return skin; }
    void showSkinMenu (juce::Component* target);
    void openPalette() { if (palette != nullptr) { palette->setBounds (getLocalBounds()); palette->open(); } }
    void showActivity (juce::Component* target);
    juce::PopupMenu buildMoreMenu(), buildMusicMenu(), buildPartyMenu(), buildEquipMenu(), buildHelpMenu();
    std::vector<PaletteItem> commandsFor (const juce::String& query);
    juce::PopupMenu appAudioMenu();
    void askLeveling();
    void showMasterEq();                          // ecualizador de 10 bandas del master (MasterEq.cpp)
    void showConverter (const juce::StringArray& files);   // convertidor de audio (Converter.cpp)
    void showJingleStudio();                       // estudio de jingles (JingleStudio.cpp)
    void showAppAudioMenu();
private:
    int skin = SkinClassic;
    std::unique_ptr<CommandPalette> palette;
    std::unique_ptr<StageView> stage;
public:
    void setBigVideo (bool b) { bigVideo = b; if (b) setSideTab (2, true); else resized(); }
    bool isBigVideo() const { return bigVideo; }
private:
    struct Automix
    {
        bool on = false, mixNow = false, forceNext = false;
        int fadingIn = -1, glideDeck = -1, style = 0;
        bool held = false;   // pausa pedida (espacio, ⏯, celular, voz): el automix no arranca otra por su cuenta
        int heldMask = 0;    // platos que sonaban al pedir la pausa
        int heldStopped = 0; // de esos, los que ya se vio parados (el motor tarda un instante en pausar)
        juce::uint32 heldAt = 0;
        double fadeStart = 0, fadeLen = 0;
        float xfFrom = 0, xfTo = 0;
        float savedLow[2] { 0, 0 }, savedFxMix = 0.5f; int savedFxType = 0; bool savedFxOn = false;
        bool bassSwapped = false;
        std::set<int> played;          // números de serie de pistas ya lanzadas por el automix
        juce::uint32 lastLoad = 0;
        int starting = -1;                   // plato al que se acaba de dar PLAY (el motor tarda unos ms en ponerlo a sonar)
        juce::uint32 startingAt = 0;
        std::array<juce::String, 2> requested;   // lo que se pidió cargar en cada plato
        juce::String status;
        bool lastPlaying[kNumDecks] {};
    } am;
    std::unique_ptr<AutomixQueue> amQueue;
    std::unique_ptr<AutomixPanel> amPanel;
    std::unique_ptr<MiniPlayer> mini;
    std::array<juce::TextButton, 4> sideTabs;
    int sideTab = 0;                       // 0 automix · 1 sampler · 2 vídeo · 3 evento
    EventScript eventScript;
    RequestServer requestServer;
    std::unique_ptr<AnnouncerPanel> announcer;
    std::unique_ptr<EnergyWindow> energyWindow;
    std::unique_ptr<KaraokeWindow> karaokeWindow;
    LearnedStyle learned;
    struct ManualMix { bool active = false; int from = -1; double start = 0, remaining = 0; bool bassCut = false; } manualMix;
    void learnTick();
    float lastXf = 0.5f;
    std::unique_ptr<RequestsWindow> requestsWindow;
    void updateRequestServer();
    void volumeAndEarTick();
    float lastLimit = 1.0f;
    int earWarned = 0;
    std::unique_ptr<EventPanel> eventPanel;
    void eventTick();
    void triggerMoment (int index);
    // lista de canciones de la grabación (para YouTube/Mixcloud)
    struct TrackMark { double at; juce::String artist, title; };
    std::vector<TrackMark> recMarks;
    double recStartMs = 0;
    int recOnAirSerial = -1, recCandidateSerial = -1;
    double recCandidateSince = 0;
    void writeTracklist (const juce::File& recording);
    // sesión a prueba de cierres
    void saveSessionState();
    void offerResume();
    struct ResumePos { juce::String file; double pos = 0; bool playing = false; };
    std::array<ResumePos, kNumDecks> resumePos;
    bool demoMode = false;
    std::unique_ptr<class Watchdog> watchdog;
    std::unique_ptr<class HealthCenter> healthCenter;
    std::array<std::pair<juce::String, double>, kNumDecks> pendingSeek {};
    /** «Escuchar ese momento» del informe de salud: suena unos segundos (por auriculares o por la salida principal) y se para solo. */
    struct Listen { int mode = -1; juce::uint32 until = 0; float savedVolume = 0.8f; bool savedPfl = false; bool started = false; };
    std::array<Listen, kNumDecks> listening {};
    void listenTick();
    struct SyncUndo { float pitch = 0; juce::uint32 at = 0; };
    std::array<SyncUndo, kNumDecks> syncUndo {};
    bool userPickedTab = false;
    const void* lastVideoClip = nullptr;
    void setSideTab (int t, bool byUser);
    juce::Rectangle<int> sideArea;
    ViewLayout view;                                   // «Mi vista» (SkinCustom)
    std::unique_ptr<LayoutEditor> layoutEditor;
    int skinBeforeEdit = 0;
    void layoutCustom (juce::Rectangle<int> r);
    void layoutSide (juce::Rectangle<int> s, bool videoDocked);
    bool videoDockedCustom() const { return skin == SkinCustom && view.p[ViewLayout::Video].on; }
public:
    void showLayoutEditor();
    void useView (const ViewLayout& v, bool remember = true);
    const ViewLayout& currentView() const { return view; }
private:
public:
    void showMiniPlayer();
    /** Para todo antes de cerrar: automix, platos, grabación, emisión. */
    void stopEverything();
    /** Antes de cerrar: guarda todo lo importante (grabación, cues, biblioteca) para que el cierre no pueda perder nada. */
    void prepareForQuit();
    void preAnalyzeQueue();
    bool preAnalyzing = false;
    std::array<juce::String, kNumDecks> pendingAutoPlay;
    void finishFade();
public:
    // usados también por el mini reproductor
    void automixToggle (bool on) { setAutomix (on); }
    bool automixOn() const { return am.on; }
    void automixSkip();
    void automixPlayPause (const char* source);
    void holdAutomix (const char* source);
    void automixPrevious();
    void showChecklist();         // lista de comprobación antes del evento
    void showFirstRunWizard();    // asistente de primera configuración
    AutomixQueue& automixQueue() { return *amQueue; }
    int audibleDeck() const;
private:
    // --- tanda 3: radios, importar, plugins, voz, teclas multimedia ---
public:
    void loadRadio (int deck, const radio::Station& s);
    /** ⏯ del teclado, MPRIS y voz: 0 alterna, 1 reproducir, -1 pausa. */
    void mediaPlayPause (int want, const char* source);
    void runVoiceCommand (const voice::Command& c);
    void setVoiceEnabled (bool on);
    void showMoreMenu (juce::Component* target, int which = 0);   // 0 todos (MENÚ ▾), 1 música, 2 fiesta, 3 equipo, 4 ayuda
private:
    std::array<std::unique_ptr<radio::Receiver>, kNumDecks> radioRx;
    std::array<juce::String, kNumDecks> radioStatus;
    std::unique_ptr<RadioWindow> radioWindow;
    std::unique_ptr<ImportWindow> importWindow;
    std::unique_ptr<PluginHost> plugins;
    std::unique_ptr<PluginWindow> pluginWindow;
    std::unique_ptr<voice::Listener> voiceListener;
    VoiceState voiceState;
    std::unique_ptr<VoiceWindow> voiceWindow;
    std::unique_ptr<Mpris> mpris;
    std::unique_ptr<ControllerWindow> controllerWindow;
    std::unique_ptr<VinylWindow> vinylWindow;
    std::unique_ptr<AssistantWindow> assistantWindow;
    std::unique_ptr<AiWindow> aiWindow;
    void makeLyrics (const juce::File& song);
    std::unique_ptr<HidBridge> hid;
    bool capturedApps = false;
    std::unique_ptr<FreeMusicWindow> freeMusic;
    std::unique_ptr<RipWindow> ripWindow;
    std::unique_ptr<SoundLabWindow> soundLab;
    std::unique_ptr<RestoreWindow> restoreWindow;
    /** El CD de la unidad: suena directamente (CD de audio y de MP3). */
    std::unique_ptr<cdsource::Player> cdPlayer;
    std::array<juce::String, kNumDecks> cdWanted;      // pista del CD que se está leyendo para cada plato
    std::array<bool, kNumDecks> cdReading {};
    juce::String cdAnnounced;
    std::unique_ptr<eqcurves::Book> curveBook;
    void applyToneCurve (int deck, TrackData::Ptr t);
    juce::String toneCurveName[4];   // qué curva lleva cada plato (para la ventana de sonido)
    void askCdAction();
public:
    /** Modo bar: bloqueado con clave (la música sigue; nada se puede tocar sin la clave). */
    bool isLocked() const { return lockOverlay != nullptr; }
    void lockNow();
    void unlock();
private:
    bool lowPowerSuggested = false;   // ya se propuso el modo de vídeo para PC viejos en esta sesión
    std::unique_ptr<juce::Component> lockOverlay;
    void setupLock();          // al meter un CD: copiar a la biblioteca, solo reproducir o nada
    void copyCdToLibrary();                          // el último disco del que se avisó
    /** El plato está cargando (o leyendo su canción del CD). */
    bool deckBusy (int d) const { return loader.isBusy (d) || cdReading[(size_t) d]; }
    /** Se puede cargar: existe o es una pista del CD que está en la unidad. */
    bool canLoad (const juce::String& path) const { return juce::File (path).existsAsFile() || (cdPlayer != nullptr && cdPlayer->canProvide (juce::File (path))); }
    void cdChanged();
    void themeCheck (bool now);
    double lastThemeCheck = 0;
    // tanda 6
    RemoteControl remote;
    std::unique_ptr<RemoteWindow> remoteWindow;
    lights::Sender lightsSender;
    std::unique_ptr<LightsWindow> lightsWindow;
    sync::Sender clockSender;
    std::unique_ptr<SyncWindow> syncWindow;
    std::unique_ptr<SchoolWindow> schoolWindow;
    std::unique_ptr<MixEditorWindow> mixEditor;
    mixedit::SessionLog sessionLog;
    double sessionStartClock = 0;
    std::atomic<int> liveDeck { -1 }, liveSection { -1 };
    std::atomic<float> liveEnergy { 5.0f };
    void updateLiveInfo();
    juce::CriticalSection liveTitleLock;
    juce::String liveTitle, liveArtist;
    void runRemoteCommand (const juce::String& cmd, const juce::String& arg);
    void remoteQueueCommand (const juce::String& arg);          // «Ver la cola» del celular: sonar, a continuación, mover, quitar
    int remoteQueueRow (int hint, const juce::String& key) const;
    static juce::String remoteQueueKey (const juce::String& path);
    // canciones para buscar desde el celular (copia segura entre hilos) y música libre encontrada
    juce::CriticalSection searchLock;
    std::vector<RequestServer::Song> searchSongs;
    std::map<juce::String, freemusic::Item> freeFound;   // «libre:<hash>» → canción de un catálogo libre
    juce::var remoteSearch (const juce::String& q, bool freeMusic);
    std::vector<RequestServer::Song> freeMusicSearch (const juce::String& q, int limit);
    /** Añade a la cola de automix (at = -1 al final). Las de música libre («libre:…») se descargan antes. */
    void enqueue (const juce::String& path, int at, const juce::String& why);
    void pushRemoteState();
    void logSession();
    /** Tiempos (con fracción) del plato maestro, con predicción entre bloques de audio. */
    struct BeatClock { double lastPos = -1, lastT = 0; double beats (AudioEngine& e, int deck, bool& playing, double& bpm); };
    std::atomic<bool> lyricsBusy { false };
    juce::Array<int> mediaPaused;
    juce::String mprisArt;
    int mprisArtSerial = -1;
    void radioTick();
    std::unique_ptr<Toast> toast;
    std::unique_ptr<HelpOverlay> help;
    juce::TooltipWindow tooltips { this, 600 };
    std::array<int, kNumDecks> lastCuesVersion { 0, 0 };
    std::array<bool, 2> cueKeyDown { false, false };
    std::array<double, kNumDecks> lastWavePos {};
    juce::uint32 lastPrevious = 0;
    std::array<const void*, kNumDecks> lastVideoClips {};
    bool videoTabShownThisSession = false;
    /** Los atajos llegan aunque ningún control tenga el foco del teclado (antes, tras pulsar un botón, se perdían). */
    struct GlobalKeys : juce::KeyListener
    {
        MainComponent& o;
        explicit GlobalKeys (MainComponent& m) : o (m) {}
        bool keyPressed (const juce::KeyPress& k, juce::Component* from) override { return from != &o && o.keyPressed (k); }
        bool keyStateChanged (bool down, juce::Component* from) override { return from != &o && o.keyStateChanged (down); }
    } globalKeys { *this };
    juce::Component* keysOn = nullptr;
    std::array<int, 2> cueKeyDeck { 0, 1 };
    int frame = 0;
};
} // namespace torna
