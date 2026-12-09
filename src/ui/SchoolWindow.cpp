// TornaDJ — escuela DJ
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SchoolWindow.h"
#include "library/Library.h"
#include <random>

namespace torna
{
namespace
{
using Memory = std::map<juce::String, double>;
/** Un paso: se marca solo cuando el motor ve que lo hiciste (done), o con «Ya lo hice» si es de mirar o pensar (done vacío). */
struct Step { juce::String text; std::function<bool (AppContext&, Memory&)> done; };
/** Una lección: id fijo (el progreso se guarda por id, así añadir lecciones no mezcla lo ya hecho), nivel, título,
    resumen, explicación larga (qué es, cómo se hace, cómo suena bien, el error típico) y pasos. */
struct Lesson { juce::String id, level, title, intro, explain; std::vector<Step> steps; };

bool playing (AppContext& c, int d) { return c.engine.state (d).playing.load(); }
bool bothPlaying (AppContext& c) { return playing (c, 0) && playing (c, 1); }
/** Golpes desde el primero de la canción (con decimales): 0, 1, 2… caen en cada golpe; múltiplos de 4, en cada compás. */
double beatPos (AppContext& c, int d)
{
    auto& s = c.engine.state (d);
    const double bpm = s.bpm.load();
    return bpm > 0 ? (s.position.load() - s.firstBeat.load()) * bpm / 60.0 : -1.0;
}
/** Distancia (en golpes) al comienzo de compás más cercano (-2..2). */
double fromBar (double beats) { const double b = std::fmod (beats, 4.0); return b > 2.0 ? b - 4.0 : b; }
/** El crossfader cruzó de un lado al otro (cuenta el tiempo que tardó). */
bool crossfaderCrossed (AppContext& c, Memory& m, double maxSeconds)
{
    const float x = c.engine.global().crossfader.load();
    const double now = juce::Time::getMillisecondCounterHiRes() / 1000.0;
    if (x < 0.1f) { m["lado"] = -1; m["t"] = now; }
    else if (x > 0.9f) { if (m["lado"] < 0 && now - m["t"] <= maxSeconds && bothPlaying (c)) return true; m["lado"] = 1; m["t"] = now; }
    return false;
}

std::vector<Lesson> lessons()
{
    std::vector<Lesson> v;
    // ---------------------------------------------------------------- NOVATO
    v.push_back ({ "primera", T ("Novato"), T ("1. Tu primera canción"), T ("Cargar, reproducir y usar el CUE."),
        T ("Qué es: cada plato es un reproductor. PLAY la arranca y la para; CUE es un punto de partida que tú eliges.\n\n"
           "Cómo se hace: carga una canción en el plato A (arrástrala desde la lista o pulsa el botón A de su fila). Pulsa PLAY. Para volver al punto de partida, para la canción y pulsa CUE: queda lista para arrancar justo ahí. "
           "Con la canción parada, si mueves el plato y pulsas CUE, ese nuevo sitio pasa a ser el punto de partida.\n\n"
           "Consejo: pon el CUE en el primer golpe de la canción (no en el silencio del principio). Así, al pulsar PLAY, entra a tiempo."),
        {
            { T ("Carga una canción en el plato A (arrástrala o usa el botón A de la lista)"), [] (AppContext& c, Memory&) { return c.engine.getTrack (0) != nullptr; } },
            { T ("Pulsa PLAY ▶ en el plato A"), [] (AppContext& c, Memory&) { return playing (c, 0); } },
            { T ("Pausa la canción"), [] (AppContext& c, Memory& m) { if (playing (c, 0)) m["sonó"] = 1; return m["sonó"] > 0 && ! playing (c, 0); } },
            { T ("Vuelve al punto CUE (pulsa CUE con la canción parada)"), [] (AppContext& c, Memory&) { return c.engine.state (0).atCue.load() && ! playing (c, 0); } } } });
    v.push_back ({ "auriculares", T ("Novato"), T ("2. Preescuchar por los auriculares"), T ("Oír la próxima canción sin que la oiga el público."),
        T ("Qué es: la preescucha (CUE de auriculares, el botón con los auriculares de cada canal) manda ese plato a tus auriculares aunque su fader o el crossfader estén cerrados. Es lo que permite preparar la siguiente canción sin que nadie lo note.\n\n"
           "Qué necesitas: una tarjeta de sonido con dos salidas (parlantes y auriculares) o una controladora de DJ. Configúralo en Ajustes → Sonido → Auriculares. Sin ella, TornaDJ puede usar el modo «dividido»: auriculares por la izquierda y la música por la derecha.\n\n"
           "Cómo se hace: con el plato A sonando para el público (crossfader a la izquierda), pulsa la preescucha del plato B y arráncalo: solo tú lo oyes. La perilla CUE/MASTER del mezclador decide qué oyes: a la izquierda solo la preescucha, a la derecha solo lo que suena en la sala. En medio, las dos: así comparas si van juntas.\n\n"
           "El error típico: olvidar la preescucha encendida y creer que el público oye lo mismo que tú. Mira siempre los medidores del master."),
        {
            { T ("Con el plato A sonando y el crossfader del lado de A, enciende la preescucha (auriculares) del plato B"), [] (AppContext& c, Memory&)
              { return playing (c, 0) && c.engine.global().crossfader.load() < 0.35f && c.engine.params (1).pfl.load(); } },
            { T ("Arranca el plato B: solo debería oírse en los auriculares"), [] (AppContext& c, Memory&)
              { return bothPlaying (c) && c.engine.params (1).pfl.load() && c.engine.global().crossfader.load() < 0.35f; } },
            { T ("Gira la perilla CUE/MASTER hacia CUE (izquierda) para oír sobre todo la preescucha"), [] (AppContext& c, Memory&)
              { return c.engine.params (1).pfl.load() && c.engine.global().cueMix.load() < 0.3f; } } } });
    v.push_back ({ "crossfader", T ("Novato"), T ("3. Tu primera mezcla con el crossfader"), T ("Pasar de un plato al otro."),
        T ("Qué es: el crossfader (abajo, en el centro del mezclador) reparte el sonido entre el plato A (izquierda) y el B (derecha). En el centro suenan los dos.\n\n"
           "Cómo se hace: con A sonando, arranca B y lleva el crossfader despacio hacia la derecha, en unos 8 a 16 segundos. Cuando esté del todo a la derecha, ya solo suena B: puedes parar A y cargar la siguiente.\n\n"
           "Cómo suena bien: la sala no nota un hueco ni un golpe de volumen. Si una canción suena mucho más fuerte que la otra, ajusta su GAIN antes (lección 4).\n\n"
           "El error típico: mover el crossfader a saltos. Muévelo como si fuera una perilla de volumen: suave y parejo."),
        {
            { T ("Carga otra canción en el plato B"), [] (AppContext& c, Memory&) { return c.engine.getTrack (1) != nullptr; } },
            { T ("Pon a sonar los dos platos"), [] (AppContext& c, Memory&) { return bothPlaying (c); } },
            { T ("Lleva el crossfader del todo a la izquierda (A)"), [] (AppContext& c, Memory& m) { if (c.engine.global().crossfader.load() < 0.15f) m["izq"] = 1; return m["izq"] > 0; } },
            { T ("Ahora pásalo despacio hasta la derecha (B)"), [] (AppContext& c, Memory&) { return c.engine.global().crossfader.load() > 0.85f && playing (c, 1); } } } });
    v.push_back ({ "niveles", T ("Novato"), T ("4. GAIN y niveles: que nada se ponga en rojo"), T ("Todas las canciones al mismo volumen, sin saturar."),
        T ("Qué es: cada canción viene grabada a un volumen distinto. El GAIN (arriba de cada canal) iguala la entrada; el fader de canal es el volumen que tú mueves al mezclar; el master es lo que sale a los parlantes.\n\n"
           "Cómo se hace: TornaDJ trae el auto-gain encendido (iguala solo cada canción al cargarla). Aun así, escucha: si al pasar a la siguiente suena más fuerte o más floja, corrige su GAIN un poco. Los medidores deben moverse en el verde y tocar el amarillo en los golpes; el rojo es saturación (suena roto y daña los parlantes).\n\n"
           "La regla de oro: sube el volumen con el amplificador de la sala, no con el GAIN ni el master de TornaDJ. TornaDJ tiene un limitador (LIM) que evita que se rompa el sonido, pero si se enciende todo el tiempo es que vas demasiado alto.\n\n"
           "El error típico: subir y subir porque «la gente quiere más». El oído se cansa en 20 minutos y todo parece más bajo: baja un poco de vez en cuando."),
        {
            { T ("Con una canción sonando, mueve su GAIN (arriba en el mezclador) y escucha cómo cambia"), [] (AppContext& c, Memory& m)
              {
                  for (int d = 0; d < 2; ++d)
                  {
                      const float g = c.engine.params (d).gain.load();
                      const juce::String k = "g" + juce::String (d);
                      if (! m.count (k)) m[k] = g;
                      if (playing (c, d) && std::abs (g - m[k]) > 0.15) return true;
                  }
                  return false;
              } },
            { T ("Con los dos platos sonando, baja el fader de canal de uno por debajo de la mitad y vuelve a subirlo"), [] (AppContext& c, Memory& m)
              {
                  if (! bothPlaying (c)) return false;
                  for (int d = 0; d < 2; ++d)
                  {
                      const float v = c.engine.params (d).volume.load();
                      const juce::String k = "bajo" + juce::String (d);
                      if (v < 0.5f) m[k] = 1;
                      if (m[k] > 0 && v > 0.75f) return true;
                  }
                  return false;
              } } } });
    v.push_back ({ "sync", T ("Novato"), T ("5. SYNC: igualar el tempo"), T ("Que las dos canciones vayan a la misma velocidad."),
        T ("Qué es: el tempo es la velocidad en golpes por minuto (BPM). Si dos canciones van a distinto BPM, los bombos se van separando y suena a «caballos al galope». SYNC iguala el plato que pulsas al otro y además alinea los golpes.\n\n"
           "Cómo se hace: con A sonando, arranca B y pulsa SYNC en B. B cambia su velocidad (con KEY encendido, sin cambiar el tono de la voz). Mira las dos ondas de arriba: las rayas de los golpes deben caer juntas.\n\n"
           "Cuándo no sirve: con canciones de ritmo libre (boleros, rancheras, vallenatos, salsa grabada en vivo) el tempo cambia dentro de la canción y SYNC no puede seguirlo. Ahí se mezcla de otra forma (lección 16).\n\n"
           "El error típico: subir el tempo más de un 6-8 %: la canción se nota acelerada. Si los BPM son muy distintos, mejor otra canción o un corte."),
        {
            { T ("Con los dos platos sonando, pulsa SYNC en el plato B"), [] (AppContext& c, Memory&)
              {
                  auto& a = c.engine.state (0); auto& b = c.engine.state (1);
                  const double ea = a.bpm.load() * a.tempo.load(), eb = b.bpm.load() * b.tempo.load();
                  if (! bothPlaying (c) || ea <= 0 || eb <= 0) return false;
                  for (double k : { 0.5, 1.0, 2.0 }) if (std::abs (eb * k / ea - 1.0) < 0.002) return true;
                  return false;
              } } } });
    v.push_back ({ "contar", T ("Novato"), T ("6. Contar tiempos y compases"), T ("La música va de 4 en 4: aprende a sentir el «uno»."),
        T ("Qué es: casi toda la música bailable se cuenta 1-2-3-4, 1-2-3-4. Cada número es un golpe (tiempo) y cada grupo de cuatro es un compás. El «uno» es el golpe más fuerte: donde suele caer el bombo, el platillo o un cambio.\n\n"
           "Cómo se hace: con una canción sonando, cuenta en voz alta y da palmadas. En la onda de TornaDJ, las rayas finas son los golpes y las rayas más marcadas, el comienzo de cada compás. Pon un hot cue justo en un «uno»: si el BPM está bien detectado, con «cuantizar» (Q encendido, arriba) cae solo en el golpe.\n\n"
           "Por qué importa: si la siguiente canción entra en su «uno» a la vez que el «uno» de la que suena, la mezcla encaja aunque no se oiga perfecto el tempo. Si entra en el «tres», se nota el tropiezo aunque los BPM sean iguales.\n\n"
           "El error típico: arrancar en cualquier golpe. Espera al «uno»."),
        {
            { T ("Con una canción sonando, pon un hot cue (botones 1-8) en el comienzo de un compás (un «uno»)"), [] (AppContext& c, Memory&)
              {
                  for (int d = 0; d < 2; ++d)
                  {
                      auto& s = c.engine.state (d);
                      const double bpm = s.bpm.load();
                      if (bpm <= 0) continue;
                      for (auto& h : s.hotcues)
                          if (const double t = h.load(); t >= 0 && std::abs (fromBar ((t - s.firstBeat.load()) * bpm / 60.0)) < 0.12) return true;
                  }
                  return false;
              } },
            { T ("Con el plato A sonando, arranca el plato B justo en un «uno» de A"), [] (AppContext& c, Memory& m)
              {
                  const bool b = playing (c, 1);
                  bool ok = false;
                  if (b && m["bAntes"] == 0 && playing (c, 0))
                  {
                      const double pa = beatPos (c, 0);
                      ok = pa >= 0 && std::abs (fromBar (pa)) < 0.35;
                  }
                  m["bAntes"] = b ? 1 : 0;
                  return ok;
              } } } });
    // ---------------------------------------------------------------- INTERMEDIO
    v.push_back ({ "graves", T ("Intermedio"), T ("7. El cambio de graves"), T ("La técnica más usada para que dos bombos no choquen."),
        T ("Qué es: dos bombos y dos bajos sonando a la vez se pisan y suenan a «barro». La solución es que solo uno lleve los graves en cada momento.\n\n"
           "Cómo se hace: antes de abrir la canción que entra, quítale los GRAVES (perilla LOW a la izquierda del todo). Súbela con el crossfader o el fader: se oyen su melodía y su voz, sin bombo. Al llegar el «uno» de una frase, cambia: sube los graves de la que entra y quita los de la que sale, a la vez (o en un golpe). Termina de sacar la que sale con su fader.\n\n"
           "Cómo suena bien: la pista no pierde fuerza en ningún momento y el bombo no se duplica.\n\n"
           "El error típico: hacer el cambio a mitad de frase. Hazlo en un «uno», mejor al empezar una frase de 8 o 16 compases (lección 8)."),
        {
            { T ("Con los dos sonando, quita los GRAVES del plato que entra (perilla a la izquierda del todo)"), [] (AppContext& c, Memory& m)
              { if (bothPlaying (c) && (c.engine.params (0).eqLow.load() < -0.8f || c.engine.params (1).eqLow.load() < -0.8f)) m["quitados"] = 1; return m["quitados"] > 0; } },
            { T ("Ahora devuelve los graves al que entra mientras los quitas del que sale"), [] (AppContext& c, Memory&)
              { const float a = c.engine.params (0).eqLow.load(), b = c.engine.params (1).eqLow.load(); return bothPlaying (c) && ((a < -0.8f && b > -0.2f) || (b < -0.8f && a > -0.2f)); } } } });
    v.push_back ({ "frases", T ("Intermedio"), T ("8. Mezclar en frases de 8 y 16 compases"), T ("Entrar y salir donde la música cambia."),
        T ("Qué es: los compases se agrupan en frases de 8 o 16 (a veces 32). Al final de cada frase la canción cambia: entra la voz, un coro, se va el bajo, hay un redoble. Los cambios naturales de la música son el mejor momento para cambiar de canción.\n\n"
           "Cómo se hace: cuenta compases (no golpes): 1-2-3-4-5-6-7-8. En la onda, las intros y los finales suelen verse más planos. Prepara la que entra para que su intro empiece en el «uno» de una frase de la que suena (en un hot cue, lección 9), y haz el cambio de crossfader o de graves justo en el comienzo de la siguiente frase.\n\n"
           "Cómo suena bien: el público siente que la canción nueva «responde» a la anterior. Ese es el secreto de las mezclas que no se notan.\n\n"
           "El error típico: mezclar «cuando se acuerda uno». El automix de TornaDJ hace exactamente esto (busca frases): escúchalo y fíjate dónde mezcla."),
        {
            { T ("Con los dos sincronizados, pasa el crossfader de un lado al otro empezando cerca del comienzo de una frase (cada 8 compases) de la que suena"), [] (AppContext& c, Memory& m)
              {
                  if (! bothPlaying (c)) return false;
                  const float x = c.engine.global().crossfader.load();
                  const bool was = m["medio"] > 0, now = x > 0.3f && x < 0.7f;
                  if (now && ! was)
                  {
                      // qué plato sonaba antes: el del lado de donde viene el crossfader
                      const int from = m["ultimoLado"] > 0 ? 1 : 0;
                      const double b = beatPos (c, from);
                      if (b >= 0) { const double inPhrase = std::fmod (b, 32.0); m["ok"] = (inPhrase < 6.0 || inPhrase > 30.0) ? 1 : 0; }
                  }
                  if (x < 0.15f) m["ultimoLado"] = 0; else if (x > 0.85f) m["ultimoLado"] = 1;
                  m["medio"] = now ? 1 : 0;
                  return m["ok"] > 0 && (x < 0.1f || x > 0.9f);
              } } } });
    v.push_back ({ "cues", T ("Intermedio"), T ("9. Hot cues y loops"), T ("Marcar momentos y repetirlos."),
        T ("Qué es: un hot cue es un marcador: al pulsar su botón, la canción salta ahí al instante. Un loop repite un trozo (de 1, 2, 4, 8… golpes) sin cortes.\n\n"
           "Cómo se hace: con la canción sonando, pulsa un botón vacío del 1 al 8 para guardar un hot cue ahí; vuelve a pulsarlo para saltar. Clic derecho para borrarlo o cambiarle el nombre y el color. Para el loop, pulsa el número de golpes (4 por defecto): se repite desde donde estás; con ‹ › cambias el largo; vuelve a pulsar para salir.\n\n"
           "Para qué sirve: hot cues en la intro, el primer coro y el «drop» te dejan entrar donde quieras. Los loops alargan una intro corta o tapan un final abrupto.\n\n"
           "El error típico: un loop que no empieza en un golpe se nota como un tartamudeo. Deja Q (cuantizar) encendido."),
        {
            { T ("Guarda un hot cue (pulsa uno de los botones 1-8)"), [] (AppContext& c, Memory&) { for (int d = 0; d < 2; ++d) for (auto& h : c.engine.state (d).hotcues) if (h.load() >= 0) return true; return false; } },
            { T ("Activa un loop de 4 tiempos (botón con el número 4)"), [] (AppContext& c, Memory&) { return c.engine.state (0).loopActive.load() || c.engine.state (1).loopActive.load(); } },
            { T ("Sal del loop"), [] (AppContext& c, Memory& m) { if (c.engine.state (0).loopActive.load() || c.engine.state (1).loopActive.load()) m["loop"] = 1; return m["loop"] > 0 && ! c.engine.state (0).loopActive.load() && ! c.engine.state (1).loopActive.load(); } } } });
    v.push_back ({ "loopintro", T ("Intermedio"), T ("10. Alargar una intro con un loop"), T ("Ganar tiempo para que la mezcla sea larga y suave."),
        T ("Qué es: muchas canciones latinas empiezan casi sin intro (la voz entra enseguida). Si quieres una mezcla larga, pon un loop en los primeros compases de la que entra: se repite mientras la otra termina.\n\n"
           "Cómo se hace: en la canción que entra, ve al comienzo de la intro (un hot cue en el primer «uno»), arranca y activa un loop de 8 o 16 golpes. Mezcla con calma; cuando la otra esté saliendo, sal del loop en el final del bucle: la canción sigue como si nada.\n\n"
           "El error típico: un loop con voz se nota enseguida. Busca un trozo solo de ritmo."),
        {
            { T ("Con el otro plato sonando, activa un loop de 8 golpes o más en un plato"), [] (AppContext& c, Memory&)
              {
                  for (int d = 0; d < 2; ++d)
                  {
                      auto& s = c.engine.state (d);
                      const double beats = (s.loopEnd.load() - s.loopStart.load()) * s.bpm.load() / 60.0;
                      if (s.loopActive.load() && playing (c, 1 - d) && beats >= 7.5) return true;
                  }
                  return false;
              } },
            { T ("Sal del loop sin parar la canción"), [] (AppContext& c, Memory& m)
              {
                  bool any = false;
                  for (int d = 0; d < 2; ++d) any = any || c.engine.state (d).loopActive.load();
                  if (any) m["loop"] = 1;
                  return m["loop"] > 0 && ! any && (playing (c, 0) || playing (c, 1));
              } } } });
    v.push_back ({ "filtro", T ("Intermedio"), T ("11. Transición con el filtro"), T ("Hacer desaparecer una canción como si se alejara."),
        T ("Qué es: el FILTRO de cada canal (la perilla de abajo) quita graves si lo giras a la derecha (paso alto: suena a radio, fino) o agudos a la izquierda (paso bajo: suena apagado, como desde otra sala).\n\n"
           "Cómo se hace: mientras entra la nueva, gira poco a poco el filtro de la que sale hacia la derecha durante 4 u 8 compases y bájale el fader al final. O al revés: entra la nueva con el filtro cerrado a la izquierda y ábrelo hasta el centro para que «llegue».\n\n"
           "Cómo suena bien: un barrido lento y parejo, terminado en un «uno». Vuelve siempre el filtro al centro al terminar.\n\n"
           "El error típico: dejar el filtro puesto y que la siguiente canción suene rara. Mira que la perilla esté en el centro."),
        {
            { T ("Con los dos sonando, gira el FILTRO de un plato más allá de la mitad hacia un lado"), [] (AppContext& c, Memory& m)
              { if (bothPlaying (c) && (std::abs (c.engine.params (0).filter.load()) > 0.6f || std::abs (c.engine.params (1).filter.load()) > 0.6f)) m["girado"] = 1; return m["girado"] > 0; } },
            { T ("Devuelve el filtro al centro"), [] (AppContext& c, Memory&) { return std::abs (c.engine.params (0).filter.load()) < 0.05f && std::abs (c.engine.params (1).filter.load()) < 0.05f; } } } });
    v.push_back ({ "eco", T ("Intermedio"), T ("12. Efectos al ritmo y eco de salida"), T ("Un eco que sigue el tempo, y cómo terminar una canción con él."),
        T ("Qué es: los efectos de TornaDJ (eco, reverb, flanger…) siguen el BPM de la canción: el eco repite justo a tiempo. «MEZCLA» decide cuánto se oye el efecto y «PARÁMETRO» cambia su carácter (en el eco, el largo de la repetición).\n\n"
           "Eco de salida (echo out): enciende el eco en la canción que sale y, en un «uno», párala o bájale el fader de golpe: queda el eco apagándose solo, a tiempo, mientras entra la siguiente. Es la forma más limpia de salir de una canción que no tiene final para mezclar, o de pasar a otro género.\n\n"
           "El error típico: efectos todo el tiempo. Úsalos para un momento, no para toda la canción."),
        {
            { T ("Elige el efecto Eco y enciéndelo (ON) con la canción sonando"), [] (AppContext& c, Memory&)
              { for (int d = 0; d < 2; ++d) if (playing (c, d) && c.engine.params (d).fxOn.load() && c.engine.params (d).fxType.load() == (int) FxType::Echo) return true; return false; } },
            { T ("Eco de salida: con el eco encendido, para esa canción (o baja su fader de golpe) y deja que el eco se apague"), [] (AppContext& c, Memory& m)
              {
                  for (int d = 0; d < 2; ++d)
                  {
                      auto& p = c.engine.params (d);
                      const bool echo = p.fxOn.load() && p.fxType.load() == (int) FxType::Echo;
                      const juce::String k = "eco" + juce::String (d);
                      if (echo && playing (c, d) && p.volume.load() > 0.5f) m[k] = 1;
                      if (m[k] > 0 && echo && (! playing (c, d) || p.volume.load() < 0.1f)) return true;
                  }
                  return false;
              } } } });
    // ---------------------------------------------------------------- AVANZADO
    v.push_back ({ "armonica", T ("Avanzado"), T ("13. Mezcla armónica"), T ("Canciones en tonos que suenan bien juntas (mira el código Camelot, como 8A)."),
        T ("Qué es: cada canción está en una tonalidad. TornaDJ la muestra con el código Camelot (un número del 1 al 12 y A = menor, B = mayor). Dos canciones en tonos compatibles se pueden mezclar largo sin que las melodías choquen.\n\n"
           "La rueda: son compatibles el mismo código (8A con 8A), un número más o menos con la misma letra (8A con 7A o 9A) y el mismo número con la otra letra (8A con 8B). Clic derecho en la lista → «Compatibles con lo que suena», o la vista VISTAS → Compatibles, te las busca.\n\n"
           "Si no hay ninguna compatible: los botones − y + del tono (junto a la tonalidad de cada plato) la suben o bajan un semitono; o haz la mezcla corta, en la parte de solo ritmo.\n\n"
           "El error típico: mezclar dos melodías largas en tonos que chocan. Se oye «desafinado» aunque el tempo esté perfecto."),
        {
            { T ("Pon a sonar dos canciones con tonos compatibles (mismo número, o ±1, o misma cifra A/B)"), [] (AppContext& c, Memory&)
              {
                  const int a = effectiveKey (c.engine, 0), b = effectiveKey (c.engine, 1);
                  if (! bothPlaying (c) || a < 0 || b < 0) return false;
                  auto num = [] (int k) { const int major = k >= 12 ? (k % 12 + 3) % 12 : k; return ((major * 7) % 12 + 7) % 12; };
                  int d = std::abs (num (a) - num (b)); d = std::min (d, 12 - d);
                  return d <= 1;
              } } } });
    v.push_back ({ "tono", T ("Avanzado"), T ("14. Cambiar el tono de una canción"), T ("Subir o bajar semitonos sin cambiar la velocidad."),
        T ("Qué es: los botones − y + a los lados de la tonalidad de cada plato (son del color del plato) suben o bajan la canción un semitono, sin cambiar su velocidad. Sirve para que encaje con la otra (lección 13) o, en el karaoke, para que el cantante llegue a las notas.\n\n"
           "Cómo se hace: pulsa + o −. El cambio se ve en naranja (por ejemplo «+1»). Clic en la tonalidad → «Igualar con el otro plato» lo calcula solo.\n\n"
           "El error típico: más de 2 semitonos: la voz empieza a sonar artificial («ardilla» o «monstruo»)."),
        {
            { T ("Con una canción sonando, súbele o bájale el tono con + o −"), [] (AppContext& c, Memory&)
              { for (int d = 0; d < 2; ++d) if (playing (c, d) && std::abs (c.engine.params (d).keyShift.load()) >= 0.99f) return true; return false; } },
            { T ("Devuélvela a su tono original (0)"), [] (AppContext& c, Memory& m)
              {
                  bool any = false;
                  for (int d = 0; d < 2; ++d) any = any || std::abs (c.engine.params (d).keyShift.load()) > 0.01f;
                  if (any) m["cambiado"] = 1;
                  return m["cambiado"] > 0 && ! any;
              } } } });
    v.push_back ({ "acapella", T ("Avanzado"), T ("15. Stems: el acapella"), T ("Quitar todo menos la voz."),
        T ("Qué es: los stems separan una canción en voz, batería, bajo y melodía. Con ellos puedes dejar solo la voz de una canción (acapella) sobre el ritmo de otra, quitar la voz (instrumental, karaoke) o la batería.\n\n"
           "Cómo se hace: pestaña STEMS de los pads del plato (o clic derecho en la canción → preparar stems con IA, mejor antes del evento). Con los stems listos, ACAPELLA deja solo la voz e INSTRUMENTAL la quita. Cada botón de stem silencia o devuelve una parte.\n\n"
           "Cómo suena bien: una acapella famosa sobre el ritmo de otra canción con el mismo tempo y un tono compatible (lecciones 5 y 13).\n\n"
           "El error típico: acapella en un tono que choca con la base: suena desafinado."),
        {
            { T ("Pulsa ACAPELLA en un plato que tenga los stems listos"), [] (AppContext& c, Memory&)
              { for (int d = 0; d < 2; ++d) { auto& s = c.engine.params (d).stem; if (playing (c, d) && s[0].load() > 0.5f && s[1].load() < 0.5f && s[2].load() < 0.5f && s[3].load() < 0.5f) return true; } return false; } } } });
    v.push_back ({ "sinsync", T ("Avanzado"), T ("16. Música sin ritmo fijo: salsa, vallenato, bolero, ranchera"), T ("Cuando SYNC no sirve: cortes limpios y entradas a tiempo."),
        T ("Qué es: la música grabada con músicos en vivo (salsa, vallenato, bolero, ranchera, cumbia de orquesta, música de cantina) no va a un tempo exacto: se acelera y se frena. SYNC no puede seguirla y una mezcla larga se descuadra.\n\n"
           "Cómo se mezcla:\n"
           "• El corte limpio: espera el final de una frase de la que suena (o su último acorde) y, en el «uno» siguiente, pasa el crossfader de golpe a la otra, que arranca en su primer golpe (un hot cue). Rápido: menos de un segundo.\n"
           "• La entrada sobre el final: cuando la que suena está terminando (último coro, la orquesta cerrando), arranca la siguiente en su primer golpe y sube su fader en 2 o 3 segundos mientras bajas la otra.\n"
           "• Con eco: eco de salida en la que termina (lección 12) y entra la siguiente.\n"
           "• Entre géneros (de salsa a vallenato, de bolero a reguetón): mejor corte o eco, nunca una mezcla larga.\n\n"
           "El error típico: dejar un silencio. Ten la siguiente lista en su hot cue y arráncala antes de que la otra se apague del todo. El automix de TornaDJ detecta estas canciones y mezcla corto."),
        {
            { T ("Corte limpio: con los dos sonando, pasa el crossfader de un lado al otro en menos de un segundo"), [] (AppContext& c, Memory& m)
              { return crossfaderCrossed (c, m, 1.0); } },
            { T ("Entrada sobre el final: con A sonando, arranca B y súbele el fader de abajo a arriba en menos de 4 segundos"), [] (AppContext& c, Memory& m)
              {
                  const float vb = c.engine.params (1).volume.load();
                  const double now = juce::Time::getMillisecondCounterHiRes() / 1000.0;
                  if (vb < 0.1f) m["bajo"] = now;
                  return bothPlaying (c) && vb > 0.75f && m["bajo"] > 0 && now - m["bajo"] < 4.0;
              } } } });
    v.push_back ({ "energia", T ("Avanzado"), T ("17. Leer la pista y manejar la energía"), T ("Qué poner y cuándo: subir, mantener y dar respiro."),
        T ("Qué es: el trabajo del DJ no es solo mezclar bien, es elegir la canción correcta para ese momento. La energía (de 1 a 10, la barrita de cada canción en la lista) dice cuánto empuja una canción.\n\n"
           "Cómo se hace:\n"
           "• Empieza más abajo de lo que la gente aguanta y sube por escalones de 1 o 2: si saltas de 4 a 9, gastas el pico enseguida.\n"
           "• Mira la pista: si se llena, mantén; si la gente se sienta o va a la barra, cambia de género o de época, o baja para dar respiro (una lenta, una conocida) y vuelve a subir.\n"
           "• En bodas y fiestas familiares, alterna generaciones: una para los abuelos, una para los jóvenes.\n"
           "• FIESTA → Mapa de energía muestra la curva de lo que ya sonó y sugiere qué viene; el botón ▲ / ▼ del control remoto pide más o menos energía al automix.\n\n"
           "El error típico: poner lo que te gusta a ti y no lo que la gente está pidiendo con los pies."),
        {
            { T ("Abre FIESTA ▾ → Mapa de energía y mira la curva de lo que ha sonado"), {} },
            { T ("Busca en la lista una canción con 1 o 2 puntos más de energía que la que suena y déjala lista en el otro plato"), [] (AppContext& c, Memory&)
              {
                  auto a = c.engine.getTrack (0), b = c.engine.getTrack (1);
                  if (a == nullptr || b == nullptr) return false;
                  const float ea = a->analysis.energy, eb = b->analysis.energy;
                  return ea > 0 && eb > 0 && ((playing (c, 0) && eb - ea >= 0.8f && eb - ea <= 2.6f) || (playing (c, 1) && ea - eb >= 0.8f && ea - eb <= 2.6f));
              } } } });
    v.push_back ({ "micro", T ("Avanzado"), T ("18. El micrófono: hablar sin tapar la música"), T ("Animar, saludar y dar avisos como un locutor."),
        T ("Qué es: en el panel ANIMADOR (pestaña SAMPLER) está el micrófono. Al hablar, la música baja sola y sube suave al terminar («bajar la música al hablar»).\n\n"
           "Cómo se hace: enciende el micrófono, habla corto y claro, y apágalo al terminar (si se queda abierto, se cuelan ruidos y la música baja con ellos). Habla sobre la intro o en un final de frase, nunca encima de la voz del cantante. Para saludos fijos («¡la hora loca!»), mejor un jingle (FIESTA → Estudio de jingles).\n\n"
           "El error típico: hablar demasiado. Tres frases bastan."),
        {
            { T ("Con música sonando, enciende el micrófono (panel ANIMADOR)"), [] (AppContext& c, Memory&) { return c.engine.global().micOn.load() && (playing (c, 0) || playing (c, 1)); } },
            { T ("Apágalo cuando termines de hablar"), [] (AppContext& c, Memory& m) { if (c.engine.global().micOn.load()) m["on"] = 1; return m["on"] > 0 && ! c.engine.global().micOn.load(); } } } });
    v.push_back ({ "rescate", T ("Avanzado"), T ("19. Cuando algo sale mal"), T ("Cómo salvar un choque, un corte o un silencio sin que se note."),
        T ("Pasa en todos los eventos; lo que importa es reaccionar rápido:\n\n"
           "• Dos canciones chocan (los bombos se separan): no intentes arreglarlo a mitad. Corta: crossfader de golpe a la que entra (lección 16) o eco de salida en la que sale (lección 12).\n"
           "• La canción se corta o se traba (archivo dañado): arranca ya la del otro plato y pasa el crossfader. Después, Herramientas → Salud de las canciones para revisarla. Con «Saltar las canciones dañadas», el automix las evita solo.\n"
           "• Se va la luz o se cierra el programa: TornaDJ guarda la sesión; al abrirlo, sigue. Ten siempre una canción larga y conocida en un hot cue para tapar.\n"
           "• Te equivocaste de canción: no la quites de golpe; déjala sonar 8 compases y pasa a la correcta como si fuera planeado.\n\n"
           "La regla: nunca silencio. Un silencio se nota más que una mala mezcla."),
        {
            { T ("Practica el rescate: con los dos sonando, pasa de golpe a la otra (crossfader de un lado al otro en menos de medio segundo)"), [] (AppContext& c, Memory& m) { return crossfaderCrossed (c, m, 0.5); } },
            { T ("Lee la lección y piensa qué harías en tu próximo evento si una canción se cortara"), {} } } });
    // ---------------------------------------------------------------- EXPERTO
    v.push_back ({ "oido", T ("Experto"), T ("20. Beatmatching de oído"), T ("Sin SYNC: el examen de todo DJ."),
        T ("Qué es: igualar el tempo y los golpes solo escuchando, moviendo el PITCH y empujando el plato. Es la base para mezclar cualquier música, incluso la que SYNC no entiende.\n\n"
           "Cómo se hace: en la pestaña «Entrenador de beatmatching», TornaDJ pone dos canciones con el tempo cambiado. Arranca B en un «uno» de A, escucha con los auriculares: si B se adelanta, baja su pitch; si se atrasa, súbelo. Para corregir los golpes sin tocar el tempo, usa − / + (empujón). Cuando estén encajadas 8 segundos, lo lograste.\n\n"
           "El error típico: mover mucho el pitch. Cambios pequeños, y escucha 4 compases antes de volver a tocar."),
        {
            { T ("Supera el nivel Intermedio del entrenador (pestaña de al lado)"), [] (AppContext& c, Memory&) { return c.props.getUserSettings()->getDoubleValue ("schoolBest1", 0) > 0; } } } });
    v.push_back ({ "grabar", T ("Experto"), T ("21. Graba tu primera mezcla"), T ("Escúchate después: es como más se aprende."),
        T ("Qué es: REC (arriba) graba todo lo que sale por el master en tu carpeta Música/TornaDJ Grabaciones, junto con un registro de qué sonaba en cada momento.\n\n"
           "Cómo se hace: pulsa REC, mezcla al menos 10 minutos y vuelve a pulsar REC. Luego MÚSICA ▾ → Editar grabaciones: verás cada canción y cada mezcla. Escúchala (clic en la franja de abajo de la línea de tiempo) y anota qué mezclas suenan mal: cuál chocó, cuál se oyó muy fuerte, dónde hubo un hueco.\n\n"
           "Para qué sirve: lo que en vivo no notas, grabado se oye clarísimo. Las mezclas que salieron mal se pueden arreglar ahí mismo (Arreglar esta mezcla) y exportar la sesión para compartirla."),
        {
            { T ("Pulsa REC y graba al menos un minuto mezclando"), [] (AppContext& c, Memory&) { return c.engine.isRecording() && c.engine.recordingSeconds() > 60; } } } });
    v.push_back ({ "revisar", T ("Experto"), T ("22. Revisa tu mezcla grabada"), T ("Escuchar con oído crítico y arreglar lo que salió mal."),
        T ("Qué es: el paso que separa al que pone música del DJ: escucharse y corregir.\n\n"
           "Cómo se hace: MÚSICA ▾ → Editar grabaciones, elige tu grabación. Escucha cada mezcla (las franjas naranjas): clic en la franja de abajo de la línea de tiempo para oír desde ese punto. Pregúntate en cada una: ¿entró en un «uno»? ¿chocaron los graves? ¿hubo un salto de volumen? ¿duró demasiado o muy poco? Elige una que haya salido mal y pulsa «Arreglar esta mezcla»: compara A (como estaba) y B (arreglada) con la barra espaciadora.\n\n"
           "Después: repite esa misma mezcla en vivo hasta que te salga como la arreglada."),
        {
            { T ("Abre MÚSICA ▾ → Editar grabaciones y escucha una de tus mezclas"), {} },
            { T ("Anota una cosa que vas a mejorar en tu próxima sesión"), {} } } });
    v.push_back ({ "set", T ("Experto"), T ("23. Arma un set de 30 minutos"), T ("Planear el orden: arranque, subida, pico y cierre."),
        T ("Qué es: un set es una secuencia pensada, no una lista al azar. Tiene arranque (para que la gente entre), subida, uno o dos picos y un cierre (o el paso al siguiente DJ).\n\n"
           "Cómo se hace: elige 8 a 10 canciones. Ordénalas por energía subiendo de a poco (lección 17), con tonos compatibles entre vecinas (lección 13) y BPM cercanos (no más de 6-8 % de salto, o pon un corte entre géneros). Ponlas en una LISTA (clic derecho en LISTAS → nueva) o en la cola del automix. Prepara hot cues de entrada en cada una. El Asistente DJ (AYUDA ▾) arma un borrador con una frase («30 minutos de salsa que suba poco a poco»): úsalo de punto de partida y corrígelo tú.\n\n"
           "Luego: mézclalo grabando (lección 21) y revísalo (lección 22)."),
        {
            { T ("Crea una lista nueva (clic derecho en LISTAS) con 8 a 10 canciones ordenadas por energía"), {} },
            { T ("Mezcla el set completo grabando con REC"), [] (AppContext& c, Memory&) { return c.engine.isRecording() && c.engine.recordingSeconds() > 600; } } } });
    return v;
}
/** El progreso de antes de la 5.0.18 se guardaba por número de lección («3.0»): se pasa a los ids. */
juce::String oldIdFor (int n)
{
    static const char* ids[] = { "primera", "crossfader", "sync", "graves", "cues", "eco", "armonica", "acapella", "oido", "grabar" };
    return n >= 0 && n < 10 ? juce::String (ids[n]) : juce::String();
}
} // namespace

// ================================================================================================
class SchoolWindow::Lessons : public juce::Component, public juce::ListBoxModel, private juce::Timer
{
public:
    explicit Lessons (AppContext& c) : ctx (c), all (lessons())
    {
        for (const auto& d : juce::StringArray::fromTokens (ctx.props.getUserSettings()->getValue ("schoolDone"), ",", ""))
        {
            const auto head = d.upToFirstOccurrenceOf (".", false, false);
            if (head.containsOnly ("0123456789") && head.isNotEmpty())
            {
                if (const auto id = oldIdFor (head.getIntValue()); id.isNotEmpty()) done.addIfNotAlreadyThere (id + "." + d.fromFirstOccurrenceOf (".", false, false));
            }
            else done.addIfNotAlreadyThere (d);
        }
        save();
        list.setRowHeight (38); list.setColour (juce::ListBox::backgroundColourId, colours::well);
        addAndMakeVisible (list);
        reset.setButtonText (T ("Empezar de nuevo")); reset.onClick = [this] { done.clear(); save(); memory.clear(); repaint(); list.repaint(); };
        addAndMakeVisible (reset);
        explain.setMultiLine (true); explain.setReadOnly (true); explain.setCaretVisible (false);
        explain.setScrollbarsShown (true);
        explain.setFont (uiFont (14.0f));
        explain.setColour (juce::TextEditor::backgroundColourId, colours::well);
        explain.setColour (juce::TextEditor::outlineColourId, juce::Colours::transparentBlack);
        explain.setColour (juce::TextEditor::textColourId, colours::text);
        addAndMakeVisible (explain);
        manualDone.setButtonText (T ("✔ Ya lo hice"));
        setAccent (manualDone, colours::loop);
        manualDone.onClick = [this]
        {
            const int l = list.getSelectedRow(), s = currentStep (l);
            if (s < 0) return;
            markDone (l, s);
        };
        addChildComponent (manualDone);
        list.selectRow (firstPending());
        startTimerHz (5);
        setSize (900, 620);
    }
    juce::String key (int l, int s) const { return all[(size_t) l].id + "." + juce::String (s); }
    bool stepDone (int l, int s) const { return done.contains (key (l, s)); }
    bool lessonDone (int l) const { for (int s = 0; s < (int) all[(size_t) l].steps.size(); ++s) if (! stepDone (l, s)) return false; return true; }
    int firstPending() const { for (int l = 0; l < (int) all.size(); ++l) if (! lessonDone (l)) return l; return 0; }
    int currentStep (int l) const
    {
        if (l < 0 || l >= (int) all.size()) return -1;
        for (int s = 0; s < (int) all[(size_t) l].steps.size(); ++s) if (! stepDone (l, s)) return s;
        return -1;
    }
    void save() { ctx.props.getUserSettings()->setValue ("schoolDone", done.joinIntoString (",")); }
    void markDone (int l, int s)
    {
        done.addIfNotAlreadyThere (key (l, s)); save();
        const auto& les = all[(size_t) l];
        ctx.notify (lessonDone (l) ? T ("¡Lección superada! ") + les.title : T ("✔ ") + les.steps[(size_t) s].text);
        list.repaint(); updateManualButton(); repaint();
    }
    void updateManualButton()
    {
        const int l = list.getSelectedRow(), s = currentStep (l);
        manualDone.setVisible (s >= 0 && ! all[(size_t) l].steps[(size_t) s].done);
        resized();
    }
    void timerCallback() override
    {
        const int l = list.getSelectedRow();
        const int s = currentStep (l);
        if (s < 0) return;
        const auto& st = all[(size_t) l].steps[(size_t) s];
        if (st.done && st.done (ctx, memory[l])) markDone (l, s);   // los pasos van en orden
    }
    int getNumRows() override { return (int) all.size(); }
    void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool sel) override
    {
        if (row < 0 || row >= (int) all.size()) return;
        g.fillAll (sel ? colours::panel2 : colours::well);
        const bool ok = lessonDone (row);
        g.setColour (ok ? colours::loop : colours::dim); g.setFont (uiFont (16.0f, true));
        g.drawText (ok ? T ("✔") : T ("○"), 8, 0, 24, h, juce::Justification::centred);
        g.setColour (colours::text); g.setFont (uiFont (13.5f, true));
        g.drawText (all[(size_t) row].title, 38, 2, w - 44, h / 2, juce::Justification::centredLeft, true);
        g.setColour (colours::dim); g.setFont (uiFont (11.5f));
        g.drawText (all[(size_t) row].level + T (" · ") + all[(size_t) row].intro, 38, h / 2, w - 44, h / 2 - 2, juce::Justification::centredLeft, true);
    }
    void selectedRowsChanged (int) override
    {
        const int l = list.getSelectedRow();
        explain.setText (l >= 0 && l < (int) all.size() ? all[(size_t) l].explain : juce::String(), false);
        explain.setCaretPosition (0);
        updateManualButton();
        repaint();
    }
    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        const int l = list.getSelectedRow();
        auto r = detail;
        int total = 0, ok = 0; for (int i = 0; i < (int) all.size(); ++i) { ++total; ok += lessonDone (i) ? 1 : 0; }
        g.setColour (colours::dim); g.setFont (uiFont (12.0f));
        g.drawText (T ("Progreso: ") + juce::String (ok) + T (" de ") + juce::String (total) + T (" lecciones"), r.removeFromTop (20), juce::Justification::centredLeft);
        auto bar = r.removeFromTop (8).toFloat();
        g.setColour (colours::well); g.fillRoundedRectangle (bar, 4);
        g.setColour (colours::loop); g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * ok / juce::jmax (1, total)), 4);
        if (l < 0 || l >= (int) all.size()) return;
        const auto& les = all[(size_t) l];
        g.setColour (colours::text); g.setFont (uiFont (20.0f, true));
        g.drawText (les.title, titleArea, juce::Justification::centredLeft);
        g.setColour (colours::cue); g.setFont (uiFont (13.0f, true));
        g.drawText (T ("Ahora tú (cada paso se marca solo cuando TornaDJ ve que lo hiciste):"), stepsTitle, juce::Justification::centredLeft);
        auto sr = stepsArea;
        bool current = true;
        for (int s = 0; s < (int) les.steps.size(); ++s)
        {
            auto row = sr.removeFromTop (40);
            const bool d = stepDone (l, s);
            g.setColour (d ? colours::loop : (current ? colours::cue : colours::line));
            g.fillEllipse (row.getX() + 2.0f, row.getCentreY() - 9.0f, 18.0f, 18.0f);
            g.setColour (juce::Colours::black); g.setFont (uiFont (11.0f, true));
            g.drawText (d ? T ("✔") : juce::String (s + 1), row.getX() + 2, row.getCentreY() - 9, 18, 18, juce::Justification::centred);
            g.setColour (d ? colours::dim : colours::text); g.setFont (uiFont (14.0f, ! d && current));
            g.drawFittedText (les.steps[(size_t) s].text, row.withTrimmedLeft (30).withTrimmedRight (manualDone.isVisible() && ! d && current ? 130 : 0),
                              juce::Justification::centredLeft, 2);
            if (! d && current && ! les.steps[(size_t) s].done) manualRow = row;
            if (! d) current = false;
        }
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced (12);
        auto left = r.removeFromLeft (320);
        reset.setBounds (left.removeFromBottom (30)); left.removeFromBottom (6);
        list.setBounds (left);
        r.removeFromLeft (16);
        detail = r;
        auto d = r;
        d.removeFromTop (36);
        titleArea = d.removeFromTop (30);
        const int l = list.getSelectedRow();
        const int nSteps = l >= 0 && l < (int) all.size() ? (int) all[(size_t) l].steps.size() : 2;
        stepsArea = d.removeFromBottom (nSteps * 40);
        stepsTitle = d.removeFromBottom (24);
        d.removeFromBottom (6);
        explain.setBounds (d);
        // «Ya lo hice» a la derecha del paso actual (los pasos de mirar o de pensar)
        const int s = currentStep (l);
        if (s >= 0) manualDone.setBounds (stepsArea.getRight() - 124, stepsArea.getY() + s * 40 + 6, 120, 28);
    }
