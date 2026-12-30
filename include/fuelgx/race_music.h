// fuelgx/race_music.h
//
// Optional music for races that follows the race and is new every evening (docs/RACE_MUSIC.md). Two-bar recordings of our own
// band lie in a pack, together with some hundred written evenings: for every two bars what each part plays at each of three
// levels of heat. The player goes through one evening and changes the level at any half bar.
//
// It owns nothing while it is closed. Open takes all of its memory in one piece (HeapBytesUsed, below 3 MiB) and starts two
// threads: one mixes and never touches the card, one reads. ProceduralMusicPlayer, the music of Free Ride, is not involved.
#pragma once

#include <fuelgx/fuel_audio.h>

#include <atomic>
#include <memory>
#include <stddef.h>
#include <stdint.h>

namespace fuelgx
{

constexpr uint32_t kRacePackMagic       = 0x314D5246u; // "FRM1"
constexpr uint16_t kRacePackVersion     = 1u;
constexpr uint32_t kRacePackHeaderBytes = 128u;
constexpr uint32_t kRaceClipBytes       = 16u;
constexpr uint32_t kRaceMaxClips        = 1024u;
constexpr uint32_t kRaceMaxChords       = 12u;
constexpr uint32_t kRaceForms           = 8u;  // Of an evening: the first, six for the middle, the last lap
constexpr uint32_t kRaceSlots           = 16u; // Of a form, two bars each
constexpr uint32_t kRaceLevels          = 3u;
constexpr uint32_t kRaceLines           = 3u;  // Voices of the tune at once
constexpr uint16_t kRaceNoClip          = 0xFFFFu;

struct RaceClip // Stereo Xbox ADPCM
{
    uint32_t offset = 0u;
    uint32_t blocks = 0u;    // Of kXboxAdpcmSamplesPerBlock frames
    uint32_t beats = 0u;     // Bit n: a kick (rhythm) or a note of the tune begins on sixteenth n of the two bars
    uint16_t firstBeat = 0u; // Frame of beat one; what is before it leads in
    uint16_t swung = 0u;     // 1: every second sixteenth of `beats` comes a third of a sixteenth late
};

struct RacePart
{
    uint16_t guitars = kRaceNoClip, rhythm = kRaceNoClip;
    struct Line
    {
        uint16_t clip = kRaceNoClip;
        uint8_t down = 0u; // In 0.1 dB
        uint8_t unused = 0u;
    } lines[kRaceLines];
};

struct RaceSlot
{
    uint8_t chord = 0u, unused[3] = {};
    uint16_t bass = kRaceNoClip; // Level 2 without its drums, under the drummer who leads into level 3
    uint16_t unused2 = 0u;
    RacePart level[kRaceLevels];
};
static_assert(sizeof(RaceSlot) == 56u, "as in the file");
constexpr uint32_t kRaceEveningBytes = kRaceForms * kRaceSlots * 56u + 8u; // And its CRC-32, and four bytes of nothing

struct RacePackHeader
{
    uint32_t sampleRate = 0u, totalFileBytes = 0u;
    uint32_t clipCount = 0u, clipOffset = 0u;
    uint32_t eveningCount = 0u, eveningOffset = 0u;
    uint32_t barFramesQ8 = 0u;
    uint16_t chords = 0u, home = 0u;    // `home`: the chord before the start and after the finish
    uint16_t sky = 0u;                  // First clip of the held chords: chord * 4 + level, level 0 is air alone
    uint16_t start = 0u;                // The two bars before "GO!"
    uint16_t roll[2] = {};              // Into the last lap: two and three half bars
    uint16_t pickup = 0u, crash = 0u, hit = 0u, fall = 0u;
    float crashGain[2] = {};            // A new level, a new form
    float duck = 0.0f, dip = 0.0f;      // How far the guitars give way to the tune, and the sky to the kick
};

// Both check everything they read; nothing that comes out of them points outside the file or the tables.
// `clips` has room for kRaceMaxClips.
bool ParseRacePack(const uint8_t* bytes, size_t byteCount, uint64_t totalFileBytes, RacePackHeader* outHeader);
bool ParseRaceClips(const uint8_t* bytes, size_t byteCount, const RacePackHeader& header, RaceClip* clips);
bool ParseRaceEvening(const uint8_t* bytes, size_t byteCount, const RacePackHeader& header, RaceSlot (*forms)[kRaceSlots]);

// What the music knows of the race. Written by the game's thread whenever it likes; it never waits.
struct RaceMusicState
{
    enum Phase : uint32_t
    {
        Before = 0, // Loading, the flight over the course: air alone
        Countdown,  // `countdown` seconds are left until "GO!"
        Racing,
        Finished,
    };
    Phase phase = Before;
    float countdown = 0.0f;
    float heat = 0.0f;     // 0 to 3, see RaceHeat
    bool down = false;     // On its roof, or about to be put back
    bool lastPart = false; // The last lap
    uint32_t hits = 0u;    // Goes up by one with every place won
};

struct RaceMusicStats
{
    uint64_t frames = 0u;       // Made so far
    uint32_t reads = 0u, readKiB = 0u;
    uint32_t readMicrosMax = 0u;
    int32_t leadMillisLeast = 0; // The latest a piece was there before it was needed; below 0 it was too late
    uint32_t misses = 0u;       // Parts that had to pause because their sound was not there
    uint32_t delays = 0u;       // Changes of level put off for the same reason, by half a bar
    uint32_t failedReads = 0u;
    uint32_t voicesMost = 0u, piecesMost = 0u;
    uint32_t mixMicros = 0u;    // All of it, decoding included
    uint32_t heldMicrosMax = 0u;
    uint32_t lowestFrames = 0u; // In the ring
    uint32_t level = 0u, evening = 0u, form = 0u, slot = 0u;
    uint32_t voices = 0u;
};

class RaceMusicPlayer
{
public:
    RaceMusicPlayer();
    ~RaceMusicPlayer();
    RaceMusicPlayer(const RaceMusicPlayer&) = delete;
    RaceMusicPlayer& operator=(const RaceMusicPlayer&) = delete;

    enum class Result : uint8_t
    {
        Open,
        NoFile,
        BadPack,
        NoMemory,
        NoThread,
    };
    // Not from a frame of the race: it reads some 20 KiB. When it is not `Open`, nothing is left behind and the mixer keeps its music.
    // `seed`: anything; an evening that was among the last kRemembered of this program does not come again.
    Result Open(AudioMixer* mixer, const char* path, uint32_t seed);
    Result OpenMemory(AudioMixer* mixer, const uint8_t* bytes, size_t size, uint32_t seed); // For tests
    void Close();
    bool IsOpen() const { return impl_ != nullptr; }

    void SetState(const RaceMusicState& state);
    void SetMuted(bool muted); // Within a quarter of a second

    // Where there are no threads (everything but the Vita): makes music until the ring is full.
    void Pump();
    // For tests: how long a read takes, in frames of the music, by its number.
    void SetSlowCard(uint32_t (*frames)(uint32_t read)) { slowCard_ = frames; }

    size_t HeapBytesUsed() const;
    RaceMusicStats GetStats() const;

    static constexpr uint32_t kRemembered = 32u;

private:
    struct Impl;
    Result Begin(AudioMixer* mixer, uint32_t seed);
    std::unique_ptr<Impl> impl_;
    uint32_t (*slowCard_)(uint32_t) = nullptr;
    uint16_t recent_[kRemembered] = {}; // Evening + 1
    uint32_t recentAt_ = 0u;
};

} // namespace fuelgx
