#include "fuelgx/start_check.h"

#include <algorithm>
#include <cstdio>

namespace fuelgx
{
namespace
{
// English, French, Spanish, German, Italian.
constexpr const char* kTexts[static_cast<size_t>(StartNotice::Count)][5] = {
    {"FUEL needs the files of the PC game.\n\n"
     "Copy everything in the folder of the installed game to ux0:data/fuel and start FUEL again.\n\n"
     "Missing: ux0:data/fuel/%s",
     "FUEL a besoin des fichiers du jeu PC.\n\n"
     "Copiez le contenu du dossier du jeu installé dans ux0:data/fuel.\n\n"
     "Manquant : ux0:data/fuel/%s",
     "FUEL necesita los archivos del juego de PC.\n\n"
     "Copia el contenido de la carpeta del juego instalado en ux0:data/fuel.\n\n"
     "Falta: ux0:data/fuel/%s",
     "FUEL braucht die Dateien vom PC-Spiel.\n\n"
     "Kopiere den Inhalt des Spielordners nach ux0:data/fuel.\n\n"
     "Fehlt: ux0:data/fuel/%s",
     "FUEL ha bisogno dei file del gioco per PC.\n\n"
     "Copia il contenuto della cartella del gioco installato in ux0:data/fuel.\n\n"
     "Manca: ux0:data/fuel/%s"},
    {"The files of the game are one folder too deep.\n\n"
     "Move everything in ux0:data/fuel/%s to ux0:data/fuel and start FUEL again.",
     "Les fichiers du jeu sont un dossier trop bas.\n\n"
     "Déplacez tout le contenu de ux0:data/fuel/%s dans ux0:data/fuel, puis relancez FUEL.",
     "Los archivos del juego están una carpeta más abajo de lo debido.\n\n"
     "Mueve todo el contenido de ux0:data/fuel/%s a ux0:data/fuel y vuelve a iniciar FUEL.",
     "Die Dateien des Spiels liegen einen Ordner zu tief.\n\n"
     "Verschiebe den ganzen Inhalt von ux0:data/fuel/%s nach ux0:data/fuel und starte FUEL neu.",
     "I file del gioco sono una cartella troppo in basso.\n\n"
     "Sposta tutto il contenuto di ux0:data/fuel/%s in ux0:data/fuel e riavvia FUEL."},
    {"This VPK holds no shader programs.\n\n"
     "Install the VPK of a release, or put libshacccg.suprx into ur0:data (the app ShaRKBR33D does that).",
     "Ce VPK ne contient pas de shaders.\n\n"
     "Installez le VPK d'une version publiée, ou placez libshacccg.suprx dans ur0:data (l'application ShaRKBR33D le fait).",
     "Este VPK no contiene shaders.\n\n"
     "Instala el VPK de una versión publicada o pon libshacccg.suprx en ur0:data (lo hace la aplicación ShaRKBR33D).",
     "Dieses VPK enthält keine Shader-Programme.\n\n"
     "Installiere das VPK einer Veröffentlichung oder lege libshacccg.suprx nach ur0:data (das macht die App ShaRKBR33D).",
     "Questo VPK non contiene shader.\n\n"
     "Installa il VPK di una versione pubblicata o metti libshacccg.suprx in ur0:data (lo fa l'app ShaRKBR33D)."},
    {"This VPK lacks shader programs for your edition of FUEL.\n\n"
     "The console can make them, but needs libshacccg.suprx in ur0:data for that (the app ShaRKBR33D puts it there).",
     "Il manque à ce VPK des shaders pour votre édition de FUEL.\n\n"
     "La console peut les créer s'il y a libshacccg.suprx dans ur0:data (l'application ShaRKBR33D l'y place).",
     "A este VPK le faltan shaders para tu edición de FUEL.\n\n"
     "La consola puede crearlos si está libshacccg.suprx en ur0:data (la aplicación ShaRKBR33D lo pone ahí).",
     "Diesem VPK fehlen Shader-Programme für deine Ausgabe von FUEL.\n\n"
     "Die Konsole kann sie herstellen, braucht dafür aber libshacccg.suprx in ur0:data (das macht die App ShaRKBR33D).",
     "A questo VPK mancano shader per la tua edizione di FUEL.\n\n"
     "La console può crearli se c'è libshacccg.suprx in ur0:data (ce lo mette l'app ShaRKBR33D)."},
    // Pages of two lines, one after the other: StartWorkText
    {"The console makes the shader programs for your edition of FUEL.\n\n"
     "Only once, perhaps for hours. Connect the charger.\n\n"
     "After a stop the next start goes on.",
     "La console crée les shaders pour votre édition de FUEL.\n\n"
     "Une seule fois, peut-être des heures. Branchez le chargeur.\n\n"
     "Après un arrêt, la suite au prochain lancement.",
     "La consola crea los shaders para tu edición de FUEL.\n\n"
     "Solo una vez, quizá durante horas. Conecta el cargador.\n\n"
     "Si se corta, sigue en el próximo inicio.",
     "Die Konsole erzeugt die Shader für deine Ausgabe von FUEL.\n\n"
     "Nur einmal, vielleicht Stunden. Ladegerät anschließen!\n\n"
     "Nach einem Abbruch macht der nächste Start weiter.",
     "La console crea gli shader per la tua edizione di FUEL.\n\n"
     "Una volta sola, forse per ore. Collega il caricabatterie.\n\n"
     "Se si ferma, riprende al prossimo avvio."},
    {"FUEL checks its shader programs, only this once.",
     "FUEL vérifie ses shaders, une seule fois.",
     "FUEL comprueba sus shaders, solo esta vez.",
     "FUEL prüft seine Shader-Programme, nur dieses eine Mal.",
     "FUEL controlla i suoi shader, solo questa volta."},
};

constexpr const char* kSteps[5] = {"Step %u of 2: %u of %u", "Étape %u sur 2 : %u sur %u", "Paso %u de 2: %u de %u",
                                   "Schritt %u von 2: %u von %u", "Fase %u di 2: %u di %u"};

size_t Column(int32_t languageFile) { return languageFile >= 2 && languageFile <= 5 ? static_cast<size_t>(languageFile - 1) : 0u; }

// One of each kind that the start cannot do without. Most copies that go wrong lack whole folders.
constexpr const char* kNeeded[] = {
    "WORLD/USA1.DPC",   "WORLD/GLOBAL.DPC", "WORLD/MENU.DPC",    "DATAS/SHARED.DPC",  "DATAS/VEH.DPC",
    "DATAS/PILOT.DPC",  "DATAS/LMENU.DPC",  "DATAS/FONTES.DPC",  "DATAS/LWYOMING.DPC", "RTC/THE_INTRO.DPC",
    "shaders/base.vhl", "GameTsc/Story/VehiclesDef.tsc", "trtext",
};
} // namespace

std::string StartNoticeText(StartNotice notice, int32_t languageFile, const std::string& detail)
{
    if (notice >= StartNotice::Count)
        return std::string();
    char text[kNoticeBytes];
    std::snprintf(text, sizeof(text), kTexts[static_cast<size_t>(notice)][Column(languageFile)], detail.substr(0u, 120u).c_str());
    return text;
}

std::string StartWorkText(int32_t languageFile, uint32_t seconds, uint32_t step, uint32_t done, uint32_t total)
{
    std::string page = StartNoticeText(StartNotice::MakesPrograms, languageFile);
    for (uint32_t turn = seconds / kSecondsOfPage % kPagesOfWork; turn > 0u; --turn)
        page.erase(0u, page.find("\n\n") + 2u);
    page.erase(std::min(page.find("\n\n"), page.size()));
    char line[64];
    std::snprintf(line, sizeof(line), kSteps[Column(languageFile)], static_cast<unsigned>(step), static_cast<unsigned>(done),
                  static_cast<unsigned>(total));
    return page + "\n" + line;
}

GameFolder CheckGameFolder(const std::function<bool(const std::string&)>& exists, const std::function<std::vector<std::string>()>& folders)
{
    GameFolder found;
    for (const char* file : kNeeded)
        if (!exists(file))
        {
            found.missing = file;
            break;
        }
    if (found.missing == kNeeded[0])
        for (const std::string& folder : folders())
            if (exists(folder + "/" + kNeeded[0]))
            {
                found.tooDeep = folder;
                break;
            }
    return found;
}

} // namespace fuelgx
