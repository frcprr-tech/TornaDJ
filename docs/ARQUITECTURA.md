# Arquitectura de TornaDJ

## Hilos

```
┌──────────────────────────┐   cola de órdenes sin bloqueos   ┌────────────────────────────┐
│ Hilo de interfaz (JUCE)  │ ───────────────────────────────▶ │ Hilo de audio (tiempo real)│
│ - vistas a 60 fps        │   parámetros std::atomic         │ - 2 platos + mezclador     │
│ - lee el estado publicado│ ◀─────────────────────────────── │ - limitador, auriculares   │
└──────────────────────────┘   estado publicado (atómicos)    │ - grabación (FIFO JUCE)    │
        ▲        │                                            └────────────────────────────┘
        │        │ carga                                                ▲
        │        ▼                                                      │ órdenes / parámetros
┌──────────────────────────┐   ┌───────────────────────────┐   ┌───────┴──────────────┐
│ TrackLoader (1 hilo)     │   │ Biblioteca (2 hilos)      │   │ Hilo MIDI            │
│ decodifica + analiza     │   │ explorar / analizar       │   │ MidiMapper           │
└──────────────────────────┘   └───────────────────────────┘   └──────────────────────┘
```

### Reglas del hilo de audio
- **Sin reservas de memoria**: todos los búferes se crean en `prepare()`. El estirador de tiempo y los efectos trabajan sobre memoria ya reservada.
- **Sin bloqueos**: la cola `CommandQueue` (basada en `juce::AbstractFifo`) se lee sin bloquear. Los escritores (interfaz y MIDI) se coordinan entre ellos con un *spinlock* que el hilo de audio nunca toca.
- **Vida de las pistas**: una canción decodificada (`TrackData`) es inmutable y se cuenta por referencias. El hilo de audio solo guarda un puntero. Cuando publica que ya usa la pista nueva (número de serie), el hilo de mensajes libera la anterior. El hilo de audio nunca libera memoria.
- **Grabación**: se usa `AudioFormatWriter::ThreadedWriter`, una FIFO sin bloqueos que escribe a disco desde otro hilo. Al parar, se espera a que pasen dos llamadas de audio antes de destruir el escritor.
- **Desnormales**: `ScopedNoDenormals` en cada llamada, más `undenorm()` en las realimentaciones.

## Cadena de un plato

```
pista (archivo, cualquier frecuencia)
  └─ fuente:  vinilo (Hermite 4 puntos)  |  key lock (WSOLA)  |  scratch (seguidor de 2º orden)
       └─ desclicado de saltos ─ envolvente de transporte (3 ms)
            └─ ganancia (auto-gain + GAIN) ─ isolator 3 bandas ─ filtro SVF LP/HP
                 └─ eco ─ reverb ─ flanger ─ puerta rítmica ─ (medidor) ─▶ mezclador
```

## Algoritmos propios

