// TornaDJ — control por voz: qué significa cada frase
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "VoiceCommands.h"

namespace torna::voice
{
namespace
{
juce::String U (const char* s) { return juce::String::fromUTF8 (s); }

bool hasAny (const juce::String& t, std::initializer_list<const char*> words)
{
    for (auto* w : words)
    {
        const juce::String ww (w);
        // palabra o frase completa (no «pausado» dentro de «pa»)
        const auto padded = " " + t + " ";
        if (padded.contains (" " + ww + " ")) return true;
    }
    return false;
}

const char* kPads[] = { "bocina", "sirena", "laser", "impacto", "palmas", "bombo", "subida", "rebobinado" };
} // namespace

juce::String normalize (const juce::String& s)
{
    juce::String out;
    const auto lower = s.toLowerCase();
    for (auto ptr = lower.getCharPointer(); ! ptr.isEmpty(); ++ptr)
    {
        juce::juce_wchar c = *ptr;
        switch (c)
        {
            case 0xe1: case 0xe0: case 0xe4: case 0xe2: c = 'a'; break;
            case 0xe9: case 0xe8: case 0xeb: case 0xea: c = 'e'; break;
            case 0xed: case 0xec: case 0xef: case 0xee: c = 'i'; break;
            case 0xf3: case 0xf2: case 0xf6: case 0xf4: c = 'o'; break;
            case 0xfa: case 0xf9: case 0xfc: case 0xfb: c = 'u'; break;
            case 0xf1: c = 'n'; break;
            default: break;
        }
        out += juce::CharacterFunctions::isLetterOrDigit (c) ? juce::String::charToString (c) : juce::String (" ");
    }
    while (out.contains ("  ")) out = out.replace ("  ", " ");
    return out.trim();
}

Command parse (const juce::String& text, const juce::String& wakeWord, bool requireWake)
{
    Command c;
    auto t = normalize (text);
    const auto wake = normalize (wakeWord.isEmpty() ? juce::String ("torna") : wakeWord);
    // el reconocedor a veces oye «torna» como «tornar», «torne» o «tórnalo»
    juce::StringArray wakes { wake, wake + "r", wake + "s", wake + " dj", wake + "dj", wake + "do" };
    if (wake == "torna") wakes.addArray ({ "torne", "tornar", "tornado", "tornen", "torno" });
    int at = -1; int len = 0;
    for (auto& w : wakes)
    {
        const auto padded = " " + t + " ";
        const int i = padded.indexOf (" " + w + " ");
        if (i >= 0 && (at < 0 || i < at || (i == at && w.length() > len))) { at = i; len = w.length(); }
    }
    if (at >= 0) t = (" " + t + " ").substring (at + len + 1).trim();
    else if (requireWake) return c;
    c.heard = t;
    if (t.isEmpty()) return c;

    // el orden importa: lo más específico primero
    if (hasAny (t, { "ayuda", "que puedo decir", "que entiendes" })) { c.kind = Command::Help; return c; }
    if (hasAny (t, { "deja de grabar", "para de grabar", "para la grabacion", "deten la grabacion", "termina la grabacion" })) { c.kind = Command::RecordStop; return c; }
    if (hasAny (t, { "graba", "grabar", "empieza a grabar", "a grabar" })) { c.kind = Command::RecordStart; return c; }
    if (hasAny (t, { "mas energia", "sube la energia", "mas movida", "mas prendida", "a tope", "mas fiesta" })) { c.kind = Command::MoreEnergy; return c; }
    if (hasAny (t, { "menos energia", "baja la energia", "mas tranquila", "mas suave", "algo suave", "mas calmada" })) { c.kind = Command::LessEnergy; return c; }
    if (hasAny (t, { "misma energia", "manten la energia", "mantener la energia", "igual" })) { c.kind = Command::KeepEnergy; return c; }
    if (t.contains ("automix") || t.contains ("auto mix") || t.contains ("mezcla automatica"))
    {
        c.kind = hasAny (t, { "apaga", "desactiva", "quita", "para", "deten", "detener", "apagar", "desactivar" }) ? Command::AutomixOff : Command::AutomixOn;
        return c;
    }
    if (t.contains ("microfono"))
    {
        c.kind = hasAny (t, { "apaga", "cierra", "desactiva", "quita", "silencia" }) ? Command::MicOff : Command::MicOn;
        return c;
    }
    if (hasAny (t, { "mezcla ahora", "mezcla ya", "mezcla" })) { c.kind = Command::MixNow; return c; }
    if (hasAny (t, { "siguiente", "siguiente cancion", "la siguiente", "pasa", "pasala", "otra cancion", "cambia la cancion", "cambiala", "salta" }))
    { c.kind = Command::Next; return c; }
    if (hasAny (t, { "sube el volumen", "mas volumen", "subele", "sube", "mas duro", "mas fuerte" })) { c.kind = Command::VolumeUp; return c; }
    if (hasAny (t, { "baja el volumen", "menos volumen", "bajale", "baja", "mas pasito", "mas bajo", "mas despacio" })) { c.kind = Command::VolumeDown; return c; }
    if (hasAny (t, { "que suena", "que cancion es", "que esta sonando", "como se llama" })) { c.kind = Command::WhatsPlaying; return c; }
    for (auto* p : kPads)
        if (hasAny (t, { p })) { c.kind = Command::Sampler; c.arg = p; return c; }
    if (t.startsWith ("jingle") || t.startsWith ("cuna") || t.startsWith ("pon el jingle") || t.startsWith ("pon la cuna"))
    {
        c.kind = Command::Jingle;
        c.arg = t.fromFirstOccurrenceOf (t.contains ("jingle") ? "jingle" : "cuna", false, false).trim();
        return c;
    }
    for (auto lead : { "pon la cancion ", "pon el tema ", "pon la de ", "ponme ", "pon ", "reproduce la cancion ", "quiero escuchar ", "toca " })
        if (t.startsWith (lead) && t.length() > juce::String (lead).length() + 1)
        {
            c.kind = Command::PlaySong;
            c.arg = t.substring (juce::String (lead).length()).trim();
            return c;
        }
    if (hasAny (t, { "pausa", "pausar", "para", "para la musica", "deten", "detente", "silencio", "stop", "alto" })) { c.kind = Command::Pause; return c; }
    if (hasAny (t, { "play", "dale", "reproduce", "sigue", "continua", "arranca", "suena", "musica" })) { c.kind = Command::Play; return c; }
    return c;
}

juce::String describe (const Command& c)
{
    switch (c.kind)
    {
        case Command::Next:         return U ("siguiente canción");
        case Command::MixNow:       return U ("mezclar ahora");
        case Command::Play:         return U ("reproducir");
        case Command::Pause:        return U ("pausa");
        case Command::VolumeUp:     return U ("subir el volumen");
        case Command::VolumeDown:   return U ("bajar el volumen");
        case Command::AutomixOn:    return U ("activar el automix");
        case Command::AutomixOff:   return U ("desactivar el automix");
        case Command::PlaySong:     return U ("poner «") + c.arg + U ("»");
        case Command::MoreEnergy:   return U ("más energía");
        case Command::LessEnergy:   return U ("menos energía");
        case Command::KeepEnergy:   return U ("mantener la energía");
        case Command::RecordStart:  return U ("empezar a grabar");
        case Command::RecordStop:   return U ("dejar de grabar");
        case Command::WhatsPlaying: return U ("qué suena");
        case Command::Jingle:       return U ("jingle ") + c.arg;
        case Command::MicOn:        return U ("abrir el micrófono");
        case Command::MicOff:       return U ("cerrar el micrófono");
        case Command::Sampler:      return U ("sonido «") + c.arg + U ("»");
        case Command::Help:         return U ("ayuda");
        default:                    return {};
    }
}

juce::StringArray examples()
{
    return { U ("«Torna, siguiente» · «Torna, pasa la canción»"),
             U ("«Torna, mezcla ahora»"),
             U ("«Torna, pausa» · «Torna, dale play»"),
             U ("«Torna, sube el volumen» · «Torna, bájale»"),
             U ("«Torna, activa el automix» · «Torna, apaga el automix»"),
             U ("«Torna, pon La Gota Fría» (busca en tu biblioteca y la pone de siguiente)"),
             U ("«Torna, más energía» · «Torna, algo más suave» · «Torna, misma energía»"),
             U ("«Torna, graba» · «Torna, deja de grabar»"),
             U ("«Torna, ¿qué suena?»"),
             U ("«Torna, sirena» · «Torna, bocina» (sonidos del sampler)"),
             U ("«Torna, jingle bienvenida»"),
             U ("«Torna, abre el micrófono» · «Torna, cierra el micrófono»") };
}

void Resampler16k::process (const float* in, int n, juce::MemoryOutputStream& out)
{
    // filtro paso bajo sencillo (≈ 7 kHz) y diezmado con interpolación lineal
    const float a = (float) juce::jlimit (0.05, 1.0, 1.0 - std::exp (-2.0 * juce::MathConstants<double>::pi * 7000.0 / (16000.0 * ratio)));
    for (int i = 0; i < n; ++i)
    {
        const float prev = lp;
        lp += (in[i] - lp) * a;
        phase += 1.0;
        while (phase >= ratio)
        {
            phase -= ratio;
            const float f = (float) (1.0 - phase);           // posición entre prev y lp
            const float v = juce::jlimit (-1.0f, 1.0f, prev + (lp - prev) * juce::jlimit (0.0f, 1.0f, f));
            out.writeShort ((short) std::lround (v * 32767.0f));
        }
    }
    juce::ignoreUnused (last);
}
} // namespace torna::voice
