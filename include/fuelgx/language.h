#pragma once
// The languages of the game's texts, trtext/ttNN.pc. The PC's installer picked one; the port takes the console's, else
// English, and Options has a row to choose. A language whose file was not copied is not offered.

#include <cstdint>
#include <string>

namespace fuelgx
{

struct Language
{
    int32_t file;     // NN of ttNN.pc
    const char* name; // as its speakers write it
    const char* word; // for "Language"
};

constexpr uint32_t kLanguageCount = 6u;
extern const Language kLanguages[kLanguageCount]; // the order the row goes through

constexpr int32_t kLanguageAuto = 0;

const Language* FindLanguage(int32_t file); // null for another number
std::string TrTextPath(const std::string& dataRoot, int32_t file);

// The file for the console's language (SceSystemParamLang); American English for one the game does not have.
int32_t LanguageOfSystem(int32_t sceLanguage);

// Which file to read. `available` has bit i for kLanguages[i]. The choice if its file is there, else the console's, else
// English, else whatever is there; 1 when nothing is.
int32_t ChooseLanguage(int32_t choice, int32_t system, uint32_t available);

// What follows `choice` on the row: automatic, then every language that is there, then automatic again.
int32_t NextLanguageChoice(int32_t choice, uint32_t available);

// saves/language.cfg: the number of the chosen file. Automatic when there is none or it says something else.
int32_t LoadLanguageChoice(const char* path);
bool SaveLanguageChoice(const char* path, int32_t choice);

// The few words the port adds to the game's texts, in the language that is read. UTF-8; the titles in capitals.
enum class PortWord : uint8_t
{
    Trophies,      // the entry and the page's title
    TrophyCount,   // "%u/%u" follows it
    TrophyWon,
    TrophiesSee,   // "%u ..." many at once
    SeeProfile,
    OnlineOnly,
    Auto,
    DPadUp,
    DPadDown,
    SaveRace,
    CancelRace,
    Music,           // the row, and two of its choices
    MusicOriginal,
    MusicProcedural,
    MusicMine,
    MusicFolder,     // the hint: "... %s/freeride and /race", the folder above both
    MusicFiles,      // "... freeride %u, race %u"
    MusicNoFiles,
    MusicMineVolume, // the row below, while ALL is chosen
    Graphics,        // the row, its two choices and a line about each
    GraphicsQuality,
    GraphicsPerformance,
    GraphicsQualityNote,
    GraphicsPerformanceNote,
    ChangeCamera,    // the action the original calls "Change view"
    Count,
};

void SetPortLanguage(int32_t file); // of the ttNN.pc that is read; English for another number
const char* PortText(PortWord word);

} // namespace fuelgx
