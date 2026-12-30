// fuelgx/music_packs.h
//
// Which packs of procedural music are there. The program is the same with and without them: a release may leave them out, and the
// player can put them on the card later. Without any, MUSIC does not offer PROCEDURAL.
#pragma once

#include "fuelgx/music_choice.h"

#include <array>
#include <string>
#include <vector>

namespace fuelgx
{

constexpr const char* kMusicPackFolders[] = {"ux0:data/fuel/MUSIC/", "app0:music/"}; // The card's wins
constexpr const char* kFreeRidePack = "freeride_proc.pack";
constexpr std::array<const char*, 3> kRaceRiffs = {"motor", "diesel", "longroad"};

struct MusicPacks
{
    bool ride = false;
    std::vector<std::string> race; // One for each riff

    bool Any() const { return ride || !race.empty(); }
    bool operator==(const MusicPacks& o) const { return ride == o.ride && race == o.race; }
    bool operator!=(const MusicPacks& o) const { return !(*this == o); }
};

// By their names alone; `there(path)` says whether a file exists. `onlyPackage`: what lies on the card does not count (a test).
template <class There> MusicPacks LookForMusicPacks(There&& there, bool onlyPackage = false)
{
    MusicPacks packs;
    const auto find = [&](const std::string& name) {
        for (const char* folder : kMusicPackFolders)
            if (!(onlyPackage && folder[0] == 'u') && there((folder + name).c_str()))
                return folder + name;
        return std::string();
    };
    packs.ride = !find(kFreeRidePack).empty();
    for (const char* riff : kRaceRiffs)
        if (std::string path = find(std::string("race_") + riff + ".pack"); !path.empty())
            packs.race.push_back(std::move(path));
    return packs;
}

} // namespace fuelgx
