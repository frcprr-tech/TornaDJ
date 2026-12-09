#pragma once

#include "../engine/Common.h"

namespace torna::net
{
/**
    Peticiones web (HTTP y HTTPS). En Linux se hacen con el programa «curl» del sistema, que siempre
    trae cifrado TLS y los certificados de la distribución (JUCE sin libcurl solo sabe HTTP sin cifrar).
    Bloquean: llamar desde un hilo de trabajo.
*/
struct Response
{
    int status = 0;              // 200, 404… (0 = sin conexión)
    juce::MemoryBlock body;
    juce::String error;          // explicación en español si algo falló
    bool ok() const { return status >= 200 && status < 300; }
    juce::String text() const { return body.toString(); }
    juce::var json() const { return juce::JSON::parse (text()); }
};

constexpr const char* kUserAgent = "TornaDJ/5.0 (software libre AGPLv3; https://github.com/tornadj)";

Response get (const juce::String& url, const juce::StringArray& headers = {}, int timeoutSeconds = 15);
/** POST de un formulario (application/x-www-form-urlencoded). */
Response postForm (const juce::String& url, const juce::StringPairArray& fields, int timeoutSeconds = 20);
/** Descarga a un archivo (para imágenes y modelos grandes). */
Response download (const juce::String& url, const juce::File& dest, int timeoutSeconds = 600,
                   std::function<bool()> cancelled = {});

/** Codifica un texto para ir en una dirección web (?q=…). */
juce::String encode (const juce::String& s);
/** true si el programa curl está disponible. */
bool available();
} // namespace torna::net
