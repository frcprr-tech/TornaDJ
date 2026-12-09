// TornaDJ — revisar la salud de las canciones y arreglar lo que se pueda. AGPLv3.
#pragma once
#include "Ui.h"
#include "../library/Health.h"
#include "../library/Library.h"

namespace torna
{
/**
    Revisa canciones en segundo plano (una a una, sin molestar a lo que suena) y muestra el informe:
    qué tiene cada una y en qué minuto, con botones para escucharlo, aceptarla («está bien así»),
    usar otra copia sana, apartarla en «Para cambiar», identificarla o preparar un vídeo a 720p.
*/
class HealthCenter
{
public:
    struct Hooks
    {
        std::function<void (const juce::File&, double at)> listen;            // cargar en un plato libre y situarse
        std::function<void (const juce::String& from, const juce::String& to)> replaced;   // cola del automix, platos…
        std::function<void (const juce::File&)> identify;                      // abrir «Identificar» con esa canción
        std::function<void()> libraryChanged;
    };
    HealthCenter (AppContext& c, Hooks h);
    ~HealthCenter();
    /** Revisa estas canciones; `title` es para el aviso («la lista Boda»). Al terminar abre el informe si hay problemas. */
    void check (const juce::StringArray& paths, const juce::String& title, bool openReport = true);
    /** Informe de las canciones con problemas (de toda la biblioteca, o solo de `paths` si no está vacío). */
    void showReport (const juce::StringArray& paths = {});
    bool busy() const { return running.load(); }
    /** Cancela la revisión en marcha. */
    void cancel() { cancelFlag.store (true); }
    /** Otra copia de la misma canción (mismo título y artista, o duración casi igual y título parecido), mejor si está sana. */
    juce::String betterCopy (const LibEntry& damaged) const;
    /** Mueve el archivo a «Música/Para cambiar» (sin borrarlo) y actualiza la biblioteca y las listas. */
    bool moveToReplaceFolder (const juce::String& path, juce::String& error);
    /** Prepara un vídeo a 720p (H.264) al lado del original y lo usa en su lugar. Bloquea: llamar desde un hilo. */
    bool makeVideo720 (const juce::String& path, juce::String& newPath, juce::String& error);
    /** Exporta el informe a un archivo de texto (CSV, se abre con cualquier hoja de cálculo). */
    bool exportReport (const juce::File& dest, const juce::StringArray& paths) const;
    /** «Intentar reparar»: ventana con lo que se puede arreglar, escuchar antes y después, y guardar. */
    void openRepair (const juce::String& path);
    /** Repara de una vez todas las que tienen arreglo (primero dice qué hará). */
    void repairAll (const juce::StringArray& paths);
    /** Vuelve al original de una canción reparada. */
    bool undoRepair (const juce::String& path, juce::String& error);
    /** Después de reparar: avisa a platos y cola, y vuelve a revisar la salud de las nuevas. */
    void afterRepair (const juce::StringArray& from, const juce::StringArray& to);

    AppContext& ctx;
    Hooks hooks;
private:
    std::atomic<bool> running { false }, cancelFlag { false };
    std::unique_ptr<juce::DocumentWindow> window, repairWindow;
    juce::StringArray lastScope;
};
} // namespace torna
