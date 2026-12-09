// TornaDJ — biblioteca de curvas de ecualización por género («Sonido parejo»). Cada canción se compara con la
// curva de su género (no con el promedio de toda la colección): un reguetón con el reguetón, un bolero con el
// bolero. Hay curvas automáticas (aprendidas de tu propia biblioteca) y curvas tuyas (creadas con canciones de
// referencia que te gustan, retocables a mano, con versiones anteriores, para exportar y compartir).
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "Library.h"
#include "engine/ToneEq.h"
#include <map>
#include <set>
#include <vector>

namespace torna::eqcurves
{
struct Curve
{
    juce::String id;             // «auto:salsa» o «user:…»
    juce::String name;           // lo que ve el usuario
    juce::StringArray genres;    // grupos de género a los que se aplica (normalizados)
    tone::Bands target {};       // balance objetivo (dB por octava, relativo a los medios)
    tone::Bands offset {};       // retoques a mano (dB)
    int songs = 0;               // con cuántas canciones se hizo
    bool automatic = false;
    juce::String references;     // con qué canciones se hizo (para documentarla)
    juce::int64 modified = 0;
    struct Version { juce::int64 when = 0; tone::Bands target {}, offset {}; int songs = 0; };
    std::vector<Version> history; // versiones anteriores (la más reciente al final)

    juce::var toVar() const;
    static Curve fromVar (const juce::var& v);
};

class Book
{
public:
    explicit Book (Library& lib);
    void load();
    void save() const;
    static juce::File file();

    tone::Settings settings;
    /** Canciones mínimas para que un género tenga curva automática (con menos, se usa la general). */
    int minSongs = 6;

    std::vector<Curve>& userCurves() { return user; }
    const std::vector<Curve>& automaticCurves() const { return autos; }
    /** Recalcula las curvas automáticas con la biblioteca (rápido: solo lee lo ya medido). */
    void rebuildAutomatic();
    /** Curva que le toca a una canción: la tuya de su género, si no la automática, si no la general. */
    Curve curveFor (const LibEntry& e) const;
    /** Corrección (dB por banda) para una canción ya medida. Plana si está excluida o sin medir. */
    tone::Bands correctionFor (const LibEntry& e, juce::String* curveName = nullptr) const;

    bool isExcluded (const juce::String& path) const { return excluded.count (path) > 0; }
    void setExcluded (const juce::String& path, bool ex);

    /** Crea una curva tuya con canciones de referencia (las que suenan como te gusta). */
    Curve& createFromSongs (const juce::String& name, const juce::StringArray& genres, const std::vector<LibEntry>& songs);
    /** Suma más canciones de referencia a una curva (se promedian con las que ya tenía). */
    bool addSongs (const juce::String& id, const std::vector<LibEntry>& songs);
    Curve* find (const juce::String& id);
    /** Guarda la versión actual en el historial antes de cambiarla. */
    static void snapshot (Curve& c);
    bool remove (const juce::String& id);

    static juce::String genreTitle (const juce::String& group);
    /** Retoques a mano de una curva automática (se guardan aparte: la curva se recalcula con la biblioteca). */
    void setAutoOffset (const juce::String& id, const tone::Bands& offset);

private:
    std::map<juce::String, tone::Bands> autoOffsets;
    Library& library;
    std::vector<Curve> user, autos;
    std::set<juce::String> excluded;
    Curve general;
};
} // namespace torna::eqcurves
