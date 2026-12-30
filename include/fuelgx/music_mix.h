// Which music plays: the game's own, the one that is made while it plays (ProceduralMusicPlayer in free ride, RaceMusicPlayer in races),
// the files of the player (UserMusicPlayer), or everything there is, by chance.
//
// With MusicChoice::All every piece is drawn by itself, without looking at the ones before, so that five of a kind in a row may
// happen as well as two. kMusicShares are shares of the time. The first two kinds last three to six minutes, a file of the player as long
// as it is; so the chance of a draw is the share divided by the mean length of that kind's pieces so far, which also counts pieces
// that a race or a jump cut short. The generated music leaves in one of its rests, the game's at the end of a song, a file at its
// own. A race is drawn once, with the shares as they are, before it begins, and anew at every restart.
#pragma once

#include <fuelgx/game_music.h>
#include <fuelgx/music_choice.h>
#include <fuelgx/procedural_music.h>
#include <fuelgx/race_music.h>
#include <fuelgx/user_music.h>

#include <stdint.h>

namespace fuelgx
{

// The player's own music has a folder for each of the two, and a player for each: only so the order of both goes on.
struct MyMusic
{
    static constexpr uint32_t kRide = 0u, kRace = 1u, kPlaces = 2u;
    static constexpr const char* kFolder[kPlaces] = {"ux0:data/fuel/mymusic/freeride", "ux0:data/fuel/mymusic/race"};
    UserMusicPlayer player[kPlaces]; // At most one of them has the mixer
};

class MusicMix
{
public:
    static constexpr float kShortest = 180.0f, kLongest = 360.0f; // Seconds

    struct Input
    {
        MusicChoice choice = MusicChoice::Original;
        bool here = false;   // Free ride, its menus and camps: where the generated music can play
        bool race = false;   // A race, where only the player's files take the place of the game's; StepRace has drawn whether
        bool packs = true;   // There is generated music for free ride
        bool files = false;  // There are files of the player for this place; only ALL asks
        int mineVolume = 0;  // Place in kMineVolumes, for the player's files with ALL
        float cover = 0.0f;  // How far the screen is black before a jump, 0 to 1. The generated music goes with it
        float dt = 0.0f;
    };
    // `pack`, else `otherPack`: of the generated music. Without either the game's own plays.
    void Seed(uint32_t seed) { random_ = seed_ = seed * 2654435761u | 1u; }
    void NewPiece() { Forget(); } // The music was interrupted by a film or a loading screen
    void Close(ProceduralMusicPlayer* made, MyMusic* mine); // Before something loads: neither thread nor card nor memory is held
    void Step(const Input& in, AudioMixer* mixer, MusicPlayer* songs, MusicManager* manager, ProceduralMusicPlayer* made, MyMusic* mine,
              const char* pack, const char* otherPack);

    struct RaceInput
    {
        MusicChoice choice = MusicChoice::Original;
        bool here = false;            // In a race that is loaded
        uint32_t race = 0u;           // Its number
        bool down = false;            // As RaceMusicState::down
        float cover = 0.0f;           // As above
        float dt = 0.0f;
        const char* const* packs = nullptr; // One for each riff there is
        uint32_t packCount = 0u;
        bool files = false;           // As above
    };
    // True: the generated music has the mixer, or the song of the game makes room for it. `made` is closed from outside before something loads.
    bool StepRace(const RaceInput& in, AudioMixer* mixer, MusicPlayer* songs, MusicManager* manager, RaceMusicPlayer* made);
    void NewRace() { raceDrawn_ = false; } // Also a restart
    int Riff() const { return riff_; }     // Number of the pack that plays or was the last to play; -1: none
    RaceMusicPlayer::Result RaceResult() const { return raceResult_; }

