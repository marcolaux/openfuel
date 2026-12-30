#pragma once

#include <stdint.h>

namespace fuelgx
{

// Options > Audio > Music, for free ride and races. The numbers are saved; the order on the page is kMusicOrder.
enum class MusicChoice : uint8_t
{
    Original = 0, // The game's own music, as the PC plays it
    Procedural,   // Music made while it plays
    All,          // Drawn anew for every piece among everything there is: kMusicShares
    Mine,         // The files of the player, UserMusicPlayer
    Count,
};

constexpr MusicChoice kMusicOrder[] = {MusicChoice::Original, MusicChoice::Procedural, MusicChoice::Mine, MusicChoice::All};

// What is shown and played for a stored choice. `packs`: there is procedural music. The stored choice stays: with the packs it is back.
constexpr MusicChoice MusicPlayed(MusicChoice stored, bool packs)
{
    return packs || stored != MusicChoice::Procedural ? stored : MusicChoice::Original;
}

// The value beside the one shown; it goes round.
constexpr MusicChoice MusicBeside(MusicChoice stored, int step, bool packs)
{
    constexpr int kCount = static_cast<int>(MusicChoice::Count);
    int at = 0;
    while (kMusicOrder[at] != MusicPlayed(stored, packs))
        ++at;
    do
        at = (at + kCount + step) % kCount;
    while (kMusicOrder[at] == MusicChoice::Procedural && !packs);
    return kMusicOrder[at];
}

// ALL: how loud the files of the player are beside the rest, in percent of their own level. Steps of about 2 dB, only downwards. The place in the table is
// saved, so 0 has to be as they are.
constexpr uint8_t kMineVolumes[] = {100u, 80u, 63u, 50u, 40u, 32u, 25u, 20u, 16u, 13u, 10u};
constexpr int kMineVolumeCount = static_cast<int>(sizeof(kMineVolumes));

constexpr int MineVolumeIn(int stored) { return stored < 0 ? 0 : (stored < kMineVolumeCount ? stored : kMineVolumeCount - 1); }
// Of MY MUSIC alone and of all other music it is 1.
constexpr float MineVolume(MusicChoice choice, int stored)
{
    return choice == MusicChoice::All ? static_cast<float>(kMineVolumes[MineVolumeIn(stored)]) / 100.0f : 1.0f;
}
// The row for it is only there when it changes something.
constexpr bool MineVolumeShown(MusicChoice stored, uint32_t files) { return stored == MusicChoice::All && files > 0u; }

// ALL: the shares of the playing time, by what there is for the place.
struct MusicShares
{
    float original, procedural, mine;
};
constexpr MusicShares kMusicShares[2][2] = { // [procedural music there][files of the player there]
    {{1.0f, 0.0f, 0.0f}, {0.3f, 0.0f, 0.7f}},
    {{0.3f, 0.7f, 0.0f}, {0.3f, 0.35f, 0.35f}},
};

} // namespace fuelgx