private:
    AppContext& ctx;
    std::vector<Lesson> all;
    juce::StringArray done;
    std::map<int, Memory> memory;
    juce::ListBox list { "lecciones", this };
    juce::TextButton reset, manualDone;
    juce::TextEditor explain;
    juce::Rectangle<int> detail, titleArea, stepsTitle, stepsArea, manualRow;
};

// ================================================================================================
class SchoolWindow::Trainer : public juce::Component, private juce::Timer
{
public:
    explicit Trainer (AppContext& c) : ctx (c)
    {
        level.addItemList ({ T ("Novato: la misma canción, diferencia de hasta 3 %, se ve el BPM"),
                             T ("Intermedio: otra canción parecida, hasta 5 %, sin ver el BPM ni SYNC"),
                             T ("Experto: hasta 8 %, sin BPM, sin SYNC y empieza desfasada") }, 1);
        level.setSelectedItemIndex (0, juce::dontSendNotification);
        start.setButtonText (T ("Empezar el ejercicio")); setAccent (start, colours::loop);
        start.onClick = [this] { if (running) stop(); else begin(); };
        addAndMakeVisible (level); addAndMakeVisible (start);
        setSize (860, 560);
        startTimerHz (20);
    }
    ~Trainer() override { if (running) stop(); }

    void begin()
    {
        std::vector<LibEntry> pool;
        for (auto& e : ctx.library.allEntries()) if (e.analysis.bpm > 60 && e.duration > 60 && juce::File (e.path).existsAsFile()) pool.push_back (e);
        if (pool.empty())   // sin biblioteca analizada: practica con lo que haya en los platos
            for (int d = 0; d < kNumDecks; ++d)
                if (auto t = ctx.engine.getTrack (d); t != nullptr && ! t->isLive() && t->analysis.bpm > 60)
                {
                    LibEntry e; e.path = t->file.getFullPathName(); e.title = t->title; e.analysis = t->analysis; e.duration = t->durationSeconds();
                    if (std::none_of (pool.begin(), pool.end(), [&] (const LibEntry& x) { return x.path == e.path; })) pool.push_back (e);
                }
        if (pool.empty()) { ctx.notify (T ("Hace falta música analizada (con BPM) en la biblioteca")); return; }
        for (int d = 0; d < 2; ++d) ctx.engine.send (CmdType::Pause, d);
        std::mt19937 rng ((unsigned) juce::Time::currentTimeMillis());
        const auto a = pool[std::uniform_int_distribution<size_t> (0, pool.size() - 1) (rng)];
        auto b = a;
        lvl = level.getSelectedItemIndex();
        if (lvl > 0)
        {
            std::vector<LibEntry> near;
            for (auto& e : pool) if (e.path != a.path && std::abs (e.analysis.bpm / a.analysis.bpm - 1.0) < 0.06) near.push_back (e);
            if (! near.empty()) b = near[std::uniform_int_distribution<size_t> (0, near.size() - 1) (rng)];
        }
        const double range = lvl == 0 ? 3.0 : (lvl == 1 ? 5.0 : 8.0);
        offset = std::uniform_real_distribution<double> (1.0, range) (rng) * (rng() % 2 ? 1 : -1);
        pathA = a.path; pathB = b.path;
        ctx.hideBpm = lvl > 0;
        ctx.noSync = lvl > 0;
        ctx.engine.global().syncDisabled.store (lvl > 0);
        loadsSent = false;   // se cargan en cuanto los dos platos estén parados (ver timerCallback)
        running = true; prepared = false; won = false; lockSeconds = 0;
        startedAt = juce::Time::getMillisecondCounterHiRes() * 0.001;
        start.setButtonText (T ("Terminar"));
        message = T ("Cargando las canciones…");
    }