    // The generated music or a file of the player has the mixer: the manager of the game's own has to rest.
    bool Taken() const { return procedural_ || mine_ || (fileWaits_ > 0.0f && fileWaits_ < kPatience); }
    bool Procedural() const { return procedural_; }
    bool Mine() const { return mine_; }
    bool NoFiles(uint32_t place) const { return noFiles_[place]; } // My music was chosen, and this folder had nothing to play
    uint32_t Place() const { return place_; }                      // Whose folder the player's file is from, or was the last time
    uint32_t Pieces() const { return pieces_; } // Drawn so far
    const char* Kind() const { return piece_ == Piece::Mine ? "my music" : piece_ == Piece::Procedural ? "procedural" : "the game's own"; }
    uint32_t Rested() const { return rested_; } // Of the generated music: ends in a rest, and those for which none came
    uint32_t Unrested() const { return unrested_; }

    // The rules alone, for Step and for tests.
    struct Seen
    {
        MusicChoice choice = MusicChoice::Original;
        bool here = false;
        bool there = true;       // A pack that can be played
        bool files = false;      // Files of the player that can be played
        bool open = false;       // The generated music plays. Whoever loads something closes it
        bool songPlays = false;
        float songLeft = 1.0e9f; // Seconds until the song of the game ends
        bool rests = false;      // The generated music has nothing but its held sound
        bool light = false;      // Neither drums nor bass
        float dt = 0.0f;
    };
    struct Do
    {
        bool procedural = false;
        float gain = 1.0f;     // Of the generated music
        float fadeSong = 0.0f; // Above 0: the song of the game ends within so many seconds
        bool startSong = false;
        bool file = false;     // One file of the player, to its end
    };
    Do Decide(const Seen& seen);
    bool LooksForRest() const { return piece_ == Piece::Procedural && leaving_ <= 0.0f && next_ != Piece::None && next_ != Piece::Procedural && age_ > length_ - kEarly; }

private:
    enum class Piece : uint8_t
    {
        None,
        Original,
        Procedural,
        Mine,
    };
    static constexpr float kPatience = 1.0f; // So long it is quiet until a file can begin; then a song of the game bridges it
    static constexpr float kEarly = 75.0f, kLate = 180.0f; // A rest so long before the end of a piece is taken, or after it

    float Chance();
    void Begin(Piece piece);
    void Forget(); // The piece is over or was interrupted
    void None(uint32_t place);
    Piece Draw(MusicChoice choice, bool packs, bool files, bool byTime);

    Piece piece_ = Piece::None;
    float age_ = 0.0f, length_ = 0.0f;
    Piece next_ = Piece::None;             // Drawn already
    float mean_[3] = {270.0f, 270.0f, 240.0f}; // Seconds a piece of each kind lasted; files have the length they have
    float seen_[3] = {20.0f, 20.0f, 3.0f};
    float leaving_ = 0.0f, leaves_ = 1.0f; // Seconds left of the fade, and its length; 0: it stays
    float level_ = 1.0f;
    float quiet_ = 0.0f;                   // How long it has been at rest
    bool procedural_ = false, failed_ = false;
    bool raceDrawn_ = false, raceMade_ = false, raceFile_ = false, raceFailed_ = false, raceFresh_ = false;
    MusicChoice raceChoice_ = MusicChoice::Original;
    int riff_ = -1;
    float raceLeaves_ = 0.0f, raceSongFades_ = 0.0f, raceLevel_ = 1.0f, raceDip_ = 1.0f, raceDown_ = 0.0f;
    RaceMusicPlayer::Result raceResult_ = RaceMusicPlayer::Result::NoFile;
    bool mine_ = false, mineHolds_ = false, noFiles_[MyMusic::kPlaces] = {}, mineEnds_ = false;
    uint32_t place_ = MyMusic::kRide;
    float fileWaits_ = 0.0f; // For the memory of the last one
    float songFades_ = 0.0f; // Of the game, before a file of the player begins
    uint32_t seed_ = 1u; // The same at every Start of the player's files: only so their order goes on
    uint32_t random_ = 1u, pieces_ = 0u, rested_ = 0u, unrested_ = 0u;
};

} // namespace fuelgx
