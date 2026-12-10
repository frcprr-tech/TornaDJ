#pragma once

#include "../engine/TrackData.h"
#include <functional>
#include <map>

namespace torna
{
/** Lo que TornaDJ recuerda de cada canción entre sesiones. */
struct LibEntry
{
    juce::String path, title, artist, album, genre, year, comment;
    int rating = 0;   // 0-5 estrellas
    bool favourite = false;
    double mixIn = -1, mixOut = -1;   // puntos del automix (s): dónde entra y dónde empieza a salir (-1 = automático)
    juce::int64 added = 0, lastPlayed = 0;   // ms desde 1970
    int playCount = 0;
    double duration = 0.0;
    juce::int64 size = 0, mtime = 0;
    TrackAnalysis analysis;
    bool analyzed = false;
    TrackCues cues;
    /** BPM, rejilla y tonalidad vienen de otro programa (o los fijó el usuario): el análisis no los cambia. */
    bool gridLocked = false;
    /** Etiquetas propias, separadas por comas («boda, lenta, primera hora»). */
    juce::String tags;
    /** Salud del archivo: -1 sin revisar · 0 sana · 1 revisar · 2 dañada (ver library/Health.h). */
    int health = -1;
    juce::String healthInfo;   // el informe (JSON corto) para mostrarlo sin repetir el análisis
    bool healthOk = false;     // el usuario dijo «está bien así»: no se vuelve a avisar
    /** Huella del archivo (MD5) con su tamaño y fecha: si cambia sin que cambien ellos, el disco está fallando. */
    juce::String checksum;
    juce::int64 checksumSize = 0, checksumMtime = 0;
    /** Licencia libre (música de Jamendo, Internet Archive…): «CC BY 4.0». Vacía = sin licencia libre conocida. */
    juce::String license;
    bool licenseCommercialOk() const { return license.isNotEmpty() && ! license.containsIgnoreCase ("NC"); }
};

/** Regla de una lista inteligente (se recalcula sola con toda la biblioteca). */
struct SmartRule
{
    juce::String text, genre;
    double bpmMin = 0, bpmMax = 0;   // 0 = sin límite
    int key = -1;                    // tonalidad 0-23 o -1 = cualquiera
    bool compatibleKeys = true;      // incluir tonos vecinos en la rueda Camelot
    int minRating = 0;
    float energyMin = 0, energyMax = 0;   // 1-10 (0 = sin límite)
    int lyrics = 0;                  // 0 da igual · 1 con letra · 2 sin letra
    int aiStems = 0;                 // 0 da igual · 1 con stems de IA · 2 sin ellos
    juce::String tags;               // todas estas etiquetas (separadas por comas)
    int notPlayedDays = 0;           // que no haya sonado en los últimos N días (0 = da igual)
    int health = 0;                  // 0 da igual · 1 con problemas (revisar o dañadas) · 2 sanas · 3 sin revisar
    int license = 0;                 // 0 da igual · 1 música libre (Creative Commons) · 2 libre para eventos pagados (sin NC) · 3 sin licencia libre
};

/** Etiquetas de un texto «a, b, c» (sin espacios sobrantes, sin repetir, en minúsculas para comparar). */
juce::StringArray splitTags (const juce::String& s);

struct Playlist
{
    juce::String name;
    juce::StringArray paths;
    bool smart = false;
    SmartRule rule;
};

struct HistoryItem { juce::String path, title, artist; juce::int64 time = 0; };
struct HistorySession { juce::int64 start = 0; std::vector<HistoryItem> items; };

/**
    Base de datos de la biblioteca (JSON en la carpeta de datos del usuario) y trabajos en
    segundo plano: exploración de carpetas y análisis de BPM/tonalidad. Es segura entre hilos
    (nunca se usa desde el hilo de audio).
*/
class Library
{
public:
    Library();
    ~Library();

    static juce::File dataDirectory();

    void load();
    /** Guarda en otro hilo (para el guardado periódico: no congela la ventana). */
    void saveInBackground();
    std::atomic<bool> saving { false };
    void save();

    /** Entrada guardada si el archivo no ha cambiado desde entonces. */
    bool lookup (const juce::File& f, LibEntry& out) const;
    /** Igual, pero sin mirar el archivo en el disco (para refrescar listas: con miles de canciones, preguntar al
        disco por cada una congelaba la ventana casi un segundo). */
    bool lookupFast (const juce::String& path, LibEntry& out) const;
    void store (const LibEntry& e);
    void storeCues (const juce::File& f, const TrackCues& cues);
    void storeMixPoints (const juce::File& f, double mixIn, double mixOut);
    /** Balance tonal medio de la colección (para «Sonido parejo»): false si hay menos de 10 canciones medidas. */
    bool toneAverage (float& low, float& high) const;
    /** Guarda la sonoridad EBU R128, el balance tonal y los límites de sonido sin tocar BPM ni rejilla. */
    void storeLoudness (const juce::File& f, float lufs, float peakDb, float toneLow, float toneHigh, float gainDb, float start, float end);
    /** Balance por octavas (para la ecualización por curvas de género). */
    void storeBands (const juce::File& f, const std::array<float, 10>& bands);
    void storeVariableGrid (const juce::File& f, std::vector<double> beats, int bar);
    void storeBeatgrid (const juce::File& f, double bpm, double firstBeat);

