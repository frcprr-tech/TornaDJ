// TornaDJ — asistente para armar sets a partir de una frase
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SetPlanner.h"
#include "../net/Http.h"
#include "../engine/Analyzer.h"
#include <random>
#include <set>
#include <map>

namespace torna::setplan
{
namespace
{
juce::String U (const char* s) { return juce::String::fromUTF8 (s); }

struct GenreAlias { const char* canonical; std::initializer_list<const char*> words; };
const GenreAlias kGenres[] = {
    { "reggaeton", { "reggaeton", "regueton", "reguetón", "reggaetón", "perreo", "urbano" } },
    { "salsa", { "salsa", "salsa brava", "salsa romantica" } },
    { "merengue", { "merengue" } }, { "bachata", { "bachata" } }, { "vallenato", { "vallenato", "vallenatos" } },
    { "cumbia", { "cumbia", "cumbias" } }, { "champeta", { "champeta" } }, { "tropical", { "tropical", "tropicales", "crossover" } },
    { "rock", { "rock", "rock en español" } }, { "pop", { "pop" } }, { "electronica", { "electronica", "electrónica", "electro", "house", "techno", "edm" } },
    { "balada", { "balada", "baladas", "romantica", "romántica", "romanticas" } }, { "ranchera", { "ranchera", "rancheras", "mariachi" } },
    { "popular", { "popular", "musica popular", "carrilera" } }, { "despecho", { "despecho" } }, { "hip hop", { "hip hop", "rap" } },
    { "jazz", { "jazz" } }, { "clasica", { "clasica", "clásica" } }, { "son", { "son cubano" } }, { "kpop", { "k-pop", "kpop" } },
    { "dembow", { "dembow" } }, { "trap", { "trap" } }, { "disco", { "disco", "ochentera", "ochenteras" } } };

/** Las variantes de cada género ya normalizadas (se calculan una vez: antes se normalizaban de nuevo
    para cada canción de la biblioteca y el asistente congelaba la ventana más de 10 s en Windows). */
struct NormGenre { juce::String canonical; juce::StringArray words; };
const std::vector<NormGenre>& normGenres()
{
    static const std::vector<NormGenre> v = []
    {
        std::vector<NormGenre> out;
        for (auto& a : kGenres)
        {
            NormGenre n; n.canonical = a.canonical;
            for (auto* w : a.words) n.words.add (normalize (juce::String::fromUTF8 (w)));
            out.push_back (n);
        }
        return out;
    }();
    return v;
}

juce::String canonicalGenre (const juce::String& g)
{
    const auto n = normalize (g);
    for (auto& a : normGenres())
        for (auto& w : a.words)
            if (n == w) return a.canonical;
    return n;
}

} // namespace

juce::String genreGroup (const juce::String& genre) { return canonicalGenre (genre); }

namespace
{
bool genreMatches (const LibEntry& e, const juce::StringArray& wanted)
{
    if (wanted.isEmpty()) return true;
    const auto g = normalize (e.genre);
    const auto cg = canonicalGenre (e.genre);
    for (auto& w : wanted)
    {
        const auto cw = canonicalGenre (w);
        if (cg == cw || (cw.length() >= 4 && g.contains (cw))) return true;
        for (auto& a : normGenres())
            if (cw == a.canonical)
                for (auto& word : a.words)
                    if (g.contains (word)) return true;
    }
    return false;
}

float energyOf (const LibEntry& e)
{
    return e.analysis.energy > 0 ? e.analysis.energy : analyzer::estimateEnergy (e.analysis.bpm, e.analysis.gainDb);
}

int camelotDistance (int a, int b)
{
    if (a < 0 || b < 0) return 1;
    auto camelot = [] (int k) { const bool minor = k >= 12; const int pc = k % 12; const int major = minor ? (pc + 3) % 12 : pc; return std::pair<int, bool> { ((major * 7) % 12 + 7) % 12, minor }; };
    const auto [na, ma] = camelot (a); const auto [nb, mb] = camelot (b);
    int d = std::abs (na - nb); d = std::min (d, 12 - d);
    return d + (ma != mb ? (d == 0 ? 0 : 1) : 0);
}

// palabras de una frase
bool has (const juce::String& t, std::initializer_list<const char*> words)
{
    const auto padded = " " + t + " ";
    for (auto* w : words) if (padded.contains (" " + normalize (juce::String::fromUTF8 (w)) + " ")) return true;
    return false;
}
} // namespace

juce::String normalize (const juce::String& s)
{
    // sin crear una cadena por letra (era lo que más tardaba) y con memoria: los géneros se repiten mucho
    static thread_local std::map<juce::String, juce::String> memo;
    const bool remember = s.length() <= 80;   // géneros y artistas (los textos largos casi nunca se repiten)
    if (remember) if (auto it = memo.find (s); it != memo.end()) return it->second;
    std::vector<juce::juce_wchar> buf;
    buf.reserve ((size_t) s.length() + 1);
    bool space = true;   // no empieza con espacio
    for (auto p = s.getCharPointer(); ! p.isEmpty(); ++p)
    {
        juce::juce_wchar c = juce::CharacterFunctions::toLowerCase (*p);
        switch (c)
        {
            case 0xe1: case 0xe0: case 0xe4: c = 'a'; break;
            case 0xe9: case 0xe8: case 0xeb: c = 'e'; break;
            case 0xed: case 0xec: case 0xef: c = 'i'; break;
            case 0xf3: case 0xf2: case 0xf6: c = 'o'; break;
            case 0xfa: case 0xf9: case 0xfc: c = 'u'; break;
            case 0xf1: c = 'n'; break;
            default: break;
        }
        if (juce::CharacterFunctions::isLetterOrDigit (c)) { buf.push_back (c); space = false; }
        else if (! space) { buf.push_back (' '); space = true; }
    }
    while (! buf.empty() && buf.back() == ' ') buf.pop_back();
    buf.push_back (0);
    juce::String out (juce::CharPointer_UTF32 (buf.data()));
    if (remember)
    {
        if (memo.size() > 20000) memo.clear();
        memo[s] = out;
    }
    return out;
}

// ------------------------------------------------------------------------------------------------
Plan parseSpanish (const juce::String& request, const juce::StringArray& libraryGenres)
{
    Plan plan;
    plan.source = U ("intérprete propio");
    const auto t = normalize (request);
    plan.title = request.trim().substring (0, 60);
    // duración total
    double total = 60;
    {
        const auto toks = juce::StringArray::fromTokens (t, " ", "");
        auto num = [] (const juce::String& w) -> double
        {
            static const char* words[] = { "una", "dos", "tres", "cuatro", "cinco", "seis" };
            for (int i = 0; i < 6; ++i) if (w == words[i]) return i + 1;
            if (w == "un") return 1;
            return w.containsOnly ("0123456789") ? w.getDoubleValue() : 0.0;
        };
        for (int i = 0; i + 1 < toks.size(); ++i)
        {
            const double v = num (toks[i]);
            if (v <= 0) continue;
            if (toks[i + 1].startsWith ("hora")) { total = v * 60 + (i + 3 < toks.size() && toks[i + 2] == "y" && toks[i + 3] == "media" ? 30 : 0); break; }
            if (toks[i + 1].startsWith ("minuto")) { total = v; break; }
        }
        if (t.contains ("media hora") && ! t.contains ("hora y media")) total = 30;
    }
    // exclusiones: «nada de X», «sin X», «no quiero X», «que no suene X»
    for (auto lead : { "nada de ", "sin ", "no quiero ", "que no suene ", "nada que sea ", "evita " })
    {
        int from = 0;
        while ((from = (" " + t + " ").indexOf (from, juce::String (" ") + lead)) >= 0)
        {
            const auto rest = (" " + t + " ").substring (from + 1 + (int) strlen (lead)).trim();
            const auto word = rest.upToFirstOccurrenceOf (" ", false, false);
            if (word.length() > 2 && word != "parar" && word != "pausa") plan.exclude.addIfNotAlreadyThere (canonicalGenre (word));
            from += 1;
        }
    }
    // tipo de evento: curva de energía de base
    float e0 = 4.5f, e1 = 6.5f;
    if (has (t, { "boda", "matrimonio", "quince", "quinceanera", "cumpleanos", "fiesta", "rumba", "parranda", "farra" })) { e0 = 4.0f; e1 = 8.0f; }
    if (has (t, { "cena", "coctel", "almuerzo", "relajar", "relajada", "estudiar", "trabajar", "tranquila", "chill", "lounge", "spa" })) { e0 = 2.5f; e1 = 4.0f; }
    if (has (t, { "gimnasio", "gym", "ejercicio", "entrenar", "correr", "spinning", "zumba" })) { e0 = 7.0f; e1 = 9.0f; }
    if (has (t, { "a tope", "prendida", "full", "fiesta brava" })) e1 = 9.0f;
    // tramos: «…, luego …», «después», «más tarde», «al final», «a las 11»
    auto pieces = juce::StringArray::fromTokens (t.replace (" despues ", " | ").replace (" luego ", " | ").replace (" mas tarde ", " | ")
                                                  .replace (" al final ", " | al final ").replace (" a las ", " | a las ").replace (" y cierra ", " | cierra ")
                                                  .replace (" para cerrar ", " | cierra "), "|", "");
    pieces.trim(); pieces.removeEmptyStrings();
    if (pieces.isEmpty()) pieces.add (t);
    // géneros mencionados en cada tramo (también los que solo existen en tu biblioteca)
    juce::StringArray known;
    for (auto& a : kGenres) for (auto* w : a.words) known.add (normalize (juce::String::fromUTF8 (w)));
    for (auto& g : libraryGenres) known.addIfNotAlreadyThere (normalize (g));
    const int n = pieces.size();
    for (int i = 0; i < n; ++i)
    {
        Segment s;
        const auto& p = pieces[i];
        s.label = p.substring (0, 40);
        for (auto& g : known)
            if (g.length() >= 3 && (" " + p + " ").contains (" " + g + " ") && ! plan.exclude.contains (canonicalGenre (g)))
            {
                // si está precedido de «sin»/«nada de» ya es exclusión
                const int at = (" " + p + " ").indexOf (" " + g + " ");
                const auto before = (" " + p + " ").substring (juce::jmax (0, at - 9), at);
                if (before.contains ("sin") || before.contains ("nada de") || before.contains ("no ")) continue;
                s.genres.addIfNotAlreadyThere (canonicalGenre (g));
            }
        // energía del tramo: la curva base repartida, con ajustes por palabras
        const float a = e0 + (e1 - e0) * (float) i / (float) n, b = e0 + (e1 - e0) * (float) (i + 1) / (float) n;
        s.energyFrom = a; s.energyTo = b;
        if (has (p, { "sube", "subir", "prende", "prender", "arriba", "a tope", "duro", "bailable", "bailar" })) { s.energyFrom = juce::jmax (s.energyFrom, 5.5f); s.energyTo = juce::jmax (s.energyTo, 8.0f); }
        if (has (p, { "suave", "tranquilo", "tranquila", "calmado", "suavecito", "bajito", "relajado" })) { s.energyFrom = juce::jmin (s.energyFrom, 3.0f); s.energyTo = juce::jmin (s.energyTo, 4.5f); }
        if (has (p, { "cierra", "cerrar", "termina", "final" }) && has (p, { "suave", "tranquilo", "romantico", "lento", "baladas" })) { s.energyFrom = 5.0f; s.energyTo = 3.0f; }
        if (has (p, { "lento", "lentos", "romantico", "romantica" })) { s.energyFrom = juce::jmin (s.energyFrom, 3.5f); s.energyTo = juce::jmin (s.energyTo, 4.0f); }
        // décadas
        for (auto [w, y] : { std::pair<const char*, int> { "70", 1970 }, { "setenta", 1970 }, { "80", 1980 }, { "ochenta", 1980 }, { "ochenteras", 1980 },
                             { "90", 1990 }, { "noventa", 1990 }, { "2000", 2000 }, { "dosmil", 2000 } })
            if (has (p, { w }) && (p.contains ("los " + juce::String (w)) || p.contains ("de los") || p.contains ("anos"))) { plan.yearFrom = y; plan.yearTo = y + 9; }
        s.minutes = -1;   // se reparte al final
        // duración propia del tramo solo con «… de»: «media hora de salsa», «20 minutos de cumbia», «1 hora de baladas»
        if (n > 1)
        {
            const auto toks = juce::StringArray::fromTokens (p, " ", "");
            for (int k = 0; k + 2 < toks.size(); ++k)
                if (toks[k].containsOnly ("0123456789") && toks[k + 2] == "de")
                {
                    if (toks[k + 1].startsWith ("minuto")) s.minutes = toks[k].getDoubleValue();
                    if (toks[k + 1].startsWith ("hora")) s.minutes = toks[k].getDoubleValue() * 60;
                }
            if (p.contains ("media hora de")) s.minutes = 30;
        }
        plan.segments.push_back (s);
    }
    // lo que no tiene duración propia se reparte el tiempo que queda
    double fixed = 0; int open = 0;
    for (auto& s : plan.segments) { if (s.minutes > 0) fixed += s.minutes; else ++open; }
    const double rest = juce::jmax (open > 0 ? 10.0 * open : 0.0, total - fixed);
    for (auto& s : plan.segments) if (s.minutes <= 0) s.minutes = rest / juce::jmax (1, open);
    return plan;
}

juce::String promptFor (const juce::String& request, const juce::StringArray& genres)
{
    juce::String p;
    p << U ("Eres el asistente de un DJ. Convierte el pedido en un plan de set en JSON. NO nombres canciones: TornaDJ las elige de la biblioteca.\n")
      << U ("Responde SOLO con JSON así: {\"titulo\":\"…\",\"segmentos\":[{\"minutos\":30,\"energia_inicio\":3,\"energia_fin\":5,\"generos\":[\"salsa\"],\"bpm_min\":0,\"bpm_max\":0,\"nota\":\"cena\"}],")
      << U ("\"excluir\":[\"despecho\"],\"artistas\":[],\"anio_desde\":0,\"anio_hasta\":0}\n")
      << U ("La energía va de 1 (muy suave) a 10 (a tope). Usa solo géneros de esta lista (escritos igual): ") << genres.joinIntoString (", ") << "\n"
      << U ("Pedido: ") << request;
    return p;
}

Plan fromJson (const juce::var& v)
{
    Plan plan;
    plan.title = v["titulo"].toString();
    if (auto* segs = v["segmentos"].getArray())
        for (auto& sv : *segs)
        {
            Segment s;
            s.minutes = juce::jlimit (3.0, 600.0, sv.hasProperty ("minutos") ? (double) sv["minutos"] : 30.0);
            s.energyFrom = juce::jlimit (1.0f, 10.0f, sv.hasProperty ("energia_inicio") ? (float) (double) sv["energia_inicio"] : 5.0f);
            s.energyTo = juce::jlimit (1.0f, 10.0f, sv.hasProperty ("energia_fin") ? (float) (double) sv["energia_fin"] : s.energyFrom);
            if (auto* g = sv["generos"].getArray()) for (auto& x : *g) if (x.toString().isNotEmpty()) s.genres.add (canonicalGenre (x.toString()));
            s.bpmMin = (double) sv["bpm_min"]; s.bpmMax = (double) sv["bpm_max"];
            s.label = sv["nota"].toString();
            plan.segments.push_back (s);
        }
    if (auto* ex = v["excluir"].getArray()) for (auto& x : *ex) plan.exclude.add (canonicalGenre (x.toString()));
    if (auto* ar = v["artistas"].getArray()) for (auto& x : *ar) plan.artists.add (x.toString());
    plan.yearFrom = (int) v["anio_desde"]; plan.yearTo = (int) v["anio_hasta"];
    return plan;
}

juce::StringArray ollamaModelNames (const juce::var& tags)
{
    juce::StringArray names;
    const juce::var models = tags["models"];   // se guarda: getArray() de un temporal deja un puntero colgante
    if (auto* arr = models.getArray())
        for (const auto& m : *arr) names.add (m["name"].toString());
    return names;
}

bool ollamaHasModel (const juce::StringArray& names, const juce::String& model)
{
    return names.contains (model) || names.contains (model + ":latest") || (model.endsWith (":latest") && names.contains (model.dropLastCharacters (7)));
}

bool askOllama (const juce::String& url, const juce::String& model, const juce::String& request, const juce::StringArray& genres, Plan& out, juce::String& error)
{
    auto* body = new juce::DynamicObject();
    body->setProperty ("model", model);
    body->setProperty ("prompt", promptFor (request, genres));
    body->setProperty ("format", "json");
    body->setProperty ("stream", false);
    auto* opts = new juce::DynamicObject(); opts->setProperty ("temperature", 0.2);
    body->setProperty ("options", juce::var (opts));
    const auto json = juce::JSON::toString (juce::var (body), true);
    juce::TemporaryFile tmp (".json");
    tmp.getFile().replaceWithText (json, false, false, "\n");
    // POST con el cuerpo en un archivo (curl -d @archivo)
    juce::ChildProcess p;
    juce::TemporaryFile resp (".json");
    if (! p.start ({ "curl", "-sS", "--max-time", "180", "-H", "Content-Type: application/json", "--data-binary", "@" + tmp.getFile().getFullPathName(),
                     "-o", resp.getFile().getFullPathName(), "-w", "%{http_code}", url.trimCharactersAtEnd ("/") + "/api/generate" }, juce::ChildProcess::wantStdOut | juce::ChildProcess::wantStdErr))
    { error = U ("no se pudo ejecutar curl"); return false; }
    const auto codeText = p.readAllProcessOutput().trim();
    p.waitForProcessToFinish (200000);
    if (! codeText.endsWith ("200"))
    {
        const auto body = juce::JSON::parse (resp.getFile())["error"].toString();
        if (codeText.contains ("onnect") || codeText.endsWith ("000")) error = U ("Ollama no está funcionando en este equipo (arráncalo con: sudo systemctl start ollama)");
        else if (codeText.endsWith ("404") || body.containsIgnoreCase ("not found"))
            error = U ("El modelo ") + model + U (" no está descargado en Ollama. Descárgalo en Ajustes → Componentes → Asistente DJ con IA local → «Descargar el modelo».");
        else error = U ("Ollama respondió con un error: ") + (body.isNotEmpty() ? body : codeText.getLastCharacters (80));
        return false;
    }
    const auto r = juce::JSON::parse (resp.getFile());
    const auto plan = juce::JSON::parse (r["response"].toString());
    out = fromJson (plan);
    if (out.segments.empty()) { error = U ("la IA no devolvió un plan válido"); return false; }
    out.source = U ("IA local (") + model + ")";
    if (out.title.isEmpty()) out.title = request.substring (0, 60);
    return true;
}

// ------------------------------------------------------------------------------------------------
std::vector<Pick> build (const std::vector<LibEntry>& lib, const Plan& plan, juce::StringArray& notes, int seed)
{
    std::vector<Pick> out;
    std::mt19937 rng ((unsigned) seed);
    std::uniform_real_distribution<float> jitter (0.0f, 0.35f);
    const auto excluded = [&] (const LibEntry& e)
    {
        const auto hay = normalize (e.genre + " " + e.title + " " + e.comment + " " + e.album);
        for (auto& x : plan.exclude)
            if (x.isNotEmpty() && (canonicalGenre (e.genre) == x || (" " + hay + " ").contains (" " + x + " "))) return true;
        return false;
    };
    // lo que no cambia de una elección a otra se calcula una sola vez por canción (antes, para cada una de las
    // ~30 elecciones se normalizaban otra vez géneros, artistas y textos de TODA la biblioteca)
    const size_t N = lib.size();
    std::vector<char> usable (N, 0), used (N, 0);
    std::vector<juce::String> artistN (N);
    for (size_t i = 0; i < N; ++i)
    {
        const auto& e = lib[i];
        usable[i] = (char) (e.duration >= 60 && ! (plan.exclude.isEmpty() ? false : excluded (e))
                            && ! (plan.yearFrom > 0 && (e.year.getIntValue() < plan.yearFrom || e.year.getIntValue() > plan.yearTo)));
        artistN[i] = normalize (e.artist);
    }
    juce::StringArray wantArtists;
    for (auto& a : plan.artists) wantArtists.add (normalize (a));
    double t = 0;
    for (size_t si = 0; si < plan.segments.size(); ++si)
    {
        const auto& seg = plan.segments[si];
        std::vector<char> genreOk (N, 1);
        if (! seg.genres.isEmpty())
            for (size_t i = 0; i < N; ++i) if (usable[i]) genreOk[i] = (char) genreMatches (lib[i], seg.genres);
        const double segEnd = t + seg.minutes;
        bool relaxedGenre = false;
        int pickedHere = 0;
        while (t < segEnd - 0.5)
        {
            const float progress = (float) juce::jlimit (0.0, 1.0, (t - (segEnd - seg.minutes)) / juce::jmax (1.0, seg.minutes));
            const float target = seg.energyFrom + (seg.energyTo - seg.energyFrom) * progress;
            const LibEntry* prev = out.empty() ? nullptr : &out.back().e;
            const juce::String prevArtist = prev != nullptr && prev->artist.isNotEmpty() ? normalize (prev->artist) : juce::String();
            const LibEntry* best = nullptr; size_t bestIdx = 0; float bestScore = -1.0e9f;
            for (int pass = 0; pass < 2 && best == nullptr; ++pass)
            {
                for (size_t i = 0; i < N; ++i)
                {
                    if (! usable[i] || used[i]) continue;
                    if (pass == 0 && ! genreOk[i]) continue;
                    const auto& e = lib[i];
                    const double bpm = e.analysis.bpm;
                    if (seg.bpmMin > 0 && bpm > 0 && bpm < seg.bpmMin) continue;
                    if (seg.bpmMax > 0 && bpm > seg.bpmMax) continue;
                    float score = -2.0f * std::abs (energyOf (e) - target);
                    if (prev != nullptr)
                    {
                        if (plan.harmonic) score -= 0.8f * (float) juce::jmin (3, camelotDistance (prev->analysis.key, e.analysis.key));
                        if (prev->analysis.bpm > 0 && bpm > 0)
                        {
                            double r = bpm / prev->analysis.bpm;
                            if (r > 1.5) r *= 0.5; else if (r < 0.67) r *= 2.0;
                            score -= (float) std::abs (r - 1.0) * 12.0f;
                        }
                        if (prevArtist.isNotEmpty() && prevArtist == artistN[i]) score -= 3.0f;
                    }
                    for (auto& a : wantArtists) if (artistN[i].contains (a)) score += 2.0f;
                    score += 0.3f * (float) e.rating + (e.favourite ? 0.6f : 0.0f) + jitter (rng);
                    if (score > bestScore) { bestScore = score; best = &e; bestIdx = i; }
                }
                if (best == nullptr && pass == 0 && ! seg.genres.isEmpty()) relaxedGenre = true;
            }
            if (best == nullptr) break;
            used[bestIdx] = 1;
            for (size_t i = 0; i < N; ++i) if (! used[i] && lib[i].path == best->path) used[i] = 1;   // la misma canción dos veces en la lista
            Pick p;
            p.e = *best; p.at = t; p.energy = energyOf (*best);
            p.why = (seg.label.isNotEmpty() ? seg.label : juce::String()) + U (" · energía ") + juce::String (target, 1);
            out.push_back (p);
            ++pickedHere;
            t += juce::jmax (1.5, best->duration / 60.0 - 0.15);   // la mezcla se come unos segundos
        }
        if (relaxedGenre)
            notes.add (U ("No hay suficientes canciones de ") + seg.genres.joinIntoString (", ") + U (" en tu biblioteca: el tramo «") + seg.label + U ("» se completó con otras parecidas en energía."));
        if (pickedHere == 0) notes.add (U ("No se encontró nada para el tramo «") + seg.label + U ("»."));
        t = juce::jmax (t, segEnd);
        if (out.size() >= lib.size()) break;
    }
    if (! out.empty() && out.back().at + out.back().e.duration / 60.0 < plan.totalMinutes() - 5)
        notes.add (U ("Tu biblioteca no alcanza para ") + juce::String ((int) plan.totalMinutes()) + U (" minutos con esas condiciones."));
    return out;
}
} // namespace torna::setplan
