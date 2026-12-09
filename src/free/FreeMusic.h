// TornaDJ — catálogos de música libre: Jamendo, Internet Archive y ccMixter.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "engine/Common.h"
#include <vector>

namespace torna::freemusic
{
enum class Source { Jamendo = 0, Archive, CcMixter, Count };
juce::String sourceName (Source s);

struct Item
{
    Source source = Source::Jamendo;
    juce::String id, title, artist, album, genre;
    juce::String license, licenseUrl;   // nombre corto (CC BY 4.0…) y enlace
    juce::String downloadUrl, pageUrl, format = "mp3";
    double duration = 0, bpm = 0;
    bool needsFiles = false;            // Internet Archive: es un álbum, hay que pedir sus archivos
    /** ¿Permite uso comercial (eventos pagados)? false con licencias «NC». */
    bool commercialOk() const;
};

/** Nombre corto a partir del enlace de la licencia (creativecommons.org/licenses/by-nc-sa/4.0 → CC BY-NC-SA 4.0). */
juce::String licenseFromUrl (const juce::String& url);

// direcciones de búsqueda (públicas para las pruebas)
juce::String jamendoUrl (const juce::String& query, const juce::String& clientId, int limit = 40);
juce::String archiveSearchUrl (const juce::String& query, int limit = 40);
juce::String archiveFilesUrl (const juce::String& identifier);
juce::String ccMixterUrl (const juce::String& query, int limit = 40);

// lectura de las respuestas
std::vector<Item> parseJamendo (const juce::var& json, juce::String& error);
std::vector<Item> parseArchiveSearch (const juce::var& json);
std::vector<Item> parseArchiveFiles (const Item& album, const juce::var& json);
std::vector<Item> parseCcMixter (const juce::var& json);

/** Busca (bloquea: llamar en segundo plano). Internet Archive devuelve las canciones de los primeros álbumes. */
std::vector<Item> search (Source s, const juce::String& query, const juce::String& jamendoClientId, juce::String& error);

/** Carpeta donde se guardan: Música/TornaDJ Música libre/<catálogo>. */
juce::File folderFor (Source s);
/** Nombre de archivo seguro: «Artista - Título.mp3». */
juce::File fileFor (const Item& it);
/** Descarga la canción y guarda al lado un .txt con la licencia y la atribución (obligatoria en CC BY). */
bool download (const Item& it, juce::File& result, juce::String& error, std::function<bool()> cancelled = {});
/** Texto de atribución para créditos o la descripción de una mezcla. */
juce::String attribution (const Item& it);
} // namespace torna::freemusic
