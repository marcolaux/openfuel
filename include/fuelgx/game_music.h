// fuelgx/game_music.h
//
// Music as the original plays it: MusicManager_G (0x004E5A80 to 0x004E7800) picks the file and the sections, the
// sequencer (0x00844570) jumps between them at the markers of the file. See docs/GAME_AUDIO.md.
#pragma once

#include <fuelgx/fuel_audio.h>

#include <memory>
#include <string>
#include <vector>

namespace fuelgx
{

enum class MusicSwitch : uint8_t
{
    Immediate = 0, // At the next marker
    Bar = 1,       // At the next marker behind four of them that is not called NOD
    End = 2,       // At the marker at the end of the section
};

struct MusicSection
{
    uint32_t startCrc = 0u, endCrc = 0u; // Names of its markers
    MusicSwitch when = MusicSwitch::End;
};

// Order in which the frames of a file are played.
class MusicSequencer
{
public:
    void Start(const WavCueTable* cues, uint32_t totalFrames, bool loop);
    void Queue(const MusicSection& section, bool clear);
    int Queued() const { return queued_; }
    uint32_t Left() const { return left_; } // Frames of the section
    // The next piece to play, at most `want` frames. False at the end of a file that does not loop. A piece may be
    // empty.
    bool Next(uint32_t want, uint32_t* at, uint32_t* frames);

private:
    static constexpr int kMaxQueue = 16;

    const WavCueTable* cues_ = nullptr;
    bool loop_ = false;
    uint32_t start_ = 0u, length_ = 0u; // Section
    uint32_t position_ = 0u, left_ = 0u;
    int marker_ = 0; // The next one
    int passed_ = 0; // Markers since the last bar
    MusicSection queue_[kMaxQueue];
    int queued_ = 0;
};

// The parts of the file that `sequencer` plays next, in pages of MusicStore::kPageBytes, each once and in the order in which
// they are heard first. Returns how many.
int PlanMusicPages(MusicSequencer sequencer, const WavHeaderInfo& info, int* pages, int most);

// What MusicManager needs of a player.
class MusicOutput
{
public:
    virtual void Start(const char* file) = 0;            // Looped. `file`: name in MUSIC, without extension
    virtual void Stop(float fadeSeconds) = 0;
    virtual bool Playing() const = 0;                    // Until the end of a fade
    virtual void Queue(const MusicSection& section, bool clear) = 0;
    virtual int Queued() const = 0;

protected:
    ~MusicOutput() = default;
};

// Reads the files on a thread of its own, about 16 s ahead (music_store.h), and hands them to the mixer on another one, half a
// second ahead.
class MusicPlayer final : public MusicOutput
{
public:
    MusicPlayer();
    ~MusicPlayer();
    MusicPlayer(const MusicPlayer&) = delete;
    MusicPlayer& operator=(const MusicPlayer&) = delete;

    // `directory` ends without a slash. The mixer must outlive Close.
    bool Open(AudioMixer* mixer, const char* directory);
    void Close();

    void Start(const char* file) override;
    void Stop(float fadeSeconds) override;
    bool Playing() const override;
    void Queue(const MusicSection& section, bool clear) override;
    int Queued() const override;

    // Once a frame: fades.
    void Update(float dt);
    // Where there is no thread, reads ahead. Nothing on the Vita.
    void Pump();
    float SectionLeft() const; // Seconds until the section ends that is heard; 1e9 when there is none
    const char* File() const; // The last one asked for
    uint32_t Jumps() const; // Changes of section so far
    uint32_t StoreMisses() const; // Times the music had to wait for the card; one per file is its beginning
    uint32_t StoreLowest() const; // The least it had ahead since the first full store, in milliseconds; 0 before

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// The kinds of race of 0x0062AC50.
enum class MusicRace : int8_t
{
    None = 0,
    OnTime = 1,       // Against the clock, no checkpoints
    Helicopter = 2,
    Pursuit = 3,      // Seek and destroy
    Mixed = 4,
    CheckpointBonus = 5,
    CheckpointTime = 6,
    KnockOut = 7,
    Circuit = 8,
    Raid = 9,
    Career = 12,      // From A to B
};

// `rule` is the race's EMD scenario, `mode` its game mode. None when the original knows no such race.
MusicRace MusicRaceOf(uint32_t rule, uint32_t mode, bool checkpoints, bool timeBonus);

// What the original looks at when it chooses the music (0x004E6E30 to 0x004E7240).
struct MusicSituation
{
    bool menu = false;       // A menu is open, or no game has started
    bool moving = false;     // The player is being moved somewhere (loading)
    MusicRace race = MusicRace::None;
    bool running = false;    // Race on its way, countdown over
    bool finished = false;
    float remaining = 0.0f;  // Metres to the finish
    float length = 0.0f;     // Metres of the course
    float timeLeft = 0.0f;   // Seconds
    int place = 1;
    int racers = 1;          // Still in the race, with the player
    float rival = 1e9f;      // Metres to the nearest one
    float target = 1e9f;     // Metres to the vehicle to hunt
    bool offRoad = false;    // No road within 10 m
    bool lastLeg = false;    // Only the finish is left
};

// 0 standard, 1 action, 2 extreme (0x004E7320, 0x004E7330, 0x004E7530).
int MusicLevel(const MusicSituation& situation);

class MusicManager
{
public:
    struct Track
    {
        std::string file;
        uint8_t variations = 1u;
    };

    // The AddMUSIC lines of GameTsc/Story/Levels.tsc.
    static void ParseTracks(const char* text, size_t size, std::vector<Track>* out);
    void SetTracks(std::vector<Track> tracks) { tracks_ = static_cast<std::vector<Track>&&>(tracks); }
    void Seed(uint32_t seed) { random_ = seed | 1u; }

    // Fades out and picks a new file a second later: when the player starts to be moved, and when they have arrived.
    void Loading(MusicOutput* out); // TrackLoading at once, for while nothing else of the game runs; Restart ends it
    void Restart(MusicOutput* out);
    void Update(MusicOutput* out, const MusicSituation& situation, float dt);
    int Level() const { return level_; }
    // Not as the original: no race track and no song of the free ride begins that was the last one to play.
    void SetVaried(bool varied) { varied_ = varied; }

private:
    int Random(int from, int to);
    void Start(MusicOutput* out, const MusicSituation& situation);
    void QueueNext(MusicOutput* out, MusicSwitch when, bool clear);
    void Commit();

    std::vector<Track> tracks_;
    uint32_t random_ = 1u;
    bool started_ = false;     // +0x190 bit 2
    bool sections_ = false;    // +0x3B0
    bool freeRide_ = false;    // +0x3B1
    int track_ = -1;           // +0x3C
    int level_ = -1;           // +0x194
    int wanted_ = 3;           // +0x198
    bool committed_ = true;    // +0x1A6
    int variation_ = -1;       // +0x1A4
    float hold_ = 0.0f;        // +0x178
    float evaluate_ = 0.0f;    // +0x180
    float restart_ = 0.0f;     // +0x188
    float refill_ = -1.0f;     // +0x18C
    bool varied_ = false;      // The port's
    int song_ = -1;            // The section of the free ride that is heard, or was last
};

} // namespace fuelgx