    /** Lee etiquetas y duración (o las recupera de la base de datos). Hace E/S: no usar en el hilo de mensajes. */
    LibEntry describe (const juce::File& f, juce::AudioFormatManager& formats);
    /** Licencia libre guardada al lado de la canción («Artista - Título.licencia.txt», la escribe Música libre). */
    static juce::String readLicense (const juce::File& audio);
    /** Línea de atribución (título, artista, fuente, licencia) de ese .txt; vacía si no hay. */
    static juce::String readAttribution (const juce::File& audio);

    // --- listas ---
    std::vector<Playlist> playlists() const { const juce::ScopedLock sl (lock); return lists; }
    bool createPlaylist (const juce::String& name, bool smart = false, const SmartRule& rule = {});
    void renamePlaylist (const juce::String& from, const juce::String& to);
    void deletePlaylist (const juce::String& name);
    void addToPlaylist (const juce::String& name, const juce::StringArray& paths);
    void removeFromPlaylist (const juce::String& name, int index);
    void moveInPlaylist (const juce::String& name, int index, int delta);
    void setSmartRule (const juce::String& name, const SmartRule& rule);
    /** Rutas de una lista (las inteligentes se evalúan sobre toda la biblioteca). */
    juce::StringArray playlistPaths (const juce::String& name) const;
    /** Letra (1) y stems de IA (2) de una canción, para las listas inteligentes (lo pone la interfaz). */
    static std::function<int (const juce::String& path)>& markProvider();
    static bool matches (const LibEntry& e, const SmartRule& r);

    // --- historial ---
    void addToHistory (const juce::File& f, const juce::String& title, const juce::String& artist);
    std::vector<HistorySession> history() const { const juce::ScopedLock sl (lock); return sessions; }

    // --- etiquetas y valoración ---
    void storeTags (const juce::File& f, const LibEntry& tagged);
    void storeRating (const juce::File& f, int stars);
    void storeTags (const juce::File& f, const juce::String& tags);
    /** Todas las etiquetas usadas en la biblioteca (para sugerirlas). */
    juce::StringArray allTags() const;

    /** Describe una lista de archivos en segundo plano (para listas e historial). */
    void describeFiles (const juce::StringArray& paths, int generation,
                        std::function<void (int generation, std::vector<LibEntry> batch, bool finished)> onBatch);

    /** Explora una carpeta en segundo plano; entrega resultados por lotes en el hilo de mensajes. */
    void scanFolder (const juce::File& folder, bool recursive, int generation,
                     std::function<void (int generation, std::vector<LibEntry> batch, bool finished)> onBatch);

    /** Analiza (BPM, tonalidad, ganancia) los archivos que aún no lo estén. */
    /** Análisis prioritario de unas pocas canciones (las próximas del automix): no espera a que termine
        el análisis de toda la biblioteca. */
    void analyzeSoon (const juce::Array<juce::File>& files, std::function<void (LibEntry)> onAnalyzed);
    void analyzeFiles (const juce::Array<juce::File>& files, std::function<void (LibEntry)> onAnalyzed,
                       std::function<void (int done, int total)> onProgress);
    void cancelAnalysis() { cancelFlag.store (true); }
    bool isAnalyzing() const { return analyzing.load(); }

    // --- favoritas ---
    void setFavourite (const juce::StringArray& paths, bool on);
    juce::StringArray favouritePaths() const;
    std::vector<LibEntry> allEntries() const;

