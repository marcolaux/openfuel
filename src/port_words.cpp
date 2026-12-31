// The few words the port adds to the game's texts (language.h). Apart from the rest: many tests need only these.
#include "fuelgx/language.h"

#include <cstddef>

namespace fuelgx
{
namespace
{
// English, French, Spanish, German, Italian.
constexpr const char* kWords[static_cast<size_t>(PortWord::Count)][5] = {
    {"TROPHIES", "TROPH\xC3\x89" "ES", "TROFEOS", "TROPH\xC3\x84" "EN", "TROFEI"},
    {"Trophies", "Troph\xC3\xA9" "es", "Trofeos", "Troph\xC3\xA4" "en", "Trofei"},
    {"TROPHY WON", "TROPH\xC3\x89" "E REMPORT\xC3\x89", "TROFEO CONSEGUIDO", "TROPH\xC3\x84" "E GEWONNEN", "TROFEO VINTO"},
    {"%u trophies: see Profile", "%u troph\xC3\xA9" "es : voir Profil", "%u trofeos: ver Perfil", "%u Troph\xC3\xA4" "en: siehe Profil", "%u trofei: vedi Profilo"},
    {"See Profile", "Voir Profil", "Ver Perfil", "Siehe Profil", "Vedi Profilo"},
    {"Online only: the port has no online play", "En ligne uniquement : ce portage n'a pas de jeu en ligne", "Solo en l\xC3\xADnea: esta versi\xC3\xB3n no tiene juego en l\xC3\xADnea", "Nur online: diese Portierung hat kein Online-Spiel", "Solo online: questa versione non ha il gioco online"},
    {"AUTO", "AUTO", "AUTO", "AUTO", "AUTO"},
    {"D-PAD UP", "CROIX HAUT", "CRUCETA ARRIBA", "STEUERKREUZ OBEN", "CROCE SU"},
    {"D-PAD DOWN", "CROIX BAS", "CRUCETA ABAJO", "STEUERKREUZ UNTEN", "CROCE GI\xC3\x99"},
    {"Save Race", "Sauver la course", "Guardar carrera", "Rennen speichern", "Salva gara"},
    {"Cancel Race", "Annuler la course", "Cancelar carrera", "Rennen abbrechen", "Annulla gara"},
    {"Music", "Musique", "M\xC3\xBAsica", "Musik", "Musica"},
    {"ORIGINAL", "ORIGINALE", "ORIGINAL", "ORIGINAL", "ORIGINALE"},
    {"PROCEDURAL", "PROC\xC3\x89" "DURALE", "PROCEDURAL", "PROZEDURAL", "PROCEDURALE"},
    {"MY MUSIC", "MA MUSIQUE", "MI M\xC3\x9ASICA", "MEINE MUSIK", "LA MIA MUSICA"},
    {"Copy your music to %s/freeride and /race", "Copiez votre musique dans %s/freeride et /race", "Copia tu m\xC3\xBAsica en %s/freeride y /race", "Kopiere deine Musik nach %s/freeride und /race", "Copia la tua musica in %s/freeride e /race"},
    {"Files found: freeride %u, race %u", "Fichiers trouv\xC3\xA9s : freeride %u, race %u", "Archivos encontrados: freeride %u, race %u", "Gefundene Dateien: freeride %u, race %u", "File trovati: freeride %u, race %u"},
    {"No files found: the original music plays", "Aucun fichier : la musique originale est jou\xC3\xA9" "e", "No hay archivos: suena la m\xC3\xBAsica original", "Keine Dateien gefunden: die Originalmusik spielt", "Nessun file: si sente la musica originale"},
    {"My Music Volume", "Volume de ma musique", "Volumen de mi m\xC3\xBAsica", "Lautst\xC3\xA4rke meiner Musik", "Volume della mia musica"},
    {"Graphics", "Graphismes", "Gr\xC3\xA1" "ficos", "Grafik", "Grafica"},
    {"Quality", "Qualit\xC3\xA9", "Calidad", "Qualit\xC3\xA4t", "Qualit\xC3\xA0"},
    {"Performance", "Performances", "Rendimiento", "Leistung", "Prestazioni"},
    {"Quality: more grass, plants, mist and smoke. Less sharp in busy places.", "Qualit\xC3\xA9 : plus d'herbe, de plantes, de brume et de fum\xC3\xA9" "e. Moins net si l'image est charg\xC3\xA9" "e.", "Calidad: m\xC3\xA1s hierba, plantas, niebla y humo. Menos n\xC3\xADtido en lugares cargados.", "Qualit\xC3\xA4t: mehr Gras, Pflanzen, Nebel und Rauch. In vollen Szenen weniger scharf.", "Qualit\xC3\xA0: pi\xC3\xB9 erba, piante, nebbia e fumo. Meno nitido nelle scene affollate."},
    {"Performance: less of all that. Stays sharper and a little smoother.", "Performances : moins de tout cela. L'image reste plus nette et un peu plus fluide.", "Rendimiento: menos de todo eso. Se ve m\xC3\xA1s n\xC3\xADtido y algo m\xC3\xA1s fluido.", "Leistung: weniger von alldem. Das Bild bleibt sch\xC3\xA4rfer und etwas fl\xC3\xBCssiger.", "Prestazioni: meno di tutto ci\xC3\xB2. L'immagine resta pi\xC3\xB9 nitida e un po' pi\xC3\xB9 fluida."},
    {"Change camera", "Changer de cam\xC3\xA9" "ra", "Cambiar c\xC3\xA1mara", "Kamera wechseln", "Cambia telecamera"},
};

uint32_t g_column = 0u;
} // namespace

void SetPortLanguage(int32_t file)
{
    g_column = file == 2 ? 1u : (file == 3 ? 2u : (file == 4 ? 3u : (file == 5 ? 4u : 0u)));
}

const char* PortText(PortWord word)
{
    return word < PortWord::Count ? kWords[static_cast<size_t>(word)][g_column] : "";
}

} // namespace fuelgx
