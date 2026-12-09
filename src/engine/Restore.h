// TornaDJ — taller de restauración de vinilos, casetes y grabaciones antiguas.
//   Entrada: curvas de fonógrafo (RIAA, LP antiguos, 78 RPM), decodificación Dolby B/C (aproximada), azimut,
//            mono, balance y continua.
//   Reparación: picos saturados, clics, crujido, zumbido eléctrico, retumbe, soplido y ruido de fondo, y
//               reparación espectral de ruidos marcados a mano.
//   Velocidad: corrección constante (afinación, revoluciones) y del lloro y trémolo (wow y flutter).
//   Final: volumen a un objetivo LUFS y limitador de pico real.
//   Además: simulador de defectos (para medir cada reparación con números), partir una cara en canciones,
//   aprender el ruido de un silencio y el espectrograma para la interfaz.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_graphics/juce_graphics.h>
#include <functional>
#include <vector>

namespace torna::restore
{
/** Zona del espectro marcada a mano para borrar un ruido puntual (tos, golpe, chirrido). */
struct SpectralRegion { double t0 = 0, t1 = 0; float f0 = 0, f1 = 0; };

/** Curva de un disco: subida de graves por debajo de «turnover», graves planos por debajo de «shelf» y
    caída de agudos (dB a 10 kHz). RIAA = 500,5 Hz · 50,05 Hz · 13,7 dB. */
struct PhonoCurve { const char* name; float turnoverHz, shelfHz, rolloffDb; };
const std::vector<PhonoCurve>& phonoCurves();

struct Settings
{
    // ---- entrada
    int phonoMode = 0;          // 0 nada · 1 grabado plano (sin preamplificador de fono) · 2 grabado con preamplificador RIAA
    int phonoCurve = 0;         // índice en phonoCurves()
    int dolby = 0;              // 0 no · 1 tipo B · 2 tipo C (aproximado)
    float dolbyLevelDb = -15;   // nivel Dolby de la grabación (dBFS del tono de referencia)
    bool azimuth = false;       // alinear los canales (cabezal del casete torcido)
    int mono = 0;               // 0 estéreo · 1 sumar · 2 el canal más limpio · 3 automático (sumar si son iguales)
    bool balance = false;       // igualar el volumen de los dos canales
    bool dc = true;             // quitar el desvío de continua y los infrasonidos (< 5 Hz)
    // ---- reparación
    bool declip = false;   float clipLevel = 0;      // 0 = automático (el valor máximo del archivo)
    bool declick = true;   float clickSens = 50;      // 0-100
    float clickMaxMs = 3.0f;                          // los más largos se dejan (podrían ser música)
    bool decrackle = false; float crackle = 40;       // 0-100
    bool hum = false;      int humBase = 0;           // 0 automático · 50 · 60
    int humHarmonics = 12; float humAmount = 100;     // % de lo que se resta
    bool rumble = false;   float rumbleHz = 22;
    bool denoise = false;  float noiseReductionDb = 12; float noiseSmoothing = 60; float noiseSensitivity = 0;   // dB sobre el perfil
    std::vector<float> noiseProfile;                  // aprendido de un silencio (vacío = automático)
    double noiseProfileRate = 0;
    std::vector<SpectralRegion> regions;
    // ---- velocidad
    float speedCents = 0;                             // + más agudo y rápido · − más grave y lento
    bool wowFlutter = false; float wowAmount = 100;
    // ---- final
    bool normalize = true; float targetLufs = -14; bool limiter = true; float ceilingDb = -1;