    void stop()
    {
        running = false;
        ctx.hideBpm = false; ctx.noSync = false; ctx.engine.global().syncDisabled.store (false);
        start.setButtonText (T ("Empezar el ejercicio"));
    }

    void timerCallback() override
    {
        if (! running) { repaint(); return; }
        auto& e = ctx.engine;
        auto ta = e.getTrack (0), tb = e.getTrack (1);
        if (! loadsSent)
        {
            if (e.state (0).playing.load() || e.state (1).playing.load()) return;
            ctx.loadFile (0, juce::File (pathA));
            ctx.loadFile (1, juce::File (pathB));
            loadsSent = true;
            return;
        }
        if (! prepared)
        {
            if (ta == nullptr || tb == nullptr || ta->file.getFullPathName() != pathA || tb->file.getFullPathName() != pathB) return;
            // A suena a su tempo; B queda lista, con el tempo cambiado, en su primer golpe
            e.params (0).pitch.store (0.0f); e.params (0).pitchRange.store (16.0f);
            e.params (1).pitchRange.store (16.0f);
            const double target = ta->analysis.bpm / juce::jmax (1.0, tb->analysis.bpm);
            double r = target; if (r > 1.5) r *= 0.5; else if (r < 0.67) r *= 2.0;
            e.params (1).pitch.store ((float) juce::jlimit (-16.0, 16.0, (r - 1.0) * 100.0 + offset));
            e.send (CmdType::Seek, 1, tb->analysis.firstBeat + (lvl == 2 ? 0.37 * 60.0 / tb->analysis.bpm : 0.0));
            e.global().crossfader.store (0.5f);
            e.send (CmdType::Play, 0);
            prepared = true;
            message = T ("El plato A ya suena. Arranca B en un golpe, escucha y ajusta su PITCH (y empújalo con − / +) hasta que los golpes caigan juntos.");
            return;
        }
        auto& sa = e.state (0); auto& sb = e.state (1);
        const double ea = sa.bpm.load() * sa.tempo.load(), eb = sb.bpm.load() * sb.tempo.load();
        tempoErr = ea > 0 && eb > 0 ? (eb - ea) / ea * 100.0 : 0.0;
        for (double k : { 0.5, 2.0 }) if (ea > 0 && eb > 0 && std::abs (eb * k - ea) / ea * 100.0 < std::abs (tempoErr)) tempoErr = (eb * k - ea) / ea * 100.0;
        phaseMs = 0;
        const bool both = sa.playing.load() && sb.playing.load();
        if (both && sa.bpm.load() > 0 && sb.bpm.load() > 0)
        {
            const double pa = (sa.position.load() - sa.firstBeat.load()) * sa.bpm.load() / 60.0;
            const double pb = (sb.position.load() - sb.firstBeat.load()) * sb.bpm.load() / 60.0;
            double d = (pb - std::floor (pb)) - (pa - std::floor (pa));
            if (d > 0.5) d -= 1.0; if (d < -0.5) d += 1.0;
            phaseMs = d * 60000.0 / juce::jmax (1.0, ea);
        }
        const bool locked = both && std::abs (tempoErr) < 0.15 && std::abs (phaseMs) < 25.0;
        lockSeconds = locked ? lockSeconds + 0.05 : juce::jmax (0.0, lockSeconds - 0.15);
        if (! won && lockSeconds >= 8.0)
        {
            won = true;
            const double secs = juce::Time::getMillisecondCounterHiRes() * 0.001 - startedAt;
            auto* p = ctx.props.getUserSettings();
            const auto key = "schoolBest" + juce::String (lvl);
            const double best = p->getDoubleValue (key, 0);
            if (best <= 0 || secs < best) p->setValue (key, secs);
            message = T ("¡Lo lograste! Encajadas durante 8 segundos. Tiempo: ") + juce::String ((int) secs) + T (" s")
                      + (best > 0 && secs >= best ? T (" (tu récord: ") + juce::String ((int) best) + " s)" : T (" · ¡nuevo récord!"));
            ctx.notify (T ("Escuela DJ: ") + message);
            stop();
        }
        else if (! won)
            message = ! sb.playing.load() ? T ("Arranca el plato B justo en un golpe del A.")
                    : std::abs (tempoErr) >= 0.15 ? (tempoErr > 0 ? T ("B va más RÁPIDO que A: baja su pitch.") : T ("B va más LENTO que A: sube su pitch."))
                    : std::abs (phaseMs) >= 25.0 ? (phaseMs > 0 ? T ("Mismo tempo, pero B va ADELANTADO: frénalo un momento con −.") : T ("Mismo tempo, pero B va ATRASADO: empújalo con +."))
                    : T ("¡Encajadas! Mantenlas así…");
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        auto r = getLocalBounds().reduced (16).withTrimmedTop (84);
        g.setColour (colours::text); g.setFont (uiFont (16.0f, true));
        g.drawFittedText (message.isNotEmpty() ? message : T ("Elige un nivel y pulsa «Empezar». TornaDJ pone una canción en A y otra en B con el tempo cambiado: tu trabajo es igualarlas de oído."),
                          r.removeFromTop (54), juce::Justification::topLeft, 3);
        r.removeFromTop (10);
        auto meter = [&] (const juce::String& label, double v, double scale, const juce::String& unit, bool good)
        {
            auto a = r.removeFromTop (70);
            g.setColour (colours::dim); g.setFont (uiFont (12.0f)); g.drawText (label, a.removeFromTop (18), juce::Justification::centredLeft);
            auto bar = a.removeFromTop (22).toFloat();
            g.setColour (colours::well); g.fillRoundedRectangle (bar, 4);
            g.setColour (colours::loop.withAlpha (0.25f)); g.fillRect (bar.getCentreX() - bar.getWidth() * 0.06f, bar.getY(), bar.getWidth() * 0.12f, bar.getHeight());
            const float x = bar.getCentreX() + (float) juce::jlimit (-1.0, 1.0, v / scale) * bar.getWidth() * 0.5f;
            g.setColour (good ? colours::loop : colours::cue); g.fillRoundedRectangle (x - 5, bar.getY() - 3, 10, bar.getHeight() + 6, 3);
            g.setColour (colours::text); g.setFont (uiFont (12.0f, true));
            g.drawText (juce::String (v, unit == "ms" ? 0 : 2) + " " + unit, a.removeFromTop (20), juce::Justification::centred);
        };
        meter (T ("Tempo de B respecto a A (al centro = igual)"), running && prepared ? tempoErr : 0.0, 3.0, "%", std::abs (tempoErr) < 0.15);
        meter (T ("Golpes de B respecto a A (al centro = juntos)"), running && prepared ? phaseMs : 0.0, 150.0, "ms", std::abs (phaseMs) < 25.0);
        auto lockBar = r.removeFromTop (30).toFloat();
        g.setColour (colours::well); g.fillRoundedRectangle (lockBar, 4);
        g.setColour (colours::loop); g.fillRoundedRectangle (lockBar.withWidth (lockBar.getWidth() * (float) juce::jlimit (0.0, 1.0, lockSeconds / 8.0)), 4);
        g.setColour (colours::text); g.setFont (uiFont (12.0f, true));
        g.drawText (T ("Encajadas: ") + juce::String (lockSeconds, 1) + T (" de 8 s"), lockBar, juce::Justification::centred);
        r.removeFromTop (14);
        auto* p = ctx.props.getUserSettings();
        g.setColour (colours::dim); g.setFont (uiFont (12.0f));
        juce::String rec = T ("Récords:  ");
        const char* names[] = { "Novato", "Intermedio", "Experto" };
        for (int i = 0; i < 3; ++i) { const double b = p->getDoubleValue ("schoolBest" + juce::String (i), 0); rec << T (names[i]) << ": " << (b > 0 ? juce::String ((int) b) + " s" : T ("—")) << "    "; }
        g.drawText (rec, r.removeFromTop (20), juce::Justification::centredLeft);
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced (16);
        auto top = r.removeFromTop (30);
        start.setBounds (top.removeFromRight (200)); top.removeFromRight (8);
        level.setBounds (top);
    }
private:
    AppContext& ctx;
    juce::ComboBox level;
    juce::TextButton start;
    bool running = false, prepared = false, won = false, loadsSent = false;
    int lvl = 0;
    double offset = 0, tempoErr = 0, phaseMs = 0, lockSeconds = 0, startedAt = 0;
    juce::String pathA, pathB, message;
};