    // --- mantenimiento: carpetas de música vigiladas, desaparecidas, duplicados, copias de seguridad ---
    struct SyncReport
    {
        juce::StringArray added, missing;                        // nuevas en las carpetas / ya no existen
        juce::StringArray relinkedFrom, relinkedTo;              // movidas: se actualizaron solas
        juce::StringArray badNames;                              // nombres con codificación antigua (no se pueden abrir)
        int total = 0;
    };
    /** Compara las carpetas de música con la base de datos. Bloquea: llamar desde un hilo. */
    SyncReport syncFolders (const juce::StringArray& folders, const std::atomic<bool>& cancel);
    /** Quita canciones de la biblioteca, las listas y (si se pide) del historial. */
    void removeEntries (const juce::StringArray& paths, bool alsoHistory = false);
    // --- canciones y carpetas quitadas de la biblioteca a propósito («ignoradas») ---
    /** Quita de la biblioteca (y de listas y favoritas; el historial se conserva) y las aparta para que no vuelvan
        a entrar solas al buscar canciones nuevas. Los archivos no se tocan. Las carpetas cuentan con todo lo que tienen dentro. */
    void forget (const juce::StringArray& files, const juce::StringArray& folders = {});
    /** Lo que se apartó: una canción o una carpeta entera, con la fecha y lo que se sabía de cada canción
        (BPM, cues, valoración…), para devolverlo tal cual. */
    struct Ignored { juce::String path; bool folder = false; juce::int64 when = 0; int songs = 0; };
    std::vector<Ignored> ignoredItems() const;
    /** Devuelve a la biblioteca lo apartado (con sus datos, si el archivo sigue ahí). Devuelve cuántas canciones volvieron. */
    int unignore (const juce::StringArray& paths);
    /** Si la canción o una carpeta que la contiene se quitó de la biblioteca. */
    bool isIgnored (const juce::String& path) const;
    bool isIgnoredFolder (const juce::String& folder) const;
    /** Añadir a mano una carpeta (o canciones) que se habían quitado: vuelven, con todo lo que tienen dentro. */
    void unignoreUnder (const juce::String& pathOrFolder);
    /** Ya no existen en el disco (se mandaron a la papelera): se olvidan del todo, sin apartarlas. */
    void forgetDeleted (const juce::StringArray& files, const juce::StringArray& folders = {});

    /** Una canción cambió de sitio: actualiza biblioteca, listas e historial. */
    void replacePath (const juce::String& from, const juce::String& to);

    struct DuplicateGroup { juce::String reason; std::vector<LibEntry> items; int keep = 0; };
    /** Grupos de canciones repetidas: archivos idénticos (mismo contenido) y la misma canción con
        otro nombre o calidad (artista + título normalizados y duración parecida). Bloquea. */
    std::vector<DuplicateGroup> findDuplicates (const std::atomic<bool>& cancel, std::function<void (float)> progress = {});
    static juce::String normalizedTitle (const juce::String& s);

    struct BackupInfo { juce::File dir; juce::Time when; int tracks = 0, lists = 0; juce::String reason; };
    static juce::File backupDirectory();
    bool makeBackup (const juce::String& reason);
    std::vector<BackupInfo> backups() const;
    /** Restaura una copia (antes guarda otra del estado actual). La biblioteca se recarga. */
    bool restoreBackup (const juce::File& dir);
    /** Si al arrancar la base de datos estaba dañada y se recuperó sola, explica qué pasó. */
    juce::String recoveryNote;

    void notePlayed (const juce::File& f);

    /** Carpetas temporales (el CD de la unidad): sus canciones se recuerdan solo mientras el disco está puesto,
        no van a la base de datos ni a «Toda la biblioteca». Quitar la carpeta olvida lo que se supo de ellas. */
    void addTransientRoot (const juce::String& prefix);
    void removeTransientRoot (const juce::String& prefix);
    bool isTransient (const juce::String& path) const;

    /** Una canción de la base de datos como JSON y al revés (lo mismo que se guarda en biblioteca.json). */
    static juce::var entryToVar (const LibEntry& e);
    static LibEntry entryFromVar (const juce::var& v);
private:
    static juce::String keyFor (const juce::File& f) { return f.getFullPathName(); }
    mutable juce::CriticalSection lock, saveLock;
    std::map<juce::String, LibEntry> entries;
    std::map<juce::String, LibEntry> transientEntries;
    juce::StringArray transientRoots;
    std::vector<Playlist> lists;
    std::vector<HistorySession> sessions;
    struct IgnoredRecord { juce::String path; bool folder = false; juce::int64 when = 0; std::vector<juce::var> saved; };
    std::vector<IgnoredRecord> ignored;
    bool ignoredLocked (const juce::String& path) const;   // isIgnored con el candado ya puesto
    void loadIgnored();
    void saveIgnored() const;
    bool sessionStarted = false;
    void loadExtras();
public:
    void saveExtras();
private:
    bool dirty = false;
    juce::ThreadPool scanPool { juce::ThreadPoolOptions{}.withNumberOfThreads (1).withThreadName ("TornaDJ exploracion") };
    std::atomic<int> soonRunning { 0 };
    juce::ThreadPool analysisPool { juce::ThreadPoolOptions{}.withNumberOfThreads (1).withThreadName ("TornaDJ analisis") };
    std::atomic<bool> cancelFlag { false }, analyzing { false };
    std::atomic<int> scanGeneration { 0 };
};
} // namespace torna
