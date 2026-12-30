#pragma once
// What the program looks at before it starts a game, and what it tells a player who still has to do something: a system dialog
// in the console's language (vita_notice.h). No SDK in here: tests/start_check_test.cpp.

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace fuelgx
{

enum class StartNotice : uint8_t
{
    NoGame,         // "%s": the first file that is missing
    GameTooDeep,    // "%s": the folder the game was found in
    NoPrograms,     // no shader programs in this VPK, and no compiler on the console
    OtherEdition,   // other shader files than those the programs were made from, and no compiler
    MakesPrograms,  // the same, with the compiler: it takes long, and StartWorkText stands on the screen
    ChecksPrograms, // the look at all programs of a first start, should it take long enough to be read
    Count,
};

constexpr size_t kNoticeBytes = 512u; // of the system's dialog, with the end

// `languageFile`: number of the ttNN.pc of the console's language (language.h); English for another number.
std::string StartNoticeText(StartNotice notice, int32_t languageFile, const std::string& detail = std::string());

// What stands over the bar while the console makes the programs: one page of MakesPrograms after the other, and the line that
// counts. Three lines at most, more would run into the bar.
constexpr uint32_t kSecondsOfPage = 6u, kPagesOfWork = 3u;
std::string StartWorkText(int32_t languageFile, uint32_t seconds, uint32_t step, uint32_t done, uint32_t total);

struct GameFolder
{
    std::string missing; // relative path of the first file that is not there; empty: the game is complete enough to start
    std::string tooDeep; // the folder below it that holds the game instead
};
// `exists`: a file or folder below the game folder. `folders`: names of the folders in it.
GameFolder CheckGameFolder(const std::function<bool(const std::string&)>& exists, const std::function<std::vector<std::string>()>& folders);

} // namespace fuelgx
