# TornaDJ 5.0.22

**[⬇ Descargar la última versión](https://github.com/frcprr-tech/TornaDJ/releases/latest)** (Linux .deb, .rpm y portable · Windows 10/11 de 64 bits) · Manual completo en PDF y HTML en la misma página.

**Software de DJ y reproductor de música para escritorio**, con motor de audio propio escrito en C++ sobre JUCE.
Se instala como cualquier otra aplicación, no funciona en el navegador.

![TornaDJ](docs/captura.png)

## Qué puedes hacer

- **Dos o cuatro platos** (modo 4 platos con pestañas A/C y B/D, crossfader asignable por plato) con forma de onda en color por frecuencias (graves, medios y agudos), vista general de la canción y disco giratorio para hacer *scratch*.
- **Análisis automático** de BPM, rejilla de tiempos, tonalidad (notación estándar y Camelot) y nivel (auto-gain).
- **SYNC**: iguala el tempo y alinea los golpes con el otro plato.
- **Key lock**: cambia la velocidad sin cambiar el tono.
- **Pitch** de ±8 %, ±16 % o ±50 %, con empujones −/+ y rueda del ratón.
- **CUE** al estilo CDJ, **8 hot cues** por plato y **loops** automáticos (de 1/8 a 32 tiempos) o manuales (IN/OUT), con cuantización al golpe.
- **Mezclador**: ganancia, ecualizador de 3 bandas tipo *isolator* con *kill*, filtro paso bajo/alto en una sola perilla, faders, crossfader y vúmetros.
- **Dos ranuras de efectos por plato** (FX1 y FX2 a la vez): eco sincronizado al tempo, reverb, flanger, puerta rítmica, phaser, bitcrusher, repetidor, filtro LFO y freno de tocadiscos.
- **Auriculares** (preescucha) de tres maneras: apagada, canales 3-4 de una tarjeta de DJ, o **salida dividida** (un lado auriculares, el otro master) para portátiles con un solo jack.
- **Limitador** en el master: la salida nunca satura.
- **Stems**: separa cada canción en voz, melodía, bajo y batería para silenciarlos o aislarlos (ACAPELLA / INSTRUMENTAL). Usa un algoritmo propio de unos segundos por canción y, si tienes Demucs instalado, calidad de estudio en segundo plano.
- **Tono**: sube o baja semitonos sin cambiar la velocidad y **key match** automático con el otro plato. La tonalidad efectiva se ve en el plato.
- **Rejilla editable**: «el compás empieza aquí», mover ±10 ms, escribir el BPM exacto, ½ / ×2.
- **Sampler** de 8 pads con sonidos propios generados por síntesis (bocina, sirena, láser, impacto…). Puedes cargar los tuyos.
- **Automix con cola** (arrastrar canciones, listas o carpetas):
  - 13 órdenes de reproducción (aleatorio, aleatorio inteligente por tono y BPM, alfabético, por BPM, armónico, por fecha de alta, valoración, veces sonada…);
  - 5 transiciones (fundido sincronizado, sin sincronizar, cambio de graves, salida con eco, corte), duración configurable, saltar silencios, quitar las ya sonadas, repetir o seguir con canciones parecidas;
  - la siguiente canción se carga en cuanto queda libre el plato y las próximas se analizan por adelantado.
- **Mini reproductor** flotante (siempre encima, en cualquier sitio del escritorio) para usar TornaDJ como reproductor de música diario.
- **Karaoke**: letras sincronizadas (.lrc o búsqueda en LRCLIB) en la salida de vídeo, con barrido de color, y la voz quitada con los stems.
- **Emisión en directo** a servidores Icecast (MP3, Ogg Vorbis, Opus), con títulos para los oyentes y reconexión automática.
- **Mezcla de vídeo**:
  - videoclips (MP4, MKV, WEBM…) que siguen a la música con cualquier tempo, loop o scratch;
  - visualizador animado con la carátula para las canciones sin vídeo;
  - transiciones (fundido, corte, barrido, deslizar, zoom) y efectos (B/N, negativo, estrobo al ritmo, espejo, píxel, caleidoscopio);
  - títulos automáticos y texto propio;
  - ventana de salida a pantalla completa para proyector o segunda pantalla.
- **Grabación** de la mezcla en WAV de 24 bits y, si quieres, en vídeo MP4 (720p, H.264 + AAC).
- **Todo incluido**: FFmpeg se instala con el paquete y Demucs se instala, actualiza o desinstala con un botón desde **Ajustes → Componentes**, en un entorno privado.
- **Radios por Internet** en cualquier plato (directorio libre radio-browser.info, emisoras favoritas, reconexión automática).
- **Importar** la biblioteca de **Rekordbox** (XML), **VirtualDJ** (database.xml y listas) y **Mixxx** (SQLite): BPM y rejilla, tonalidad, cues, hot cues, puntos del automix, estrellas y listas; las rutas de Windows se encuentran por nombre.
- **Identificar canciones**: completa título, artista, álbum, año y portada con MusicBrainz y Cover Art Archive, o por el sonido con AcoustID.
- **Efectos externos**: plugins **LV2, VST3 y LADSPA** en cada plato y en el master, con su panel y sus ajustes guardados.
- **Control por voz** en español, libre y sin Internet (Vosk): «torna, siguiente», «torna, pon La Gota Fría», «torna, más energía»…
- **Teclas multimedia** y menú de sonido del escritorio (MPRIS): ⏯ ⏭ ⏮, título y carátula.
- **Presets de controladoras**: aplica las asignaciones libres de Mixxx (más de 200 modelos) con un clic; exporta e importa la tuya.
- **Vinilo de control (DVS)** con discos de timecode Serato, Traktor o MixVibes: velocidad, scratch y hacia atrás desde tus tocadiscos.
- **Stems con IA casi al instante**: Demucs separa primero el trozo que suena y sigue por trozos, con la tarjeta gráfica (CUDA/ROCm) si la hay.
- **Vídeo con la tarjeta gráfica**: decodificación y grabación por VAAPI, NVENC o Quick Sync, con vuelta automática al procesador.
- **Asistente DJ**: «2 horas para una boda, empieza suave, luego salsa…» y arma el set con tu biblioteca (con IA local Ollama opcional).
- **Letras con IA** (Whisper, sin Internet) para el karaoke de cualquier canción, y **voces naturales** (Piper) para saludos y cuñas.
- **Estructura de las canciones** (intro, coro, puente, outro) y **automix en frase**, como un DJ.
- **Exportar stems**: acapella, instrumental, batería, bajo y melodía a WAV o FLAC.
- **Control remoto desde el celular** (con PIN, por la wifi), **luces al ritmo** por Art-Net, sACN/E1.31 (WLED) o Enttec DMX USB Pro, **reloj MIDI** y **OSC** para otros aparatos y programas.
- **Escuela DJ**: diez lecciones que se comprueban solas y un **entrenador de beatmatching** de oído en tres niveles.
- **Vistas** (Clásica, Pro, Karaoke, Escenario con PIN y Táctil), **búsqueda de todo con Ctrl+K** y **centro de actividad** (tareas con progreso y cancelar, historial de avisos).
- **Sonido parejo**: volumen por la norma EBU R128 (−14 LUFS) y Match EQ automático de graves y agudos; silencios detectados sin cortar finales suaves.
- **Karaoke que no destroza la canción** (la voz solo se quita con stems de IA), botón LETRA independiente, búsqueda de letras desde la biblioteca y marcas de color para letra y stems.
- **Vídeo a 720p sin parpadeos**, marca propia (logo y nombre) y **emisión de vídeo en directo** a YouTube, Twitch o Facebook.
- **Efectos nuevos** (ping-pong, chorus, distorsión, autopan, ruido, spinback), **vinilo de control absoluto**, **rejilla variable**, **controladoras HID** y **música libre** (Jamendo, Internet Archive, ccMixter), también para las peticiones del público.
- **Grabación editable**: arregla después una mezcla que salió mal (une las canciones en compás) o quita tramos, sin tocar el original.
- **Manual completo** en español, de novato a experto: menú **? → Manual completo** (también en PDF).
- **Controladoras MIDI** con asignación por aprendizaje (pulsas «Aprender» y mueves el control) y **luces**: los LED de la controladora reflejan play, cue, loop, hot cues, key lock, CUE de auriculares y efecto.
- **Biblioteca inteligente**:
  - carpetas de música vigiladas: detecta canciones nuevas (las añade y analiza), movidas (las reconecta solas) y desaparecidas (te pregunta antes de quitarlas);
  - listas normales e **inteligentes**, **favoritas** (canciones y carpetas), **historial** por sesiones, valoraciones y veces sonada;
  - **edición de etiquetas** (título, artista, álbum, género, año, comentario) dentro del archivo;
  - **duplicados**: archivos idénticos y la misma canción con otro nombre, proponiendo conservar la de mejor calidad;
  - **copias de seguridad** diarias y antes de cada cambio grande, con recuperación automática si la base de datos se daña;
  - repara nombres de archivo con la codificación antigua de Windows;
  - **exporta** listas a USB (con .m3u8) y **graba CD** de audio o de datos.
- **Ventana integrada** sin barra del sistema (minimizar, maximizar y cerrar dentro de TornaDJ) y una interfaz que se adapta a la pantalla sin desplazamientos; el panel de vídeo aparece cuando hace falta.
- **Formatos**:
  - siempre: MP3, WAV, FLAC, OGG Vorbis y AIFF;
  - con **FFmpeg** instalado, además: M4A/AAC, ALAC, Opus, WMA, APE, WavPack, AC3/DTS, MPC, TTA, CAF y el audio de vídeos (MP4, MKV, WEBM, MOV, AVI…), con sus etiquetas.

## Instalar en Windows

Descarga **`TornaDJ-5.0.22-windows-x64-instalador.exe`** de la [página de descargas](https://github.com/frcprr-tech/TornaDJ/releases/latest) y ábrelo. Funciona en **Windows 10 (versión 1607 o posterior) y Windows 11 de 64 bits**; en Windows 7 y 8 no (el manual explica por qué y qué hacer con un PC viejo). Como el instalador no está firmado, Windows puede avisar «Windows protegió su PC»: **Más información → Ejecutar de todas formas**.

## Instalar en Linux

**Paquete .deb** (Ubuntu 24.04 o posterior, Linux Mint 22, Debian 13, Pop!_OS 24.04…):

```bash
sudo apt install ./tornadj_5.0.22_amd64.deb
```

Después aparece **TornaDJ** en el menú de aplicaciones. Para desinstalarlo: `sudo apt remove tornadj`.

**Paquete .rpm** (Fedora 40 o posterior, openSUSE Tumbleweed, RHEL/Alma/Rocky 10…):

```bash
sudo dnf install ./tornadj-5.0.22-1.x86_64.rpm        # Fedora / RHEL
sudo zypper install ./tornadj-5.0.22-1.x86_64.rpm     # openSUSE
```

El paquete instala también FFmpeg y Python. **Demucs** (stems de calidad de estudio, licencia MIT) se instala desde la propia aplicación: **Ajustes → Componentes → Instalar Demucs**, o con `tornadj --instalar-demucs`.

**Versión portable** (cualquier distribución con glibc 2.39 o posterior, sin permisos de administrador):

```bash
tar xzf TornaDJ-5.0.22-linux-amd64.tar.gz
cd TornaDJ-5.0.22-linux-amd64
./instalar.sh        # se instala en ~/.local (./desinstalar.sh para quitarlo)
```

En distribuciones más antiguas, compílalo desde el código (más abajo).

## Primeros pasos

1. Abre **Ajustes → Audio y MIDI** y elige tu tarjeta de sonido. En Linux:
   - **ALSA**: elige el dispositivo `pipewire` o `default` si tu sistema usa PipeWire (lo normal hoy). Otros programas pueden seguir sonando a la vez.
   - **JACK**: para la latencia más baja. Funciona también con `pipewire-jack`.
   - Un búfer de 256 muestras (unos 5 ms) suele ir bien.
2. En la biblioteca, pulsa **+ Añadir carpeta** y elige tu carpeta de música.
3. Carga una canción en cada plato con los botones **A** y **B**, arrastrándola o con doble clic. Se analiza sola en un segundo.
4. Pulsa **▶** en un plato y **SYNC** en el otro, y pasa de uno a otro con el **crossfader**.

### Atajos de teclado

| Plato A | Plato B | Acción |
|---|---|---|
| Q | P | Play / pausa |
| W | O | CUE (manténlo pulsado para escuchar) |
| E | I | SYNC |
| R | U | Loop |
| 1 – 4 | 7 – 0 | Hot cues |

← → mueven el crossfader (↓ lo centra) · Ctrl+← / Ctrl+→ cargan la canción seleccionada en A / B · Ctrl+F busca · F1 abre la ayuda.

## Compilar desde el código

Necesitas un compilador de C++17 y CMake 3.22 o posterior. JUCE se descarga automáticamente.

**Linux (Debian/Ubuntu):**

```bash
sudo apt install build-essential cmake ninja-build libasound2-dev libjack-jackd2-dev libfreetype-dev \
  libfontconfig1-dev libx11-dev libxcomposite-dev libxcursor-dev libxext-dev libxinerama-dev \
  libxrandr-dev libxrender-dev libxi-dev libsqlite3-dev
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr
cmake --build build
./build/TornaDJTests_artefacts/Release/TornaDJTests     # pruebas del motor
packaging/linux/build-packages.sh build dist            # crea el .deb, el .rpm y el .tar.gz
```

Al configurar, CMake aplica a JUCE un arreglo pequeño para las **teclas muertas** de Linux (tildes con «´ + a»), descrito en `cmake/PatchJuce.cmake`. Se puede desactivar con `-DTORNADJ_PATCH_JUCE=OFF`; si usas tu propia copia de JUCE (`-DJUCE_DIR=…`), el arreglo se escribe en esa copia una sola vez.

**Fedora** (RPM nativo): `rpmbuild -ba --build-in-place packaging/linux/tornadj.spec`.

**Windows** (Visual Studio 2022): `cmake -B build -A x64` y `cmake --build build --config Release`. Desde Linux se compila con clang-cl y el SDK de Windows (ver `docs/CONTINUAR.md`) y el instalador se genera con NSIS: `packaging/windows/build-windows.sh` (script `packaging/windows/tornadj.nsi`; en Windows, `makensis` con las mismas variables). Para SQLite hace falta la amalgamación compilada. Usa WASAPI y DirectSound. Para ASIO hace falta añadir el SDK de Steinberg y activar `JUCE_ASIO=1`.

**macOS** (Xcode): `cmake -B build -G Xcode` y `cmake --build build --config Release`. Usa CoreAudio. *La versión para Mac está en pausa: compila, pero no se prueba ni se publica.*

El archivo `.github/workflows/build.yml` compila automáticamente las tres plataformas en GitHub Actions.

## Cómo está hecho

El detalle técnico está en [docs/ARQUITECTURA.md](docs/ARQUITECTURA.md). En resumen:

- **Hilo de audio en tiempo real** separado de la interfaz:
  - no reserva memoria ni usa bloqueos;
  - la interfaz y la controladora MIDI le envían órdenes por una cola sin bloqueos y parámetros atómicos.
- **DSP propio, escrito desde cero**:
  - estirador de tiempo WSOLA (key lock);
  - ecualizador *isolator* con crossovers Linkwitz-Riley de 4º orden y compensación de fase;
  - filtro de variable de estado TPT;
  - eco con realimentación filtrada, reverb FDN de 8 líneas con matriz de Householder, flanger estéreo y puerta rítmica;
  - limitador con anticipación y retención de mínimo;
  - lectura con interpolación Hermite y eliminación de clics en los saltos.
- **Separación en stems propia**: STFT de 4096 puntos con HPSS (mediana temporal frente a frecuencial), filtro de graves para el bajo y detección de centro estéreo para la voz. Se procesa en streaming con poca memoria y los stems se guardan en 16 bits. Por construcción, la suma de los stems siempre reproduce la canción exacta.
- **Análisis propio**:
  - tempo por autocorrelación de ataques de graves, con refinado por peine (tempo y fase a la vez);
  - tonalidad por cromagrama de picos espectrales y perfiles tonales;
  - auto-gain por RMS con puerta de silencio.

### ¿Y los drivers, APO o módulos de kernel?

Un programa de DJ **no los necesita**, y VirtualDJ tampoco los usa para mezclar.

- **Windows APO y módulos LV2/PipeWire de todo el sistema** sirven para aplicar efectos a *todo* el sonido del ordenador. Es lo que hacen FxSound, Dolby Atmos o EasyEffects.
- **Drivers de kernel** sirven para que el sistema reconozca un hardware nuevo.

TornaDJ habla directamente con la tarjeta de sonido en modo usuario: ALSA/JACK (y PipeWire a través de ellos) en Linux, WASAPI/ASIO en Windows y CoreAudio en macOS. Así consigue baja latencia sin el riesgo de inestabilidad que supone un componente de kernel.

## Límites conocidos

- **Presets de controladoras**: se generan a partir de las asignaciones públicas de Mixxx; no se han probado con cada aparato real. Con «Aprender» se asigna cualquier controladora.
- **Spotify, SoundCloud y otras plataformas**: solo se integran con programas que tienen un acuerdo comercial con ellas; TornaDJ puede recibir el sonido de su aplicación en un plato (sin BPM ni forma de onda).
- **Interfaz en inglés y portugués, Mac y Flatpak**: en preparación.
- **Ableton Link**: todavía no está incluido (necesita la biblioteca oficial de Ableton); el reloj MIDI cubre la mayoría de casos.
- **Luces y control remoto**: probados enviando y recibiendo datos de red en el propio equipo, no con focos DMX, WLED ni celulares reales.
- **Primera instalación de Demucs**: necesita internet, porque descarga unos 1 GB una sola vez.

## Licencia

TornaDJ es **software libre**, gratis para siempre y para cualquiera, bajo la licencia **GNU AGPL v3** (archivo [LICENSE](LICENSE)). Usa el framework [JUCE](https://juce.com), también bajo AGPLv3.
