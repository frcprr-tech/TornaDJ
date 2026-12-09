# Revisión antes de cada entrega (TornaDJ)

Regla: **no se quita ni se cambia el comportamiento de nada que ya funciona sin preguntarle antes al dueño
del proyecto.** Cada entrega dice: *Nuevo · Cambió · Se quitó* (esta última vacía salvo que él lo apruebe).

## 1. Automático (obligatorio)
1. `TornaDJTests` → todas las pruebas OK (`--restaurar` solo restauración/ecualizador/salud).
2. Revisión de ventanas, con un gestor de ventanas (openbox) en Xvfb:
   `TORNADJ_SMOKE=/tmp/smoke.txt TornaDJ --demo <carpeta con música> --screenshot /tmp/x.png`
   Abre cada ventana como su menú, comprueba que aparece con tamaño y título, la cierra y escribe
   OK/FALLA. Debe decir «0 con fallas». (Si se añade una ventana, se añade a la lista en MainComponent.cpp,
   buscar «REVISIÓN AUTOMÁTICA».)
3. Manual: `tools/indice-alfabetico.py`, `tools/cobertura-manual.py` (faltan: 0), `tools/revisar-windows.py` (0).
4. Comparar los textos de botones y menús con la versión anterior (código fuente entregado): cualquier
   texto que desaparece hay que justificarlo (renombrado) o preguntarlo.

## 2. A mano (lo que la prueba automática no ve)
Marcar cada una en Linux; en Windows las prueba el usuario (no se puede ejecutar aquí).
- [ ] Biblioteca: añadir carpeta, buscar (✕ borra), ordenar columnas, clic derecho › **Mostrar en la carpeta** (abre con la canción seleccionada), cargar en A/B, arrastrar a un plato.
- [ ] Platos: play/pausa, CUE, SYNC, tempo y key lock, loops, hot cues, efectos, stems.
- [ ] Mezclador: ganancia, EQ, filtro, crossfader, auriculares (CUE), limitador del master.
- [ ] Automix: encender, siguiente, anterior, reordenar, lista de respaldo, explícitas por horario.
- [ ] Grabar la mezcla (REC) y Editar grabaciones.
- [ ] Vídeo y karaoke: salida a proyector, letra, quitar la voz.
- [ ] CD: meter un disco (preguntar / reproducir / pasar a tu música), grabar CD.
- [ ] Salud: revisar, informe, Intentar reparar (A/B/C), Guardar la reparada, Volver al original.
- [ ] Restaurar vinilos y casetes, Sonido parejo por género (A/B, ABX, guardar procesadas con simulacro).
- [ ] Perfiles: guardar, cargar, Estándar (de fábrica), borrar, abrir carpeta; borrar el archivo a mano → aviso.
- [ ] Modo bar: bloquear con clave, desbloquear, código de recuperación.
- [ ] Ventanas: se abren a pantalla completa; minimizar, tamaño normal / pantalla completa, cerrar.
- [ ] Consumo arriba: solo si hay problema / siempre / nunca.
- [ ] Acerca de: el resumen está al día con lo nuevo.
- [ ] Registro de rendimiento (Ajustes): sin BLOQUEOS nuevos en una hora de automix.