SchoolWindow::SchoolWindow (AppContext& c)
    : juce::DocumentWindow (T ("TornaDJ · Escuela DJ"), colours::panel, juce::DocumentWindow::allButtons), ctx (c)
{
    setUsingNativeTitleBar (true);
    auto* tabs = new juce::TabbedComponent (juce::TabbedButtonBar::TabsAtTop);
    tabs->setTabBarDepth (32);
    tabs->addTab (T ("Lecciones"), colours::panel, new Lessons (c), true);
    tabs->addTab (T ("Entrenador de beatmatching"), colours::panel, new Trainer (c), true);
    tabs->setSize (880, 600);
    if (juce::SystemStats::getEnvironmentVariable ("TORNADJ_DEMO_SCHOOL", {}) == "trainer")   // solo para capturas de la documentación
    {
        tabs->setCurrentTabIndex (1);
        if (auto* t = dynamic_cast<Trainer*> (tabs->getTabContentComponent (1))) t->begin();
    }
    setContentOwned (tabs, true);
    setResizable (true, false);
    centreWithSize (getWidth(), getHeight()); setupToolWindow (*this);
}

SchoolWindow::~SchoolWindow() { ctx.hideBpm = false; ctx.noSync = false; ctx.engine.global().syncDisabled.store (false); }
} // namespace torna