| Bloque | Técnica |
|---|---|
| Key lock | WSOLA: salto de síntesis de ~10,7 ms, ventana Hann de 2 saltos y tolerancia de ±0,75 saltos. Búsqueda gruesa cada 4 muestras y fina ±3 por correlación normalizada sobre mono diezmado ×2. El loop se cierra dentro del propio estirador, que busca el mejor empalme. |
| EQ isolator | Crossovers Linkwitz-Riley de 4º orden a 300 Hz y 4 kHz. La banda grave pasa por un paso-todo LR4 a 4 kHz para alinear la fase, así que con todas las bandas a 1 la suma es plana y cada banda puede cortarse del todo. |
| Filtro | SVF de Zavalishin (TPT), con la frecuencia de corte suavizada y la resonancia ligada al giro. |
| Eco | Línea de retardo con lectura fraccional y tiempo sincronizado al BPM (1/4, 1/2, 3/4, 1 o 2 tiempos). En la realimentación hay un paso bajo y un paso alto y un cruce estéreo suave. |
| Reverb | 4 difusores paso-todo y una red FDN de 8 líneas (longitudes primas) con matriz de Householder y amortiguación por línea. La ganancia de cada línea se calcula a partir del RT60. |
| Limitador | Ganancia objetivo por muestra, retención del mínimo durante la ventana más una muestra, liberación exponencial y filtro de caja de la misma longitud. La señal se retrasa lo mismo, así que el techo es exacto. |
| Stems | STFT de 4096 puntos, salto de 1024, en streaming con un anillo de 17 tramas. HPSS: H = mediana temporal y P = mediana frecuencial de \|L\|+\|R\|, con máscaras de Wiener (H²/(H²+P²)). Batería = parte percusiva; bajo = parte armónica · pesos por debajo de ~200 Hz; voz = parte armónica entre 180 Hz y 8 kHz · centro estéreo (\|L+R\|²/2(\|L\|²+\|R\|²)). La melodía no se guarda: es original − voz − batería − bajo, así que la reconstrucción es exacta. En reproducción: salida = gO·orig + Σ(g_k − gO)·stem_k. |
| Cambio de tono | El mismo WSOLA: el análisis avanza a la velocidad (tempo) y cada fragmento se lee con un paso multiplicado por 2^(semitonos/12). |
| BPM y rejilla | Envolvente de graves (paso bajo a 150 Hz) a 200 cuadros/s y función de ataques. Autocorrelación entre 70 y 180 BPM (con refuerzo del doble de periodo) y peine sobre el tramo central de 80 s, primero grueso (±4 %) y luego fino (0,01 BPM). El tempo y la fase se buscan a la vez. |
| Tonalidad | Diezmado a ~11 kHz, FFT de 8192 puntos y cromagrama de picos espectrales entre 60 Hz y 2,1 kHz. Correlación de Pearson con perfiles tonales mayores y menores. Resultado en notación estándar y Camelot. |
| Auto-gain | RMS en bloques de 400 ms tras un paso alto a 60 Hz, ignorando bloques 20 dB por debajo de la media. Objetivo: −16 dBFS RMS, limitado a ±12 dB. |

## Pruebas

`TornaDJTests` comprueba el motor sin interfaz:
- tempo (95–174 BPM) y fase de la rejilla;
- tonalidad;
- tono y velocidad con vinilo y con key lock;
- SYNC (tempo y fase);
- loops cuantizados y hot cues;
- techo del limitador y ausencia de NaN;
- planitud del isolator y profundidad del *kill*;
- carga de CPU del hilo de audio;
- toma de la mezcla sin bloqueos y emisión a un servidor Icecast simulado (contraseña buena y mala);
- listas, listas inteligentes e historial (y que se guardan);
- escribir y releer etiquetas; exportar a USB con .m3u8;
- carpetas vigiladas: nuevas, movidas (se reconectan solas), desaparecidas, memoria desconectada;
- duplicados (idénticos y misma canción) con la propuesta de cuál conservar;
- copias de seguridad, restaurar y recuperación automática de una base de datos dañada;
- reparar nombres Latin-1 → UTF-8;
- letras LRC (offset, marcas de palabra, línea según el tiempo).

## Biblioteca y mantenimiento (4.0)

- `library/LibraryMaint.cpp`: favoritas, carpetas vigiladas (`syncFolders`: nuevas, movidas por nombre+tamaño, desaparecidas), `replacePath` (biblioteca, listas e historial), duplicados (tamaño + huella de 64 KB inicio/fin; artista+título normalizados ±3 s), copias de seguridad rotativas (20) y recuperación al cargar.
- `ui/AutomixPanel.*`: la cola de automix (`automix.json`), 13 órdenes y 5 estilos de transición; el motor del automix está en `MainComponent::automixTick`.
- `engine/Broadcast.*`: `AudioEngine::MasterTap` (FIFO sin bloqueos escrita por el hilo de audio) → hilo propio → PCM 16 bits → `ffmpeg` (posix_spawn) → Icecast; reintentos y diagnóstico del error.
- `engine/Lyrics.*` + `video::Mixer::renderLyrics`: karaoke con barrido de color.

Guía para retomar el proyecto: `docs/CONTINUAR.md`.

Con rutas de archivos como argumentos, decodifica y analiza esas canciones.
