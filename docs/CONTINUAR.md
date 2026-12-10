# Cómo continuar TornaDJ (dentro de un mes o dentro de veinte años)

TornaDJ es software libre (AGPL-3.0-or-later). Esta guía está pensada para que **cualquier persona, o cualquier
asistente de inteligencia artificial**, pueda retomar el proyecto sin haber visto cómo se hizo.

> «Si no vives para servir, no sirves para vivir.»

---

## 1. Para que dure sin tocarlo

Un programa no caduca solo: deja de funcionar cuando cambia lo que lo rodea. TornaDJ ya reduce ese riesgo:

| Riesgo | Cómo está cubierto |
|---|---|
| Cambian las bibliotecas del sistema | JUCE va enlazado dentro del ejecutable; solo depende de ALSA, X11, FreeType y FontConfig, que llevan más de 20 años estables. |
| Desaparece un servidor | No usa cuentas ni servidores. Las únicas conexiones son opcionales (Demucs, letras LRCLIB, emitir). |
| FFmpeg cambia | Se usa como programa externo con opciones básicas que no han cambiado en 15 años. |
| Se pierde el código | **Publícalo** en Codeberg y GitHub. [Software Heritage](https://www.softwareheritage.org) archiva los repositorios públicos para siempre (puedes pedir el archivo en «Save code now»). |
| Una distribución futura no lo arranca | Genera también un **AppImage** o un **Flatpak** (ver §6), que llevan dentro sus bibliotecas. |
| Nadie sabe cómo está hecho | Este documento, `docs/ARQUITECTURA.md`, los comentarios en español del código y las pruebas automáticas. |

Recomendación: cada año o dos, compila en la distribución más reciente y pasa las pruebas
(`./TornaDJTests`). Si todo dice `[OK]`, publica una versión nueva con el mismo código.

---

## 2. Compilar

Requisitos: CMake ≥ 3.22, Ninja, un compilador C++17 (GCC o Clang) y las cabeceras de ALSA, JACK, FreeType,
FontConfig y X11.

```bash
# Fedora
sudo dnf install cmake ninja-build gcc-c++ git alsa-lib-devel jack-audio-connection-kit-devel \
     freetype-devel fontconfig-devel libX11-devel libXcomposite-devel libXcursor-devel libXext-devel \
     libXinerama-devel libXrandr-devel libXrender-devel libXi-devel ffmpeg
# Debian / Ubuntu
sudo apt install cmake ninja-build g++ git libasound2-dev libjack-jackd2-dev libfreetype-dev \
     libfontconfig1-dev libx11-dev libxcomposite-dev libxcursor-dev libxext-dev libxinerama-dev \
     libxrandr-dev libxrender-dev libxi-dev ffmpeg

git clone https://github.com/juce-framework/JUCE.git ~/JUCE      # JUCE 8 o posterior
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DJUCE_DIR=~/JUCE
cmake --build build
./build/TornaDJTests_artefacts/Release/TornaDJTests              # deben salir todas en [OK]
./build/TornaDJ_artefacts/Release/TornaDJ
packaging/linux/build-packages.sh build dist                     # .deb, .rpm y .tar.gz
```

Modos útiles para probar sin tarjeta de sonido ni pantalla:

```bash
xvfb-run -a ./TornaDJ --null-audio --demo cancion1.mp3 cancion2.mp3 --screenshot captura.png
TORNADJ_DEMO_WAIT=75000 xvfb-run -a ./TornaDJ --null-audio --demo /carpeta/con/musica --screenshot a.png   # automix
./TornaDJTests cancion.mp3          # decodifica, lee etiquetas y analiza un archivo
```

Variables de la demostración: `TORNADJ_DEMO_TAB` (0 automix, 1 sampler, 2 vídeo), `TORNADJ_DEMO_BIGVIDEO`,
`TORNADJ_DEMO_KARAOKE`, `TORNADJ_DEMO_MINI`, `TORNADJ_DEMO_STYLE`, `TORNADJ_DEMO_MIX`, `TORNADJ_DEMO_ORDER`,
`TORNADJ_DEMO_REC`, `TORNADJ_SHOT_SETTINGS`.

---

## 3. Mapa del código

```
src/
  Main.cpp                 arranque, ventana principal, opciones de consola (--restablecer, --instalar-demucs…)
  engine/                  TODO lo que no es interfaz (se prueba sin pantalla)
    AudioEngine.*          hilo de audio: platos, mezclador, sampler, limitador, grabación, toma para emitir
    Deck.*                 un plato: reproducción, WSOLA (key lock), loops, cues, efectos FX1/FX2, stems
    dsp/                   filtros (Linkwitz-Riley, SVF), efectos, limitador — algoritmos propios
    Analyzer.*             decodificar, onda, BPM y rejilla, tonalidad (Krumhansl/Camelot), auto-gain
    StemSeparator.*        separación propia (STFT + HPSS) y Demucs opcional (con caché)
    TrackLoader.*          hilo que carga y analiza canciones
    FFmpeg.*               decodificar, leer y ESCRIBIR etiquetas, todo vía el programa ffmpeg
    TagReader.*            etiquetas ID3/Vorbis propias (sin dependencias)
    Broadcast.*            emisión a Icecast: toma sin bloqueos → ffmpeg → servidor, con reconexión
    Lyrics.*               letras LRC y descarga desde LRCLIB
    Components.*           instalar/actualizar FFmpeg, Demucs (Python 3.12 propio) y herramientas de CD
  library/
    Library.*              base de datos JSON: canciones, listas, listas inteligentes, historial
    LibraryMaint.cpp       favoritas, carpetas vigiladas, movidas/desaparecidas, duplicados, copias de seguridad
    FileNames.*            reparar nombres con codificación antigua (Latin-1/Windows-1252 → UTF-8)
    Export.*               exportar a USB (.m3u8) y grabar CD de audio/datos (cdrskin, xorriso)
  midi/                    controladoras MIDI: aprender, luces
  video/                   clips (fotogramas JPEG), decodificador, mezclador de vídeo (transiciones, efectos, karaoke)
  ui/                      interfaz JUCE
    MainComponent.*        ventana principal, cabecera, automix, historial, mini reproductor, modo demo
    DeckView, MixerView, WaveformView, LibraryView, SamplerView, VideoView, AutomixPanel, MiniPlayer, SettingsWindow
tests/EngineTests.cpp      pruebas del motor y de la biblioteca (sin interfaz)
docs/manual/manual.html    manual completo; va DENTRO del ejecutable (menú ? → Manual)
packaging/linux/           .deb, .rpm (escritor RPM propio + verificador), .spec, .desktop, metainfo
```

Reglas de la casa (respétalas o algo se romperá):

1. **El hilo de audio nunca espera**: nada de `new`, bloqueos, archivos ni `juce::String` dentro de
   `AudioEngine::renderChunk`. Todo lo que entra va por la `CommandQueue` o por atómicos.
2. **Textos con tildes**: en la interfaz se escriben con `T ("Canción")`; en el motor con
   `juce::String::fromUTF8 ("…")`. Un literal con tildes sin envolver sale con caracteres raros.
   Comprobación rápida: el script de la sección 7.
3. **Nada se borra sin permiso**: desaparecidas y duplicados siempre preguntan y hacen una copia de
   seguridad antes. Los archivos van a la papelera, no se eliminan.
4. **Cada función nueva lleva su prueba** en `tests/EngineTests.cpp` si no necesita pantalla.
5. Todo el texto visible está en español claro, pensado para alguien que nunca ha mezclado.

---

## 4. Texto para empezar un chat nuevo con una IA

Copia esto, adjunta el código (o el enlace al repositorio) y añade al final lo que quieras hacer:

```text
Eres un ingeniero experto en C++17, JUCE, DSP de audio en tiempo real y Linux.
Vas a continuar TornaDJ, un software de DJ libre (AGPL-3.0-or-later) para Linux con motor de audio propio.
Antes de cambiar nada:
  1. Lee docs/CONTINUAR.md y docs/ARQUITECTURA.md.
  2. Compila (sección 2) y ejecuta ./TornaDJTests: todo debe salir [OK].
Reglas: el hilo de audio no puede bloquear ni reservar memoria; los textos con tildes van envueltos en
T("…") (interfaz) o juce::String::fromUTF8("…") (motor); toda la interfaz y el manual en español sencillo;
nada se borra sin preguntar; cada función nueva lleva prueba en tests/EngineTests.cpp y su sección en
docs/manual/manual.html; al terminar, sube la versión en CMakeLists.txt y packaging/linux/tornadj.spec,
genera los paquetes con packaging/linux/build-packages.sh y verifica el .rpm con verify-rpm.py.
Prueba lo que hagas de verdad (modo --null-audio --demo con xvfb-run y capturas), no supongas que funciona.
Lo que quiero hacer ahora es: …
```

---

## 5. Ideas pendientes (por si quieres seguir)

- **MPRIS** (D-Bus): que las teclas multimedia del teclado y los controles del escritorio manejen el
  mini reproductor.
- **Cuatro platos** (el motor ya está pensado por plato; habría que ampliar la interfaz y el mezclador).
- **Vídeo por GPU** (OpenGL) para salidas 1080p/4K con menos CPU.
- **Stems con IA en tiempo real** (hoy: separación propia instantánea + Demucs en segundo plano y caché).
- **Perfiles de controladoras** populares (hoy se asignan con «Aprender»).
- **AppImage/Flatpak** oficiales y publicación en Flathub.
- Traducción a otros idiomas (todos los textos pasan por `T (…)`, se puede añadir un sistema de traducción).

---

## 6. AppImage o Flatpak (para que arranque en distribuciones futuras)

- **AppImage**: instala en una carpeta (`DESTDIR=AppDir cmake --install build --prefix /usr`), copia
  `ffmpeg` y `ffprobe` estáticos a `AppDir/usr/bin` (TornaDJ los busca primero junto a su ejecutable) y
  usa `linuxdeploy --appdir AppDir --output appimage`.
- **Flatpak**: base `org.freedesktop.Platform` (incluye FFmpeg en la extensión `ffmpeg-full`), permisos
  `--socket=x11 --socket=pulseaudio --device=all --filesystem=xdg-music --share=network`.

---

## 7. Comprobaciones rápidas antes de publicar

```bash
# literales con tildes sin envolver (debe salir vacío salvo comentarios y textos de varias líneas ya envueltos)
grep -rnP '"[^"]*[^\x00-\x7F][^"]*"' src | grep -v 'T (\|fromUTF8\|//' | head
./build/TornaDJTests_artefacts/Release/TornaDJTests
python3 packaging/linux/verify-rpm.py dist/tornadj-*.rpm
```

## 4.6.0 (tanda 6 «Fiesta total»)
- Control remoto: src/party/Remote*.cpp, servido por RequestServer::extra en /dj y /api/dj/* (PIN, bloqueo 60 s).
- Luces: src/lights (Art-Net/sACN/Enttec, 40 Hz), ventana ui/PartyWindows.cpp (aparatos en datadir/luces.json).
- Sincronía: src/sync/Clock (reloj MIDI 24 ppqn + OSC /tornadj/*). Ableton Link pendiente (falta el SDK).
- Escuela: ui/SchoolWindow (lecciones autocomprobadas, entrenador; usa ctx.hideBpm y GlobalParams::syncDisabled).
- Grabación editable: src/mix/MixEdit (registro «.wav.tornadj-sesion» a 10 Hz), ui/MixEditorWindow.
- Demo: TORNADJ_DEMO_WINDOW=remote|lights|sync|school|editor, TORNADJ_DEMO_SCHOOL=trainer, TORNADJ_DEMO_HOLD=ms.

## 4.7.0 (peticiones del usuario + parte de la tanda 7)
- Hecho de la tanda 7: efectos nuevos (dsp/Effects.h), DVS absoluto (engine/TimecodePosition), rejilla variable
  (TrackAnalysis::beats, beatgrid::*), HID (midi/Hid, regla udev), música libre (free/FreeMusic, ui/FreeMusicWindow).
- Pendiente de la tanda 7: interfaz en inglés/portugués (T() con catálogos) y Windows/Mac/Flatpak.
- Vídeo: Clip decodifica en streaming a 720p (sin -hwaccel); el mezclador no reescribe una imagen que la pantalla
  aún tiene (causa de las franjas negras). Marca (Mixer::Brand), emisión RTMP (video/VideoStream, segunda toma del master).
- Sonido: analyzer::measureLoudness (BS.1770, K exacta), Sonido parejo (matchLow/HighDb en el plato), soundBounds.
- Karaoke: DeckParams::vocalsHqOnly (voz solo se quita donde Demucs está listo). LETRA independiente.
- Cierre: MainComponent::prepareForQuit + vigilante de 4 s en Main.cpp (TORNADJ_SHUTDOWN_LOG=1 mide los pasos).
- Demo: TORNADJ_DEMO_BRAND, _VIDEOSHOT (guarda -video.png/-stream.png), _STREAM=/ruta.flv, _SCHOOL=trainer.

## 4.8.0
- Letras: Lyrics::sungFraction (palabras / voz de los stems / sílabas), analyseVoice, saveOffset; Whisper escribe LRC con palabras.
  VideoMixer predice la posición entre bloques y suma 1 fotograma + lyricsOffset (ajuste general).
- Automix: AutomixQueue::Item::finished; solo se guarda «played» si terminó; clearPlayed quita solo las terminadas.
  Escenarios de prueba: TORNADJ_DEMO_LEFTOVER=ab|mid|ba|b y TORNADJ_DEMO_RESTART="ms[:pausa][:vaciar]" con --demo <carpeta>.
- Peticiones por nombre (path «texto:…»), MainComponent::enqueue las resuelve.
- Base común: ui/Workspace (CommandPalette Ctrl+K, ActivityPanel, StageView), TaskCenter y NoticeLog en AppContext.
- Vistas: MainComponent::setSkin (Clásica, Pro, Karaoke, Escenario, Táctil), prop «skin», PIN «stagePin». TORNADJ_DEMO_SKIN=n.
- Pendiente: editor de vistas con paneles arrastrables, perfiles de evento con su vista, idiomas, Windows/Mac/Flatpak.

## 4.9.0
- Automix: la causa real del «salta la primera canción» era una carrera: tras PLAY, el motor tarda en poner
  playing=true y el tick veía «nada suena» y cargaba la siguiente ENCIMA. Arreglo: am.starting/startingAt (espera ≤5 s).
  Reproducción: TORNADJ_DEMO_PLAYLAG=ms (retrasa el PLAY). «Siguiente ⏭» = automixSkip() (mezcla de 3 s, Ctrl+N).
- Letra: Lyrics::analyseVoice con umbral de Otsu (separabilidad ≥0,45), desfase general ±4 s y enganche por línea
  (Line::orig/Word::orig: repetir no acumula; se respeta [offset:] manual). Prop «lyricsAuto». Pruebas en EngineTests.
- Atajos: tabla única en ui/Shortcuts.h (F1, Ctrl+K, manual). GlobalKeys (KeyListener en la ventana) para cuando
  nada tiene el foco; en Linux Ctrl+letra llega en minúscula. TORNADJ_DEMO_KEYS="ms:ctrl+K" simula teclas por el peer.
- Cabecera: buscar/actividad/mini/ayuda dentro de AJUSTES ▾; CPU de verdad (/proc, % del equipo) y RAM en dos líneas.
- Vistas propias: ui/ViewLayout (paneles en fracciones, .tdjvista en datadir/vistas), SkinCustom, LayoutEditor
  (vista previa en vivo), ondas verticales = WaveformView rotado con setTransform. TORNADJ_DEMO_VIEW=n, _WINDOW=layout.
- Organize.cpp: perfiles (.tdjperfil en datadir/perfiles: ajustes salvo lista negra, automix, luces, logo en base64),
  lista de comprobación (Ctrl+T), asistente de primera vez (prop firstRunDone). _WINDOW=checklist|wizard, _PROFILE=1.
- Ajustes por tarea + buscador (SettingsWindow: SettingsContent con secciones, accesos directos vía ctx.runCommand,
  selectOld() traduce las pestañas antiguas 0-6). _WINDOW=settings, _SECTION=n, _SEARCH=texto.
- Listas inteligentes: energía, letra, stems IA, etiquetas (LibEntry::tags, «tg»), no sonó en N días; Library::markProvider.
- CPU: ondas en imagen propia (el recorte complejo de JUCE hacía caro cada fillRect), sin repintar si nada se mueve,
  vista previa de vídeo a 15 fps (previewOnly), modo ahorro (prop uiEco, 30 Hz), waitForProcessToFinish tras ffprobe.
  Medir: /tmp/meas.sh (CPU por /proc) y TORNADJ_VIDEO_PROFILE=1 (ms por fotograma del mezclador de vídeo).
- Pendiente: interfaz en inglés/portugués; Windows/Mac/Flatpak; decodificar JPEG más rápido (libjpeg-turbo opcional).

## Próxima tanda (el usuario dará la orden; hacerlo todo junto)
1. Canciones en memoria a 16 bits (mitad de RAM; el procesado sigue en 32 bits).
2. Vídeo: decodificar JPEG con libjpeg-turbo si está instalada (dlopen; si no, el decodificador de JUCE).
3. Tema claro / oscuro / automático (VISTA ▾ y Ajustes; guardado en los perfiles de evento).
4. Resto de la tanda 7: interfaz en inglés y portugués; Windows, Mac y Flatpak.
5. Karaoke: a veces no quita la voz o lo hace a destiempo aunque la canción esté preparada; «Crear la letra con IA»
   (Whisper) parece no funcionar. Revisar: stems por trozos (vocalsHqOnly solo quita donde Demucs terminó),
   alineación temporal de los stems de Demucs, caché de stems y registro de Whisper. Pedir registro al usuario.
6. Identificar en Internet: traer también el GÉNERO (hoy no se pide: MusicBrainz necesita inc=genres+tags
   en una consulta aparte de la grabación / release-group; AcoustID con meta «recordings releases» tampoco lo trae).
7. Manual: capítulo de requisitos del sistema (mínimos y recomendados por uso, RAM real por canción/stems,
   disco, sistema) y un apartado claro de «cómo mejorar el rendimiento».
8. Búsqueda exhaustiva de errores: compilación con ASan/UBSan (pruebas + demos), análisis estático,
   pruebas de estrés y de entradas raras (LRC, JSON, importadores, mapas MIDI), recorrido de todas las ventanas.
9. Atajos: TornaDJ reacciona a teclas pulsadas cuando el usuario trabaja en OTRA ventana (o está minimizado).
   Los atajos solo deben actuar con la ventana principal activa y al frente (comprobar isActiveWindow /
   hasKeyboardFocus del pico, ventanas propias de TornaDJ como Ajustes, salida de vídeo, mini reproductor).
10. 4.8.0 y 4.9.0: a ratos casi se congela y el sonido suena raro, luego se arregla. Añadir un vigilante que
    registre los bloqueos del hilo principal y los cortes del audio (xruns) con lo que pasaba en ese momento
    (análisis, stems, letras, vídeo, búsquedas en disco); revisar trabajo pesado en el hilo de mensajes
    (marcas de letra/stems por fila, listas inteligentes, análisis de voz) y prioridades de los hilos.
11. SYNC sin querer: hoy no hay «deshacer» (es de un toque: cambia pitch y rango). Propuesta: pulsar SYNC otra vez
    en 3 s deshace (pitch, rango y salto de fase), y un atajo para volver el pitch a 0.
12. Confirmado: escribiendo en Firefox (otra aplicación) TornaDJ recibe los atajos. Investigar (no es HID: los
    teclados se excluyen). Revisar XWayland/foco, KeyListener global y KeyPress::isKeyCurrentlyDown (consulta
    el teclado de todo el sistema).
13. Vista Escenario: con Ctrl+1…6 se entra pero no se sale (los atajos se bloquean ahí a propósito). Que Ctrl+número
    salga de Escenario si no hay PIN, y que pida el PIN si lo hay.
14. 16 bits: hacerlo opción «Calidad de la música en memoria» (Automático: 32 bits con ≥16 GB de RAM, si no 16 bits
    con dither), y explicar en el manual. Los stems ya se guardan a 16 bits desde siempre.
15. «Los botones de abajo no dejan ver lo que dice o lo que escribí»: esperando la captura (no llegó la imagen).
16. Ctrl+B pulsado varias veces seguidas: parece saltar a la siguiente y luego volver. Revisar automixPrevious
    (reordenar la cola + mixNow repetidos) y hacerlo idempotente.
17. Letra: el menú dice «Esperando la voz separada (stems)» y el color va unos milisegundos tarde. Diferenciar
    «sin stems» de «la voz no se distingue bien»; ajuste automático también sin stems (o pedir stems solos
    al activar LETRA/KARAOKE); revisar el adelanto del fotograma.
18. Avisar al terminar Demucs, Whisper, análisis y descargas (notificación + sonido opcional + Actividad).
19. Demucs muy lento y sin progreso visible: mostrar % y tiempo estimado en la lista y en Actividad, usar todos
    los núcleos / GPU, prioridad; medirlo.
20. GNOME (Fedora, Wayland): F11 / pantalla completa no oculta la barra superior de GNOME. Usar el estado
    _NET_WM_STATE_FULLSCREEN real (kiosk) y probar en XWayland.
21. «Rehacer stems» si no gusta el resultado (borrar la caché de esa canción y volver a separar); hoy pulsar
    «Preparar stems» otra vez no hace nada.
22. Karaoke con stems de Demucs ya terminados y no baja la voz. Sospecha: la canción estaba cargada con los stems
    rápidos (method != "Demucs") y al terminar el lote de la biblioteca no se cambian en el plato; Deck.cpp
    solo quita la voz si stems->method == "Demucs". Cambiar en caliente los stems del plato al terminar Demucs.
23. Whisper: «no generó la letra… metadata errors». Pedir el texto exacto. Mostrar claramente si Whisper está
    instalado (Componentes / IA libre) y probar la instalación (pip metadata, ctranslate2).
24. Asistente DJ: «descargar Qwen» no se instala (Ollama). Pedir el mensaje; revisar si Ollama está instalado.
25. MP4 1080p sin GPU: al cargarlo TornaDJ casi se cuelga (luego se ve bien y sincronizado). Revisar qué corre en
    el hilo de mensajes al cargar vídeo (ffprobe, carátula, primer fotograma, decodificar el audio con FFmpeg),
    pasarlo a segundo plano y bajar la carga de FFmpeg (escalado 1080→720 con -threads y fast_bilinear).
26. «¿El vídeo no hace automix?»: los MP4 son formato admitido y deberían mezclarse; pedir qué pasó exactamente
    (no entra en la cola / suena pero el vídeo no cambia / no mezcla) y probar automix con vídeos.
27. CAUSA ENCONTRADA (no corregida aún): con vídeo en LOS DOS platos, MainComponent::timerCallback (frame%30)
    compara cada clip con un solo `lastVideoClip`: A≠último → abre VÍDEO; B≠último → abre VÍDEO… cada segundo.
    Por eso no se puede quedar en AUTOMIX («Esta canción trae vídeo: se abrió el panel VÍDEO» sin parar).
    Arreglo: recordar el último clip POR PLATO y abrir VÍDEO solo una vez por canción nueva (y nunca si el
    usuario eligió otra pestaña después).
28. Abrir VÍDEO solo: nunca durante el automix; como mucho la primera vez en la sesión al cargar un vídeo a mano,
    y opción en Ajustes → Vídeo y karaoke «Abrir el panel VÍDEO al cargar un vídeo» (sí / solo la primera vez / no).
29. Mi marca: poner el logo también desde una dirección de Internet (Drive, Blogger, Imgur…). Descargarlo una vez
    y guardarlo en datadir/marca (sigue funcionando sin Internet). Drive: convertir el enlace de compartir
    (/file/d/<id>/view) en descarga directa; avisar si el archivo no es público o no es una imagen.
30. Mi marca → lema: no se pueden escribir tildes. Probable causa general: JUCE en Linux no compone las teclas
    muertas (´ + a = á) sin método de entrada (XIM/IBus). Comprobar en todos los campos (buscador, nombre, letras);
    si es general, componer las teclas muertas en TornaDJ (acentos, diéresis, ñ ya funciona) o activar XIM.
31. Mi marca: el lema largo queda cortado. Ajustar solo: primero reducir la letra (hasta un mínimo legible),
    luego partir en 2 líneas, y avisar en el editor (vista previa) si aun así no cabe; lo mismo en la pantalla
    de espera y en la emisión.
32. Mi marca: el logo pierde calidad. Causas: (a) se reduce a 512 px al cargarlo; (b) se dibuja dentro de la imagen
    de 1280×720 del mezclador, que luego se amplía a la TV (1080p/4K); (c) calidad de remuestreo del dibujo.
    Arreglo: guardar el original (hasta 2048 px), dibujar la marca de la pantalla a la resolución real de la
    ventana de salida (encima del vídeo, no dentro del fotograma de 720p), alta calidad de remuestreo, admitir
    SVG; en grabación/emisión, a la resolución de salida.
33. Automix: algunas mezclas empiezan antes de que termine la canción. Revisar con el registro del usuario:
    (a) «en frase» adelanta la mezcla hasta una frase (32 tiempos, ~15 s) para entrar en el outro;
    (b) soundBounds (umbral −50 dB relativo / −60 dBFS) puede dar un final temprano en finales que se desvanecen
    largo o con silencios en medio; (c) mezcla de 6-16 s que empieza «remaining − fadeUsed».
    Añadir opción «Dejar que la canción termine» (mezcla solo en el final real, corta) y mostrar en la onda dónde
    empezará la mezcla (marca SALE automática) para que se vea antes de que pase.
34. Registro del usuario (23-nov, 4.9.0), hallazgos:
    a) Mezclas «en frase» larguísimas: 20-34 s antes del final (A besitos 28 s, Adicta al Dolor 27,5 s, Adiós Amor
       32 s, Al Taller del Maestro 31,7 s). Causa: phraseMix alarga fadeUsed hasta 64 tiempos y empieza en el outro;
       con baladas/vallenato y BPM dudosos (73/141 «compatibles» por ×2) se nota como corte. Limitar a ~16 tiempos
       o 12 s, exigir BPM fiables y estructura clara; opción «Dejar que la canción termine».
    b) Desde las 12:05 todas las mezclas duran 31 s («mezcla 31.0», también entre MP3): ¿cambió el usuario la
       duración de la mezcla en Ajustes del automix? Verificar; si no, es un fallo (mixSeconds/vídeo).
    c) El automix metió las GRABACIONES del usuario (mezcla-2026-…wav/.mp4) en la cola (relleno «parecidas» o
       biblioteca con Música/TornaDJ Grabaciones). Excluir grabaciones del automix y del relleno.
    d) Vídeos 1080p: «cargar en B: Queen…» 3 veces en 15 s → loadNext reintenta a los 6 s porque la carga tarda
       más; cada reintento vuelve a decodificar (más cuelgue). No reintentar mientras el cargador siga ocupado.
    e) tempo 1.080 (10:48), 0.988, 1.039, 0.972 en mezclas: el pitch movido por las teclas A/S/K/L recibidas desde
       Firefox → confirma el «sonido raro» (keylock estirando) y el fallo de atajos globales.
35. Editor de vista: imán de verdad (bordes que se pegan a los bordes de los otros paneles y a los de la ventana,
    con guías visibles) y empuje: al soltar un panel en medio de otros, los demás se apartan / reacomodan
    (como en un mosaico) en vez de quedar encima (rojo). Opción: mantener Alt para mover libre sin imán.
36. Editor: la casilla «Ondas verticales» solo gira las ondas en su sitio (la distribución entre los platos está en
    «Empezar desde… → Ondas verticales»). Al marcar la casilla, recolocar solas las ondas como columna entre los
    platos (empujando paneles), o preguntar; y al desmarcarla, volver a ponerlas arriba.
37. Asistente de primera configuración (y Lista de comprobación): no se pueden maximizar. ToolWindow en Organize.cpp
    se crea solo con cerrar+minimizar; usar allButtons y que el contenido se adapte al tamaño. Revisar TODAS las
    ventanas propias (Luces, Remoto, Escuela, Música libre…) para que se puedan maximizar.
38. Asistente: paso propio para la carpeta de VÍDEOS (además de la de música), con sugerencia de ~/Vídeos y aviso de
    que los vídeos se mezclan como canciones (y del rendimiento sin GPU con 1080p).
39. Componentes → actualizar FFmpeg en Fedora 45 con FFmpeg de RPM Fusion: TornaDJ pide «dnf upgrade ffmpeg-free»
    y dnf responde «ffmpeg-free disponible, pero no instalado» (error que asusta), aunque luego dice «FFmpeg 9.0.2
    listo». Detectar el paquete real (rpm -qf $(command -v ffmpeg) → ffmpeg de RPM Fusion o ffmpeg-free) y
    actualizar ese; no mostrar el error de dnf como fallo. Demucs: «al día» comprobado sin volver a descargar.
40. CAPTURA (pantalla 1600×900): «los botones tapan el texto» = diálogo de LISTA INTELIGENTE: es un AlertWindow más
    alto que la pantalla; Guardar/Cancelar quedan encima de «Con las etiquetas» y «Que no haya sonado…». Rehacerlo
    como ventana propia con desplazamiento o en dos columnas; revisar todos los AlertWindow largos.
41. CAPTURA Whisper: «Whisper no generó la letra … av/container/core.py line 479 in av.container.core.open …
    unexpected keyword argument 'metadata_errors'». Incompatibilidad faster-whisper ↔ PyAV nuevo (quitó
    metadata_errors). Arreglo: fijar «av<15» (versión compatible) al instalar/actualizar Whisper, y además pasar
    el audio ya decodificado (WAV de la voz leído con soundfile → numpy) para no depender de PyAV.
42. Pendiente de probar por el usuario: emisión de radio (Icecast) y de vídeo, todo el hardware (bloque 9) y la
    tabla de rendimiento (bloque 10) — esta última hace falta para los requisitos del manual.
43. EQUIPO REAL DEL USUARIO: Intel Core i5-7200U (2 núcleos / 4 hilos, 2016), Intel HD Graphics 620 integrada
    (tiene VA-API: decodifica H.264/HEVC por hardware → aprovecharla para el vídeo), 15,5 GB de RAM, Fedora 45.
    Medidas 4.9.0 (CPU en % del equipo, Firefox abierto con 1 pestaña), sin chasquidos en ningún caso:
      dos canciones sin vídeo 10 % · 320 MB | modo ahorro 6 % · 320 MB | vídeo en la pestaña 24-32 % · 547 MB |
      salida de vídeo a pantalla completa 0-91 % · 1,5-2 GB (!) | karaoke IA + letra 28-30 % · 684 MB |
      Demucs preparando mientras suena 0-97 % (rojo 2-3 veces) · 2,5-3,2 GB.
    A revisar: (a) pantalla completa: RAM 1,5-2 GB y picos de CPU → escalado por software de 1280×720 a la
    pantalla en cada fotograma y/o imágenes nuevas por fotograma (busy() en Mixer::run crea otra imagen si la
    pantalla sigue con la anterior) → reutilizar un juego fijo de imágenes, escalar con la GPU/OpenGL o al
    tamaño justo una vez; (b) Demucs: bajar su prioridad (nice) y limitar hilos (deja 1 núcleo libre al audio);
    (c) el primer punto «la RAM no sube sin parar en 30 min» quedó SIN marcar: preguntar.
44. Registro: desde las 12:05 siguen saliendo mezclas de 31 s («mezcla 31.0») — confirmar con el usuario si es la
    duración de mezcla que puso en Ajustes del automix.
45. Mezclas de 31 s: RESUELTO el misterio con captura. El deslizador «Mezcla:» del panel AUTOMIX estaba en 31 s sin que
    el usuario lo eligiera (a las 11:01 marcaba «2 compases»). Probable: la rueda del ratón al desplazar la cola
    pasa por encima del deslizador y lo mueve. Arreglo: el deslizador no responde a la rueda (o solo con Ctrl),
    muestra un aviso al cambiar, y el menú «Duración de la mezcla» marca con ✓ la opción activa (con un valor
    personalizado, una línea «Personalizada: 31 s ✓»). RAM a lo largo de 30 min: el usuario no lo comprobó; la
    vigilancia de RAM irá en el vigilante de rendimiento.
46. Manual: al principio, una PRESENTACIÓN de TornaDJ: sus bondades, un resumen breve de lo que hace y lo que se
    puede hacer con él (para enganchar); el detalle queda en el resto del manual.
## Plan acordado para 5.0: etapa 1 (beta 1: revisión de errores + fallos del usuario), etapa 2 (beta 2: rendimiento
## y mejoras), etapa 3 (final: idiomas, Flatpak/Windows/Mac, manual completo). Cada etapa termina con paquetes.
## Etapa 1 — hecho (sesión recuperada 13:46-13:53 + esta)
- windowHasFocus() (Process::isForegroundProcess + peer->isFocused, no minimizada) antes de cualquier atajo;
  TORNADJ_KEYLOG=1 imprime tecla + primer plano + foco + minimizada (para diagnosticar en el equipo del usuario).
- leaveStage(): Ctrl+1…6 sale de Escenario (pide PIN si lo hay).
- Automix: letFinish («Dejar que la canción termine»), frase como mucho 16 tiempos/10 s antes y mezcla ≤ 14 s,
  grabaciones propias fuera de la cola/relleno (isOwnRecording), carga fallida se salta, no recarga en 45 s,
  deslizador sin rueda, menú con «Personalizada ✓», Ctrl+B una vez por mezcla (4 s).
- Vídeo: pestaña VÍDEO por plato, nunca en automix, ajuste «videoTabAuto» (nunca/primera vez/siempre).
- Stems: Demucs con nice 12 y CPUs−1 hilos; progreso % y tiempo restante en Actividad; al terminar se cambian en
  caliente en el plato; «Rehacer los stems de alta calidad»; con caché de IA no se hace la separación propia.
- Whisper: el WAV se pasa como números (numpy) y se instala «av<15» (error metadata_errors de PyAV 15).
- Letra: mensajes separados «aún sin voz separada» / «la voz no se distingue»; en automix con letra se pide la
  separación rápida (modo 1) aunque los stems estén en pausa.
- ctx.notifyDone: aviso del escritorio (notify-send) si la ventana no está delante; ajuste «desktopNotify».
- Vídeo: Mixer::scaleInto (bilineal propio) deja la imagen escalada a la ventana de salida (latestScaled); la marca
  se dibuja a ese tamaño. lightDecode(): solo vista previa → 640×360 fast_bilinear; FFmpeg con nice -n 4.
  Sin juce_opengl: faltan cabeceras EGL en el equipo de compilación (queda para la etapa 2 con VA-API).
- Marca: logo hasta 1024 px, Mixer::downscale (promedio por mitades), caché por tamaño compartida, SVG, forma
  (auto/círculo/entero, «brandLogoShape»), logo desde enlace (Drive → uc?export=download&id=, Blogger → s0),
  lema: letra al 70 % → dos líneas → aviso (Mixer::brandFit).
- Teclas muertas: cmake/PatchJuce.cmake + juce-deadkeys.inc (se aplica a JUCE al configurar, marca TORNADJ_DEADKEYS).
  Lógica probada con un programa aparte; no probado con un teclado real.
- ToolWindow con maximizar; asistente con carpeta de vídeos; editor de lista inteligente en dos columnas
  (DialogWindow); Identify trae género (bestGenre/fetchGenre); FFmpeg: actualiza el paquete dueño (rpm -qf/dpkg -S).
- setTrueFullScreen (ui/Fullscreen.cpp): _NET_WM_STATE_FULLSCREEN por Xlib cargada con dlopen. Sin probar en GNOME.
- SYNC deshacer (3 s) y Mayús+A/S/K/L tempo a 0; editor de vista: imán + empujar + «Ondas verticales» recoloca.
- Watchdog (ui/Watchdog.cpp): rendimiento.log con bloqueos >500 ms, xruns y memoria/CPU cada minuto.
- Demo: TORNADJ_DEMO_OUTPUT, _STALL, _PAGE (ajustes y asistente), _BRAND=largo, ventanas «smartlist» y «brand»;
  avisos impresos en la salida en modo demo. /home/claude/tools/fakein: «map» y «drag».
- Versión 5.0.0-beta1: TORNADJ_VERSION_SUFFIX en CMake; .deb 5.0.0~beta1, .rpm 5.0.0-0.beta1.

## Pedido para la próxima versión (24-11): «Revisar la salud de las canciones»
Revisar una canción, una lista, una selección o toda la biblioteca y avisar de las dañadas para cambiarlas.
Detectar: errores de decodificación (FFmpeg -v error / fotogramas corruptos), archivo cortado (termina de golpe,
dura menos que su cabecera), silencios digitales a mitad (ceros exactos) y huecos, bajones bruscos de volumen o de
un canal, un canal mudo/invertido (hueco en mono), saturación (muestras seguidas a tope), clics/chasquidos
(saltos de la derivada, CD rayado), saltos/repeticiones de CD (bloques idénticos repetidos), calidad falsa o muy
comprimida («gangosa»: corte de agudos ~11/15/16 kHz aunque diga 320 kbps), DC, frecuencia de muestreo baja.
Interfaz: columna «Salud» (✓ / ⚠ / ✗), informe con cada problema y su minuto (botón «escuchar ese momento» en el
plato de preescucha), regla de lista inteligente «con problemas», aviso al cargar en un plato, el automix las salta,
opción de hacerlo junto al análisis normal (ya decodifica la canción). Cuidar falsos positivos: silencios de
intro/outro, grabaciones en vivo, lo-fi/vinilo a propósito, mono verdadero. Marcar como «está bien así».
Ampliación aprobada (24-11, «agrégalas todas»):
1. Duplicados: decir qué copia está mejor y usarla en las listas en lugar de la dañada.
2. Reemplazo: identificar la dañada (AcoustID) y buscar otra versión sana en la biblioteca; botón «Reemplazar»
   que cambia el archivo conservando cues, loops, valoración, etiquetas, historial y su lugar en las listas.
3. Arreglos al sonar sin tocar el archivo: canal invertido, DC, volumen muy distinto; silencios largos al
   inicio/final → marcar inicio y final reales para el automix.
4. Datos: sin artista / «Track 01» / sin género / sin portada / caracteres raros → botón a «Identificar».
5. Vídeos: fotogramas dañados, desfase imagen-sonido, resolución muy baja, 1080p pesado → preparar a 720p.
6. Evento: en la lista de comprobación, «Revisar la música de este evento» (dañadas, archivos que faltan,
   karaokes sin stems o letra, vídeos pesados).
7. «Para cambiar»: mover las dañadas a esa carpeta con un clic, sin borrarlas.
8. Exportar el informe (qué tiene cada una y en qué minuto).
Prioridad sugerida: revisión + 1, 3 y 6.

## Aprobado (24-11) para la próxima versión: ripear CD y mejorar Música libre
- Ripear CD: cdparanoia (corrige rayones, reintenta; instalable desde Componentes), datos del disco por MusicBrainz
  (disc ID calculado de la tabla de pistas), portada, FLAC o MP3/OGG con FFmpeg, carpeta Música/Artista/Álbum,
  verificación AccurateRip (sumas de comprobación), informe de pistas con errores → revisión de salud.
  Entra a la biblioteca y se analiza sola. Sin probar aquí: no hay lector de CD.
- Música libre (ya existe: MÁS → Música libre, descarga a Música/TornaDJ Música libre y se analiza): falta que esa
  carpeta aparezca sola en la biblioteca, lista inteligente/columna de licencia, «descargar a esta lista»,
  descargar varias a la vez por género/álbum, y exportar las atribuciones de lo que sonó (para emisiones).

## 5.0.0-beta1.1 y 1.2 (24-11): tildes
El usuario seguía viendo «m´as»: libX11 devuelve para la tecla muerta su signo suelto («´»), y el arreglo V1 solo
actuaba si no había texto. V2 (juce-deadkeys.inc, marca TORNADJ_DEADKEYS_V2): la tecla muerta se guarda y se traga
siempre; también acute (0xb4) y diaeresis (0xa8) normales se tratan como muertas. PatchJuce.cmake quita la V1.
Probado con el programa aparte (/tmp/dkt) simulando lo que da libX11; en Xvfb no se pudo cambiar el mapa de teclado.
1.2: V3 añade Latin-1 (ñ = 0xF1 con idioma sin UTF-8 salía como «�»). PROBADO DE VERDAD con teclas X reales:
Xvfb :77 + «fakein kc 50» (tras un evento XTEST el mapa de xmodmap sí se aplica) + xmodmap keycode 34 = dead_acute;
TORNADJ_KEYLOG=1 muestra á é ñ ü y «´ + espacio» = ´. Herramientas instaladas: x11-xserver-utils, xdotool, Xephyr.

## Pedidos 24-11 tarde (para la próxima entrega = beta 2)
1. Karaoke/letra: resaltado a destiempo (antes o después) y sigue avanzando en las pausas del cantante →
   sincronía por palabra con la energía de la voz separada (inicio Y final de cada línea/palabra), pausar el
   avance cuando la voz calla, compensar la latencia de salida de audio en el resaltado, ajuste fino manual ±.
2. Karaoke sin efecto en canciones ya procesadas (VÍDEO → KARAOKE y la voz sigue): sospecha = en automix los stems
   no se piden al cargar (mode>0 && (!am.on || ctx.karaoke)) y activar KARAOKE después no los pide para el plato
   que suena; además comprobar que con caché Demucs se carguen. Pedir stems al activar KARAOKE + aviso claro.
3. «Frenón de carro» una vez en 4 h de automix con 877 canciones. Única anomalía del registro: 24-11 12:31:58
   mezcla B→A a «La Que Sea - Miguel Aceves Mejía.mp3»; a los 2 s B se para en 191,5/197,6 sin «fin de la mezcla»,
   A nunca suena y se carga otra («Las Llaves De Mi Alma») sin «saltar» ni «la cola cambió» → investigar ese camino
   (¿carga fallida a media mezcla?, ¿el archivo está dañado?) y registrar por qué se aborta. Pedir rendimiento.log.
   En su captura los dos platos tienen el efecto «Eco» puesto (FX1) — confirmar que no esté encendido sin querer.
4. 13:28–14:34: 20 mezclas seguidas de 30,0 s exactos y luego vuelve a automática → la duración se puso en 30 s
   (clic en la barra salta al punto). setSliderSnapsToMousePosition(false), mostrar el valor al moverla y avisar.
5. Grabar CD de audio / CD MP3 y exportar a USB: hoy solo con clic derecho en listas de la biblioteca. Añadir al menú
   de la cola del automix, a la selección de canciones y a «Herramientas ▾»; nuevo «CD de MP3» (convierte a MP3).
6. Identificar → «error 503» = MusicBrainz ocupado/limitando (lo vimos nosotros también). Reintentos con espera
   (1 petición/s, 3 intentos con 2-4-8 s), User-Agent con contacto, mensaje claro y seguir con AcoustID.
7. «Parece querer pararse pero no se para»: micro-bloqueos → revisar con rendimiento.log; perfilar automix largo.
8. Manual: lista de TODAS las funciones con una breve explicación (tabla por áreas).
9. Su captura tras horas: CPU 9 %, RAM 470 MB → sin fuga de memoria.
rendimiento.log del usuario (24-11, 07:06-15:18, beta1 y beta1.2):
- CERO cortes de audio (xrun) en 8 h → el «frenón» NO fue falta de CPU; es lógica del automix (12:31:58-12:32:02,
  ver punto 3) seguida de un bloqueo de 609 ms a las 12:32:10.
- BLOQUEO 2200 ms a las 13:28:42 «cargar Amor del Bueno en B» → algo de la carga corre en el hilo de la interfaz
  (etiquetas/portada/letra/onda/guardar la biblioteca). Perfilar loader callback y sacarlo de ahí. Probable causa de
  «parece que se va a parar». Bloqueos de 640-916 ms a las 07:11-07:22 (beta1, con CPU 20-32 %: análisis/Demucs).
- Memoria estable 380-530 MB durante 3 h de automix (sin fuga); picos de 1,1 GB 11:53-12:17 (vídeos mp4) que se
  devuelven. CPU estable ~11 % en automix de audio.
- Efectos: el usuario creyó (y yo también, en su captura) que «Eco» estaba encendido; solo era el efecto elegido.
  Hacer más claro: botón «ON» apagado con texto «APAGADO»/gris y encendido iluminado con el color del plato.
- APROBADO 24-11: contador de la cola del automix siempre visible: «Quedan 312 canciones · 18 h 40 min · termina
  hacia las 09:15» (sin contar las ya sonadas; descontando el solape de las mezclas), «sonadas: 45», y lo mismo en
  el control desde el celular. Aviso (pantalla, escritorio y celular) cuando queden 5 canciones o 15 min (ajustable),
  recordando qué pasará al acabar («whenDone»).

== ETAPA 2 · 5.0 beta 2 (24-11-2026, dist20) ==
HECHO Y PROBADO (226 pruebas OK):
- Fiabilidad: guardado de la biblioteca en segundo plano (espera máx. 1 ms); am.held (pausa no relanza el automix,
  registra la fuente); mixLen sin salto al clic; mbGet con 1 req/1,1 s y reintentos 503/429 (2-4-8 s).
- Automix: contador «Quedan N · X h · termina hacia las HH:MM · sonaron N» (también en el celular), aviso 5 canc./15 min,
  exportar/grabar la cola (USB, CD audio, CD MP3 192k, datos), saltar dañadas.
- FX: botón APAGADO / ● ACTIVO.
- Karaoke: charsForFraction (sílabas), audioLatency en VideoMixer, Alt+←/→ (nudgeLyrics → .lrc o general),
  caché de stems por ruta (migra la antigua), wantHqStems con KARAOKE.
- Salud (library/Health, ui/HealthWindow): análisis completo + 8 extras; ítem del checklist «La música del evento»;
  duplicados prefieren la sana (score −1e6 dañada, −150000 revisar) y muestran SANA/REVISAR/DAÑADA.
- CD (library/CdRip, ui/RipWindow): cdparanoia -Q/-e/-w, discid MB = libdiscid (verificado), FreeDB, AccurateRip v1/v2 =
  accuraterip-checksum de Leo Bogert (verificado), base .bin, informe, carátula, repetir sustituye si la lectura es limpia.
  Pruebas: TORNADJ_CDPARANOIA (falso), TORNADJ_ACCURATERIP_FILE, demo TORNADJ_DEMO_WINDOW=rip|riprun.
- Música libre: LibEntry.license (de «.licencia.txt», "lic"), columna 16 (aparece sola), regla de lista «license»,
  créditos (Exportar ▾ y botón), descargar a una lista / nueva lista, descargar todas, carpeta añadida sola (addFolderQuietly).
- Tema: colours:: mutables + applyPalette; ui/Theme (remap de jcclr_/accent conservando alfa, refreshColours de la LnF);
  ajuste "theme" 0/1/2 (auto: gsettings color-scheme / GTK_THEME / 7-19 h), VISTA ▾ › Tema, página en Ajustes,
  perfiles lo aplican. TORNADJ_THEME=claro para pruebas, TORNADJ_DEMO_THEMESWITCH=ms.
- Rendimiento: TrackData::makeCompact (16 bits + ganancia por pista + dither TPDF), Source lee int16; arreglos de salud
  y soundBounds se hacen en el TrackLoader antes de compactar. Medido: 2×10 min 871 → 666 MB. Ajuste "audio16".
- Vídeo: OpenGL en VideoScreen (salida al proyector; si 4 s sin fotogramas → vuelve a CPU), ajuste "vGl";
  VA-API decode opcional ("vHwDec", apagado de serie por las franjas de 4.7) con vuelta a CPU por clip (hwFailed).
  TORNADJ_GL=0/1, TORNADJ_FORCE_HWDEC=1 + TORNADJ_HWDEC_LOG=1 (probado: vuelve a la CPU).
- Manual: cap. 32 «Novedades de la beta 2», cap. 42 «Todas las funciones» (tablas por área), atajos, problemas, etc.
NO PROBADO AQUÍ: CD real (sin lector), AccurateRip en línea con un disco de verdad, VA-API real (sin /dev/dri),
OpenGL con GPU real (solo Mesa software en Xvfb: 36 fotogramas en 3 s), tema automático con GNOME real.
PENDIENTE ETAPA 3: interfaz en inglés/portugués, Flatpak, Windows, Mac, manual final.

== ETAPA 3 · VERSIÓN FINAL (pedida el 29-11-2026: «todo de una vez», Mac en pausa, Windows sí) ==
Orden: (1) 13 arreglos · (2) inventario + prueba de cobertura del manual · (3) funciones que faltan (4 platos
visibles, pads, sampler vídeo/imagen+editor+grabador, cámaras, slideshow, pantallas karaoke, Shoutcast, historial
año/mes, sidelist, color FX, efectos al ritmo, auto-track CD, escuchar salud por auriculares, catálogo de voces)
· (4) instalador Windows (él lo prueba) · (5) manual completo, PDF con índice/marcadores · (6) revisión, soak, paquetes.
Hallazgos del usuario (25-11): cierre = AiWindow::checkOllama r.json()["models"].getArray() colgante (sig 11);
pausa MPRIS 19:03:06 anulada por am.held=false en el tick (active>=0 antes de que el motor procese la pausa);
Limoncito ×8 (cola en bucle con solo dañadas); contador cuenta dañadas; «daÃ±ada»; bloqueos 0,6–1 s por
refreshFromLibrary (stat de todo) en acciones del informe de salud; Ollama 404 = sin modelo, pull falló por IPv6.
[29-11] HECHOS los 13 arreglos (234 pruebas OK): IA (ollamaModelNames), códigos de salida JUCE (Components/Export:
getExitCode antes de waitForProcessToFinish), descarga Ollama verificada con /api/tags + ollamaPullError (IPv6…),
holdAutomix (heldMask/heldStopped, reenvía pausa a 3 s; demo TORNADJ_DEMO_SYSPAUSE + AudioEngine::testStallUntil),
MPRIS Pause ignorado con automix (ajuste amObeySysPause), no repetir la misma canción (addSimilar/isDamaged),
contador sin dañadas, lookupFast (refreshFromLibrary), salud con ionice idle + nice 15 + pausas si suena música,
AUDIO RETRASADO en rendimiento.log (lateCallbacks), «Ver en la biblioteca»/«informe de salud» en la cola,
escuchar salud por auriculares (healthListen, 12 s, pfl, volumen 0), eventos guardados + plantillas propias
(datos/eventos, datos/plantillas-de-evento), 11 voces (8 Piper + 3 Kokoro ef_dora/em_alex/em_santa, modelo
kokoro-v1.0.onnx), tema claro rediseñado (contraste medido) + applyColourToAllText + colours::generation,
textos UTF-8 (tools/revisar-textos-utf8.py).

## Etapa 3 — avance (29-11, tarde)
- HECHO: 4 platos a la vista (DeckView::resizedCompact, MixerView 4 canales C A | B D, también en vistas personalizadas; perillas sin rótulo si falta alto).
- HECHO: modos de pads (hot cues / redoble-roll con slip / slicer 8 tiempos con slip / bucles fijos / sampler). CmdType::Pad/PadUp, DeckParams::padMode, MIDI Hot1-4 siguen el modo. Pruebas (también con key lock).
- HECHO: historial por año ▸ mes ▸ sesión; bandeja (sidelist) = lista fija «Bandeja» en Favoritas.
- HECHO: Shoutcast (1 y 2 vía fuente legada puerto+1), emisor reescrito portátil (ChildProcess + sockets locales, sin posix_spawn). Pruebas con servidores simulados.
- HECHO: video/VideoSources: sampler de vídeo (8 huecos, archivo/GIF/imagen, inicio/duración/repetir/recuadro/al ritmo, grabar de la salida → MP4 en datos/sampler-de-video), cámaras (v4l2 / dshow), diapositivas, pantalla de karaoke entre canciones (KaraokeWindow → breakScreen).
- HECHO: mezcla larga → CD de audio con pistas automáticas (.cue del REC o cortes en momentos tranquilos), exporter::burnMixCd.
- Efectos de audio al ritmo: ya existían (FxContext beatSeconds). Efectos de color de vídeo: ya existían (B/N, negativo, estrobo al ritmo, espejo, píxel, caleidoscopio).
- PENDIENTE: Windows (#79), manual (#80) + prueba de cobertura (#77), revisión final (#81).

## Versión 5.0.0 (final) — cómo se hace cada entrega
- Linux: `PKG_CONFIG_PATH=/opt/sdk/lib/pkgconfig packaging/linux/build-packages.sh <build> <salida>`.
- Windows (desde Linux): clang-cl 20 + lld-link 20 + SDK de Windows bajado con `xwin --accept-license --sdk-version 10.0.22621 splat`
  (el usuario aceptó la licencia de Microsoft). Cadena de herramientas: ver `packaging/windows/clangcl.cmake` (copia en win-deps).
  SQLite compilado con clang-cl /MT. CMake: `-DCMAKE_TOOLCHAIN_FILE=… -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded -DSQLite3_…`.
  JUCE 9 ya no admite MinGW. libwebp de JUCE necesita -mavx2/-msse4.1 en sus archivos *_avx2/*_sse41 (CMakeLists, bloque WIN32);
  HarfBuzz necesita packaging/windows/clang-nan.h (NAN constexpr con clang-cl).
  Instalador: `FFMPEG_WIN=<ffmpeg compartido de BtbN> packaging/windows/build-windows.sh <build-win> <salida> <versión> <pdf>` (NSIS).
  Wine no funciona en este entorno: el .exe se compila y se enlaza, pero NO se ha podido ejecutar aquí.
- Manual: `tools/indice-alfabetico.py` (índice alfabético, capítulo 50) → `tools/cobertura-manual.py` (debe decir «faltan: 0»;
  excepciones justificadas en tools/cobertura-excepciones.txt) → `tools/manual-pdf.py <pdf> <versión>` (marcadores, enlaces, texto buscable).
- Código propio dependiente del sistema: engine/Platform.h/.cpp. Emisión (radio y vídeo) por sockets locales (portátil).

## 5.0.1 (30-11)
- ✕ en las búsquedas (SearchBox en Ui.h: biblioteca, radios, música libre, controladoras, ajustes, Ctrl+K; y páginas del celular).
- Minimizar/maximizar/cerrar en ventanas con barra (withAllButtons para DialogWindow; sampler de vídeo; plugins con marco centrado).
  NO al mini reproductor ni a los AlertWindow (decisión del usuario).
- Solo tema oscuro (Main.cpp fuerza applyPalette(false); quitada la página de tema y el menú). Arranca a pantalla completa (Main.cpp, setTrueFullScreen).
- Saludo/jingle/micrófono: el «ducking» va DESPUÉS del limitador; control 0…−30 dB (AnnouncerPanel::duckGainFor); voces normalizadas a −1 dB.
- Voces: instalar → descargar → probar encadenado (AiWindow::pendingTry).
- Avisos de arranque en cola (showWhenNoModal en Ui.h).

## 5.0.2 (30-11) — Windows
- Internet no funcionaba en Windows: net/Http buscaba curl solo en /usr/bin. Ahora platform::findProgram (System32\curl.exe).
- tools/revisar-windows.py: rutas de Linux sin #if (permitidas en tools/revisar-windows-permitidas.txt). Debe dar 0.
- Bloqueos en Windows (log del usuario: ~1 s, i5-3330/HD 2500, Windows 11): sin causa confirmada. Se añadió: pila del hilo de la
  interfaz en cada bloqueo (Watchdog + platform::sampleThreadStack → «TornaDJ.exe+0x…», traducir con TornaDJ.map del zip de símbolos),
  fps de la interfaz por minuto, tarjeta gráfica, y selector Direct2D/software (automático: software si solo está el Basic Render Driver).
- OJO en Windows: ChildProcess::readProcessOutput BLOQUEA hasta llenar el búfer o que termine el proceso (en Linux devuelve lo que haya).

## 5.0.3 (30-11) — Windows, a partir del rendimiento.log con pilas
- Bloqueos: TODAS las pilas = ComponentsPage::update → components::demucsVersion → pip show (ChildProcess en el hilo de la UI).
  Ahora versiones en caché + refreshVersionsAsync. Organize usa ffmpeg::available()/findDemucs() (solo archivos).
  REGLA: nunca ChildProcess en el hilo de la interfaz (en Windows cada arranque de proceso ~1 s).
- Python portátil en Windows: aitools::sharedPython = python/python.exe (estaba python/Scripts/python.exe → «¿hay Internet?»).
  voice::pythonProgram en Windows = venv/Scripts/python.exe. Installer::failure con el motivo real.
- Pantalla completa en Windows: setTrueFullScreen ya no usa setFullScreen (SW_SHOWMAXIMIZED se limita al área de trabajo);
  pone la ventana sin bordes en display->totalArea y marca la propiedad «tornaFull» (isTrueFullScreen). Linux sin cambios.
- Traducir pilas: tools/simbolizar-windows.py TornaDJ.map rendimiento.log (el .map va en el zip de símbolos de Windows).
- 5.0.4: pip con --prefer-binary (av 14.3/14.4 sin rueda para Windows → compilaba y fallaba sin MSVC).
- 5.0.5: Windows: ventanas propias encima de la principal (keepToolWindowsAbove), openExternal, CD con JUCE+IMAPI2 (WinCd), fpcalc en el instalador, torch<2.9, entorno Python UTF-8, bloqueos (setplan, filtro, sesión, peticiones), karaoke desde clic derecho, Música libre con resumen claro.
- 5.0.6: ToolDialog (botones antes de mostrar; modal si hay otro modal), editor de letras (LyricsEditor), marcas tras IA, Demucs por tandas de 4 trozos, ajustes guardados en 2º plano (Windows), carátula asíncrona.
- 5.0.7 (pendiente de entregar): saludo por voz en 2º plano (AnnouncerPanel; congelaba 6-14 s en Windows); aviso «Falta la voz» en Windows abre la ventana de IA. Pendiente: Expulsar también cierra la bandeja (RipWindow).
- 5.0.7 (pendiente): al cargar MP3 ya no se lanza ffprobe (la frecuencia la da JUCE; ffmpeg::decode knownRate). Prueba nueva «Cargar MP3 sin ffprobe». Idea siguiente: decodificar con las DLL de FFmpeg dentro del proceso o empezar a sonar mientras decodifica.
- 5.0.7: FFmpegLib (decodificar con las DLL de FFmpeg, carga dinámica, misma versión mayor que las cabeceras; si falla → ffmpeg.exe). CMake -DTORNADJ_FFMPEG_INCLUDE=…/win64-gpl-shared/include y FFMPEG_WIN=/home/claude/win-deps/ffdev/ffmpeg-master-latest-win64-gpl-shared (mismas DLL que las cabeceras). Linux: sin las .so junto al ejecutable sigue con ffmpeg. Prueba: TORNADJ_FFMPEG_LIBDIR=…/linux64-gpl-shared/lib TornaDJTests. Saludo por voz en 2º plano. Expulsar/Cerrar bandeja.
- 5.0.8: applyRenderer no toca ventanas temporales (menús, globos) y se aplica al aparecer una ventana (antes cada 120 fotogramas: los menús «saltaban» con software).


## 5.0.9 (01-12)
- Asistente nuevo (ui/Organize.cpp, WizardContent): páginas dinámicas según modo (Esencial / Profesional / Personalizado con casillas
  «setupAreas»). Se abre solo si «wizardVersion» < 2 (instalación nueva y una vez al actualizar). Cola de instalación
  runInstallQueue (sigue aunque se cierre). Pruebas visuales: TORNADJ_DEMO_MODE=0|1|2 y TORNADJ_DEMO_PAGE=n.
- Vista esencial: ctx.essentialView / ajuste «uiEssential» (sin pestaña VÍDEO, sin STEMS en los platos, sin EN VIVO).
- Carpeta de grabaciones configurable: recordingsFolder() en Ui.h, ajuste «recFolder».
- rendimiento.log: «Carga de …» con tiempos por etapa y método (analyzer::lastDecodeMethod, TrackData::loadTiming).
- Tamaño del texto de la biblioteca: LibraryView::changeTextSize, ajuste «libTextScale», Ctrl+rueda (ZoomTable), Ctrl +/-/0.

## 5.0.10 (01-12)
- Reproducir desde la unidad de CD: library/CdSource (cdsource::Player). Entrada «CD EN LA UNIDAD» del árbol; pistas de audio
  leídas a TornaDJ-CD/<id>/NN.wav al cargarlas (y la siguiente por adelantado); discos de datos como raíz transitoria.
- Linux: lectura directa con CDROMREADAUDIO (linuxReadTrack); cdparanoia solo si la unidad no lo permite.
- Al meter un disco: MainComponent::askCdAction (Copiar a mi biblioteca / Solo reproducir / Ahora no); ajuste «cdAction»
  (0 preguntar, 1 reproducir, 2 copiar), también en clic derecho del disco › Al meter un CD. Copia de datos: LibraryView::copyDataCd.
- Sin probar con una unidad real (ni en Linux ni en Windows).

## 5.0.11 (02-12)
- engine/Restore.{h,cpp}: taller de restauración (DSP + simulador de defectos + testMusic). Pruebas: tests/RestoreTests.inc
  (`TornaDJTests --restaurar` corre solo esas). Los umbrales de las pruebas son los medidos con el simulador (honestos).
- engine/ToneEq.{h,cpp}: bandas por octava, corrección, GraphicEq (en Deck, matchBandDb[10]), pico real y limitador.
- library/EqCurves (curvas por género, «curvas-eq.json»), library/Processed (guardar procesadas con FFmpeg o JUCE).
- ui/ABPlayer (A/B/C + ABX, usa AudioEngine::Audition), ui/SoundLabWindow, ui/RestoreWindow (grabar con setInputTap,
  vista con espectrograma, ajustes simple/experto, partir, identificar, guardar, mis ajustes, cola nocturna).
- Salud: FakeLossless, Mojibake (+ Herramientas › Reparar letras dañadas), Changed (huella FNV del archivo, «ck»).
- Modo bar: bloqueo con clave (lockPin/lockRecovery/locked), explícitas por horario y lista de respaldo (AutomixSettings).
- Pruebas visuales: TORNADJ_DEMO_WINDOW=restaurar|sonido (con --demo carpeta), TORNADJ_DEMO_FILE, TORNADJ_DEMO_RESTORE=carpeta.
- Manual: capítulos 40 (restaurar) y 41 (sonido parejo); los siguientes se renumeraron +2.

## 5.0.12 (02-12)
- library/Repair.{h,cpp}: «Intentar reparar» desde Salud (plan por problema, apply con el taller sin igualar volumen
  ni limitador, commit: «nombre (reparada).ext» al lado + original apartado en dataDirectory()/«originales antes de
  reparar» + reparadas.json para «Volver al original»). UI en HealthWindow (RepairContent, repairAll con simulacro,
  undoRepair, botón «Restaurar a fondo…» → ctx.openRestore). Pruebas al final de tests/RestoreTests.inc.
- Ui.h: maximiseWhenShown(DocumentWindow&) — todas las ventanas reales se abren maximizadas la primera vez que se
  muestran (no las que no se agrandan ni las de tamaño máximo pequeño; no la salida de vídeo ni los editores de plugins).
  Probado con openbox en xvfb (/tmp/maxtest.sh): Sonido parejo, Salud y Restaurar quedan 1600x981.

## 5.0.13 (02-12)
- Ventanas hijas a pantalla completa de verdad (Fullscreen.cpp: childFullScreen, maximiseWhenShown) con título
  propio (TornaLookAndFeel: drawDocumentWindowTitleBar / botones). revealInFileManager (D-Bus FileManager1 en Linux,
  AllowSetForegroundWindow en Windows). Perfiles: activeProfileName / applyFactoryProfile / deleteProfile
  (Organize.cpp; keepOutOfProfile ahora excluye lock*, midi*, winRenderer*, *folder*, *path*, *pin*).
  statsMode (0 problema · 1 siempre · 2 nunca) + disco < 2 GB. dataDirectory() se crea una vez. Watchdog
  gpuStallsSeen → winRendererAutoSoftware. Acerca de reescrito.
- docs/REVISION.md: lista de revisión + TORNADJ_SMOKE (revisión automática de ventanas; en runDemo).

## PENDIENTE para el domingo 06-12 (aprobado por el usuario el 02-12, hacer TODO junto y explicado)
1. Ecualizador del master: 10 barras verticales con valor en dB, preajustes (plano, más graves, voz, fiesta…),
   botón «volver a plano»; se puede apagar; explicado en el manual con captura.
2. Ventana Sonido parejo más clara: la corrección real como 10 barras con números («+0,5 dB a 250 Hz») en vez de
   tres líneas; explicar qué es la curva objetivo y qué se aplica de verdad; cómo apagarlo (casilla y Ajustes).
3. Asistente de configuración inicial: un paso que pregunte al usuario si quiere el sonido parejo encendido o
   apagado (y el volumen automático), explicando en palabras simples qué hace. Que decida él.
4. Manual: sección clara «Cómo apagar el sonido parejo» y «Qué cambia TornaDJ en el sonido de fábrica»
   (volumen automático, sonido parejo 60 %/±4 dB/1 dB, limitador, canal invertido/continua al sonar).
5. Pendientes de prueba de la 5.0.13: botón tamaño normal / pantalla completa de las ventanas; «Mostrar en la
   carpeta» con gestor real; «Estándar (de fábrica)» de punta a punta; todo en Windows.
6. Bloqueo de 8 s en Linux (5.0.12, 02-12 05:59) sin pila: considerar guardar pila también en Linux.
Regla: nada se quita ni cambia de comportamiento sin preguntar; cada entrega con Nuevo · Cambió · Se quitó;
correr docs/REVISION.md (TORNADJ_SMOKE) antes de entregar.
7. (02-12, tras comparar con la competencia; meta: que el usuario no necesite nada más, proyecto gratis)
   a. Verificar karaoke CDG y MP3+G (formato de rockolas); si no, añadirlo.
   b. Verificar que las peticiones del público sean por QR desde el celular, tan fácil como las rockolas.
   c. Lista de controladoras «funciona garantizado» (5-8 populares en la región), con mapeos probados.
   d. Stems en PC viejo: separar antes del evento en la cola nocturna si en vivo no da, y decirlo claro.

## 5.0.14 en curso (07-12) — trabajo hecho (ver PENDIENTE arriba)
- Ventanas: setupToolWindow (Fullscreen.cpp) = barra propia, abren en tamaño normal recordado (winGeom.*),
  botón propio «pantalla completa» en lugar del maximizar de JUCE (en Linux JUCE no sabe el estado), red de
  seguridad setupOpenToolWindows (cada 6 cuadros). Diálogos con useNativeTitleBar=false.
- Barra superior: info de audio usa el sitio del consumo oculto; opción audioInfo. Ajustes con ScrollWrap.
- runCommand ya no carga canciones; «Sonido de otra aplicación» con orden propia (appAudioMenu/showAppAudioMenu).
- CD Windows: reintenta el índice (4×1,5 s) y vuelve a probar si falló. Radios ★: sin doble conmutación + aviso.
- Revisión automática: accesos directos de Ajustes, tamaño normal, barra propia, pantalla completa ida y vuelta.
  TORNADJ_SMOKE_ONLY=nombre para probar una sola ventana.

## 5.0.14 (entregada 2026-12-07)
Hecho: ventanas a tamaño normal + botón propio de pantalla completa + recuerdan tamaño; info de audio arriba con interruptor;
ScrollWrap en páginas de Ajustes; «Sonido de otra aplicación» desde Ajustes; CD Windows reintenta; radios favoritas (debounce);
exportar lista .txt/.csv/.m3u; VISTAS (recientes, más sonadas, compatibles, por género); página «Lo que TornaDJ hace solo»;
paso del asistente «¿Cómo quieres que suene tu música?» (+ pregunta única a usuarios existentes, clave levelAsked);
modelo de perfiles (Organize.cpp: profileFingerprint/checkProfileChanges; claves profileStdDirty/profileNoOffer/profileAutoSave/profileModel);
ecualizador del master (MasterEq.cpp, motor: GlobalParams::masterEqDb/masterEqOn, antes del limitador, con recorte −½ de lo subido);
Sonido parejo con 10 barras y pasos; Restaurar con pasos y «De mi biblioteca…» (SongPicker.cpp); convertidor (Converter.cpp);
solo la biblioteca (Ctrl+Mayús+B) y bordes arrastrables (sideW, wavesH); copias de seguridad en AJUSTES; manual al día.
PENDIENTE (punto 23 y otros grandes): estudio de jingles, mezcla de vídeo en PC viejos/Windows 7, remoto sin Internet (hotspot+QR),
vista de tablet, lista «funciona garantizado» de controladoras, CDG/MP3+G, stems previos en PC viejos, mapa de menús para aprobar,
scroll en otras ventanas además de Ajustes, congelón de 8 s en Linux (sin pila).

## 5.0.15 (2026-12-07)
Caída SIGSEGV en VideoScreen::paint: carrera en RenderingHelpers::GlyphCache de JUCE (devuelve referencia y otro hilo
la desaloja). Arreglo: cmake/PatchJuce.cmake tornadj_patch_juce_glyphs (mutex + copia, marca TORNADJ_GLYPHLOCK) —
se aplica a JUCE_DIR en cada configure; prueba en EngineTests («Texto dibujado a la vez en dos hilos»; sin parche falla 2/3).
Caché del logo de la marca con candado (Mixer::logoCacheLock). StemWorker: cola con prioridad (urgent = karaoke),
caché de IA cargada aparte al instante (loadCachedAsync), preempción, vigilante que mata Demucs si ya no hace falta,
queuePosition para avisos honestos, nunca dos Demucs (deckDemucsBusy/batchDemucsRunning; demucsToCache cede el paso),
Demucs con chrt --idle + nice 19 + mitad de hilos. ctx.setKaraoke (VideoPanel::setKaraokeOn) único camino;
la voz se calla en MainComponent cada fotograma. Automix: saltar dañadas con isDamaged (lookup() fallaba si cambió mtime).
Pruebas en vivo: TORNADJ_TEST_KARAOKE=archivo y TORNADJ_TEST_STEMQUEUE=archivo (con /tmp/fakebin/demucs falso).
CD+G: video/Cdg.cpp (Clip::setCdg). Ruedita: wheelMovesControls (ajuste wheelControls). Resumen biblioteca al abrir.
Registro: CIERRE INESPERADO (marca registro-abierto) y «Stems de …».
PENDIENTE: estudio de jingles, vídeo en PC viejos/Windows 7, vista tablet, lista de controladoras probadas,
scroll en otras ventanas, mapa de menús, congelón 8 s Linux.

## 5.0.16 (2026-12-07)

- **Estudio de jingles** (`src/ui/JingleStudio.cpp`): voz del micrófono (`AudioEngine::setInputTap` tras `ctx.enableInputs(2)`),
  de texto (`AnnouncerPanel::speak`) o de un archivo; música de fondo de la biblioteca con «ducking», efectos (radio, eco,
  estadio con `juce::Reverb`, locutor) y normalización. Guarda WAV en `datos/jingles` y lo añade con `AnnouncerPanel::addJingle`.
  Prueba sin ventana: `TORNADJ_TEST_JINGLE="voz.wav|musica.wav|salida.wav|efecto"` + `TORNADJ_DEMO_WINDOW=jingles`
  (escribe `salida.wav.txt` con duración, pico y niveles; se comprobó que la música baja 14 dB bajo la voz).
- **Fondo de la letra del karaoke**: `Mixer::karaokeBg` (0 vídeo, 1 color) y `karaokeBgColour` (ajustes `karaokeBg`,
  `karaokeBgColour`, guardado como int con signo). Con color, la letra va centrada y sin franja. Los CD+G no se tocan.
- **Vista para tableta** del control remoto (`party/RemotePage.cpp`, `@media (min-width:760px)`) y lista `proximas`
  en `/api/dj/estado`. La página se probó con Chromium sin cabeza a 1180×820 y 400×900 con datos simulados.
- **Modo de vídeo para PC con poca potencia**: `video::lowPower()` (ajuste `vLowPower`): 15 fps y decodificación a 640×360
  siempre. `Mixer::avgComposeMs` (media de 150 imágenes) dispara una sugerencia, una vez por sesión.
- **Congelón de 8 s en Linux**: el parche `TORNADJ_PIPECLOEXEC` (pipe2 + O_CLOEXEC en `ChildProcess`). Hay una prueba
  que lo reproduce: sin el parche falla (espera 1,5 s, lo que dura el programa largo), con él pasa (~30 ms).
- Red local: `RequestServer::localAddresses()` ordena las direcciones (zona Wi-Fi de Windows 192.168.137.x y de
  NetworkManager 10.42.0.x primero; libvirt 192.168.122.x y Docker 172.17-18.x al final) y las ventanas muestran otra «si no abre».
- `addScrollIfTooBig`: las ventanas redimensionables siempre llevan `ScrollHost`; cada ventana debe tener límites
  mínimos que de verdad quepan (si no, los controles se pisan en vez de aparecer la barra).
- Windows 7/8: imposible con JUCE 9 (exige Windows 10 1607) y FFmpeg actual. Documentado en el manual (cap. 36).
- Mapa de menús propuesto (pendiente de aprobación del usuario, **no aplicado**): `mapa-de-menus-propuesto-5.0.16.txt` en la entrega.

## 5.0.17 (2026-12-07)

- Menús de arriba aprobados por el usuario: `buildMusicMenu`, `buildPartyMenu`, `buildEquipMenu`, `buildHelpMenu` en
  `MainComponent.cpp`; `buildMoreMenu` es el «MENÚ ▾» con los cuatro como submenús (ventanas estrechas: cuando quedan
  menos de 1200 px para los botones de la barra). La paleta Ctrl+K usa las categorías Música, Fiesta, Equipo y Ayuda.
- Quitados los repetidos: ecualizador del master de AJUSTES, CD/restaurar/sonido parejo de Herramientas de la biblioteca,
  manual y atajos de AJUSTES. «Emitir en directo» añadido a FIESTA. Aviso único `menus5016Seen` para quien ya usaba TornaDJ.

## 5.0.18 (2026-12-07)

- **Cierre al abrir las radios** (volcado del usuario, SIGSEGV en `juce::var::operator[]` ← `radio::Station::fromVar` ←
  `RadioWindow::loadFavourites`): `if (auto* arr = juce::JSON::parse (f).getArray())` deja `arr` apuntando dentro de un
  `var` temporal ya destruido. Mismo error en `LightsWindow::loadFixtures` y `LearnedStyle::load`. Regla: guardar SIEMPRE
  el resultado de `JSON::parse` en una variable antes de pedirle `getArray()` / `getDynamicObject()`.
- **Compilación con sanitizadores** en `/home/claude/build-asan` (RelWithDebInfo, `-fsanitize=address,undefined`;
  compilar con `CPATH=/opt/sdk/include LIBRARY_PATH=/opt/sdk/lib ninja -j1` — con -j2 el equipo de 7 GB se queda sin memoria). Se pasan las pruebas, la revisión de ventanas (con radios.json, luces.json y estilo.json
  sembrados en el HOME de prueba) y las pruebas en vivo. Repetir antes de entregas grandes.
- `ABPlayer::measureLufs` (estático) + parámetro `knownLufs` en `setAudio`: medir en segundo plano. Sonido parejo,
  Restaurar y Salud ya lo hacen (antes congelaban la ventana ~1 s).
- Editar grabaciones: `mixedit::renderSection` (el resultado en memoria, mismos fundidos que `render`),
  `readOriginal`, `mapTimeNear`; la ventana usa un `ABPlayer` (A original / B como quedará). Prueba: memoria == exportado.
- Escuela: `Lesson { id, level, title, intro, explain, steps }`; progreso por id («graves.0»); lo viejo («3.0») se migra
  con `oldIdFor`. Pasos sin `done` = «✔ Ya lo hice». El capítulo «Curso de DJ» del manual se genera de estas mismas
  cadenas (ver el script en el historial; si cambias una lección, actualiza el capítulo).
- Árbol de la biblioteca: `LibraryView::noteOpenness` / `restoreOpenness`, ajuste `treeOpenness` (fuera de los perfiles).
- Registro: «AUDIO RETRASADO» agrupado cada 10 s, con otras aplicaciones con sonido (pactl) y lo que TornaDJ hacía.
- `tools/renumerar-capitulos.py [versión]`: numera los capítulos, el índice de la izquierda y los «capítulo N».
  Orden: renumerar → indice-alfabetico → cobertura-manual.
- Prueba «Coste del audio por bloque» (EngineTests): dos platos, KEY, tono cambiado; el motor gasta ~0,4 ms de cada bloque de
  10,7 ms. Los «AUDIO RETRASADO» de ~62 ms entre llamadas no vienen del cálculo del audio sino del sistema de sonido.
- Vigilante: ahora mira cada 50 ms y anota «TIRÓN de la interfaz» (250-500 ms) con su pila, además de «BLOQUEO» (>500 ms).
- clang-tidy (`/tmp/tidy.sh`, base en /home/claude/build-tidy con BinaryData.h copiado): solo falsas alarmas.

## 5.0.19 (2026-12-07)
- Windows, CD de audio: `WinCd.cpp` ya no usa `juce::AudioCDReader` (su `findCDDevices` exige SCSI pass-through e
  `IOCTL_SCSI_GET_ADDRESS`, que muchas unidades USB/SATA no dan → «ninguna unidad», también como administrador).
  Ahora: `IOCTL_CDROM_READ_TOC` (direcciones MSF → LBA −150) e `IOCTL_CDROM_RAW_READ` (CDDA, DiskOffset = LBA×2048,
  20 sectores por lectura, 3 reintentos y luego sector a sector). `pickDrive` elige la unidad con CD si no se indica.
  Sin probar en Windows real (no se puede aquí): pendiente de la prueba del usuario.

## 5.0.20 (2026-12-07)
- `restore::findClicks` (Restore.cpp/h): detección separada del relleno. Calcula el error AR y el nivel por muestra,
  luego el **suelo de la música**: lista de picos de |e|/nivel, cuenta por escalones de 0,25 desde k=11; el primer
  escalón con ≥15/min nuevos y > 2,5× la media de los 3 anteriores es la música → k_efectivo = max(k_sensibilidad,
  suelo + 0,5). Nivel mínimo 5e-5 (−86 dB) para no ver «clics» en el silencio digital. Canción real del usuario
  (Nana Mouskouri, de CD): 6 marcados (antes 681 con sensibilidad 65); 170/200 clics sintéticos encontrados.
- Health: el detector rápido de chasquidos solo filtra; si da ≥20/min se confirma con `findClicks(…, 40)`.
- `./TornaDJTests --clics archivo` y `--salud archivo…` para medir con archivos reales.
- Restaurar: preset «CD con rayones», cuenta de clics al abrir, comprobación antes/después en el informe,
  `cleanTitle` (sin «01 - » repetidos), `LibraryView::addFolderQuietly` describe las canciones nuevas y refresca.
- AlertWindow::addCustomComponent escribe el nombre del componente encima: a los ToggleButton se les borra el nombre.

## 5.0.21 (2026-12-09)
- Compilación automática en GitHub (.github/workflows/build.yml): Ubuntu, Fedora (rpmbuild con la receta, %check con
  _GLIBCXX_ASSERTIONS) y Windows (Visual Studio del equipo, -T ClangCL, SQLite de vcpkg). Mac solo a mano (en pausa).
  Con JUCE descargado por FetchContent, las opciones de libwebp/Harfbuzz usan TORNADJ_JUCE_SRC (antes ${JUCE_DIR} vacío).
- LibraryMaint::syncFolders: el prefijo de la carpeta vigilada usaba «/» → en Windows nunca había desaparecidas ni movidas.
  Ahora File::getSeparatorString() (y sin distinguir mayúsculas en Windows).
- identify::guessFromFileName: quitaba carpeta y extensión con juce::File("/" + nombre) → en Windows dejaba «/03 - …».
- repair::undo: si moveToTrash falla (sin papelera), se borra la reparada.
- Pruebas solo de Linux (cdparanoia falso, nombres Latin-1, Demucs falso) con #if ! JUCE_WINDOWS.
- Control remoto, cola del automix: cada elemento de colaLista lleva «i» (índice en AutomixQueue::items) y «k»
  (hex de hashCode64 de la ruta). La orden «cola» = «acción:i:k[:i destino:k destino | fin:]» con acción sonar,
  siguiente, mover (delante del destino) o quitar → MainComponent::remoteQueueCommand; remoteQueueRow busca la
  canción por su huella si la cola cambió (la pendiente más cercana a i). «sonar» reutiliza amPanel->onPlayNow
  (lo mismo que el doble clic). La página: tocar una canción abre 5 botones; el asa ☰ arrastra con pointer
  events (no se redibuja mientras se arrastra; autodesplazamiento cerca de los bordes).
  Prueba de punta a punta: TORNADJ_DEMO_WINDOW=remote con --demo <carpeta> --screenshot abre el servidor
  (8765) a los 3 s; ajustes con remotePin fijo; Playwright con viewport de celular.

## 5.0.22 (2026-12-09)
- Quitar / eliminar canciones y carpetas (LibraryView::removeSongs, removeFolderFrom, deleteKeyPressed, trashInBackground).
  Supr = quitar de la biblioteca (en una lista no inteligente: de la lista); Mayús+Supr = a la papelera (siempre pregunta).
  No se deja si algo está cargado en un plato (loadedInDeck). Antes: makeBackup. Después: onRemoved → cola del automix.
- Library: «ignoradas» (ignoradas.json, también en las copias de seguridad): forget (archivos y carpetas, guarda
  entryToVar de cada canción), unignore (las devuelve con sus datos), unignoreUnder (lo llama addFavourite = «+ Añadir
  carpeta» o soltar), forgetDeleted (eliminadas: se olvidan sin apartar). store(), syncFolders y scanFolder saltan las
  ignoradas; el árbol oculta las carpetas ignoradas. entryToVar/entryFromVar: la misma serialización que biblioteca.json.
- library/Trash: companions (portada .jpg/.png, .lrc, .cue, .licencia.txt; no si otra canción con el mismo nombre se
  queda), moveToTrash (Linux: gio trash y si no la papelera freedesktop de XDG_DATA_HOME con .trashinfo; Windows:
  File::moveToTrash), hasTrash (Windows: no en USB/red), isProtectedFolder (home, Música, Escritorio…, raíz),
  isInTrash (lo que está en una papelera no entra en la biblioteca aunque se vigile la carpeta personal).
  Prueba: TORNADJ_TRASH_SIN_GIO=1 fuerza la papelera propia.
- Ajustes: sección 8 «Biblioteca» › «Quitadas de la biblioteca» (IgnoredPage); showSettingsAt (ctx, parent, 8, 0)
  desde Herramientas ▾. ctx.libraryChanged refresca vista y árbol y busca canciones nuevas.