    juce::var toVar() const;
    static Settings fromVar (const juce::var& v);
};

/** Ajustes de partida para cada soporte (los mismos que ofrece la ventana). */
struct Preset { juce::String name; Settings settings; };
std::vector<Preset> builtInPresets();

struct Report
{
    int clicks = 0, crackles = 0, clippedRuns = 0;
    float humHz = 0; int humHarmonics = 0;
    float noiseBeforeDb = 0, noiseAfterDb = 0;
    float speedCents = 0, wowPeakPct = 0, azimuthUs = 0;
    juce::StringArray notes;
    juce::String text() const;
};

using Progress = std::function<void (float, const juce::String&)>;
using Cancel = std::function<bool()>;

/** Restaura `audio` (estéreo; si es mono se duplica). `removed` (si no es nulo) recibe lo que quitaron las
    reparaciones (para «escuchar lo quitado»). La velocidad puede cambiar la duración. Devuelve false si se canceló. */
bool process (juce::AudioBuffer<float>& audio, double sampleRate, const Settings& s, Report& report,
              juce::AudioBuffer<float>* removed = nullptr, Progress progress = {}, Cancel cancel = {});

// ---- cada paso por separado (las pruebas los miden uno a uno) ----------------------------------------
void removeDc (juce::AudioBuffer<float>& a, double sr);
void phonoEq (juce::AudioBuffer<float>& a, double sr, int mode, int curve);
void dolbyDecode (juce::AudioBuffer<float>& a, double sr, int type, float levelDb);
float alignAzimuth (juce::AudioBuffer<float>& a, double sr, bool apply = true);   // devuelve el desfase (µs)
void toMono (juce::AudioBuffer<float>& a, double sr, int mode, juce::StringArray& notes);
void balanceChannels (juce::AudioBuffer<float>& a);
int declip (juce::AudioBuffer<float>& a, double sr, float level);
int declick (juce::AudioBuffer<float>& a, double sr, float sensitivity, float maxMs, bool crackleMode, const Cancel& cancel = {});
/** Solo busca los clics (no cambia nada): los tramos [inicio, fin) en muestras que el reparador rellenaría.
    Lo usan «Revisar la salud» y la comprobación después de reparar, para que todos digan lo mismo.
    Nunca baja del «suelo de la música» (el umbral por debajo del cual los golpes de la música parecerían clics);
    'musicFloor' devuelve ese suelo (0 si no se encontró). */
std::vector<std::pair<int, int>> findClicks (const juce::AudioBuffer<float>& a, double sr, float sensitivity, float maxMs, bool crackleMode,
                                             const Cancel& cancel = {}, double* musicFloor = nullptr);
float removeHum (juce::AudioBuffer<float>& a, double sr, int base, int harmonics, float amount, int& used);
void highPass (juce::AudioBuffer<float>& a, double sr, float hz, int order = 4);
void denoise (juce::AudioBuffer<float>& a, double sr, float reductionDb, float smoothing, float sensitivityDb,
              const std::vector<float>& profile, double profileRate, float& beforeDb, float& afterDb, const Cancel& cancel = {});
void spectralRepair (juce::AudioBuffer<float>& a, double sr, const SpectralRegion& r);
void changeSpeed (juce::AudioBuffer<float>& a, double sr, float cents);
float correctWowFlutter (juce::AudioBuffer<float>& a, double sr, float amount, const Cancel& cancel = {});   // devuelve el pico (%)

/** Desafinación de la grabación respecto a La 440 (cents, −50…+50): para corregir la velocidad. */
float estimateTuningCents (const juce::AudioBuffer<float>& a, double sr);
/** Variación de velocidad medida (por ventana, en tanto por uno): para pruebas e informes. */
std::vector<float> measureSpeedCurve (const juce::AudioBuffer<float>& a, double sr, double& framesPerSecond);
/** Perfil de ruido automático de toda la grabación (las partes más tranquilas: surcos de entrada, pausas). */
std::vector<float> estimateNoise (const juce::AudioBuffer<float>& a, double sr);
/** Perfil de ruido (potencia media por banda de frecuencia) de un trozo sin música. */
std::vector<float> learnNoise (const juce::AudioBuffer<float>& a, double sr, int start, int end);
/** Canciones de una cara completa: tramos con música separados por silencios de al menos `minGap` s. */
std::vector<std::pair<double, double>> findTracks (const juce::AudioBuffer<float>& a, double sr, float minGap = 1.5f, float minTrack = 25.0f);

/** Espectrograma (frecuencia logarítmica, 30 Hz – maxHz) de [t0, t1] para dibujar. */
juce::Image spectrogram (const juce::AudioBuffer<float>& a, double sr, int width, int height, double t0, double t1, float maxHz);

// ---- simulador de defectos ---------------------------------------------------------------------------
struct Damage
{
    float clicksPerSec = 0;     // vinilo rayado: 2-20
    float crackle = 0;          // 0-1: fritura del vinilo gastado
    float hissDb = -200;        // soplido del casete (dBFS RMS): −50 fuerte, −65 suave
    float humDb = -200;         // zumbido (dBFS RMS)
    float humHz = 60;
    float rumbleDb = -200;      // retumbe de la tornamesa
    float wowPct = 0, flutterPct = 0;   // lloro (≈0,5 Hz) y trémolo (≈7 Hz), en %
    float azimuthUs = 0;        // canal derecho retrasado (µs)
    float clipGainDb = 0;       // ganancia antes de saturar a 0 dBFS (> 0 satura)
    float speedCents = 0;       // grabado a otra velocidad
    float dropouts = 0;         // caídas de nivel por segundo (cinta gastada)
    float printThroughDb = -200;// eco fantasma 1,5 s antes (cinta enrollada mucho tiempo)
    float hfLossHz = 0;         // pérdida de agudos (0 = no): cinta o aguja gastada
};
/** Aplica los defectos. `clickMask` (si no es nulo) marca cada muestra tocada por un clic. */
void degrade (juce::AudioBuffer<float>& a, double sr, const Damage& d, unsigned seed, std::vector<bool>* clickMask = nullptr);
/** Música de prueba: acordes, bajo, voz con vibrato suave y batería (golpes que no son clics). */
juce::AudioBuffer<float> testMusic (double sr, double seconds, unsigned seed = 1);
} // namespace torna::restore
