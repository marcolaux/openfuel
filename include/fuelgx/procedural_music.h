// fuelgx/procedural_music.h
//
// Optional music for Free Ride that never repeats: an arranger that puts clips of the game's own two songs together anew
// while the player drives (docs/PROCEDURAL_MUSIC.md). The clips are in `MUSIC/freeride_proc.pack`, made on the player's
// computer from the player's copy of the game by `tools/build_procedural_music.py`; none of them is in the repository or
// the VPK. Off by default. While off, in the title menu and in races it owns no memory, no thread and no open file.
#pragma once

#include <fuelgx/fuel_audio.h>

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <vector>

namespace fuelgx
{

constexpr uint32_t kProceduralPackMagic   = 0x324D5046u; // "FPM2"
constexpr uint16_t kProceduralPackVersion = 4u;
constexpr uint32_t kProceduralMaxClips    = 128u;
constexpr uint32_t kProceduralHeaderBytes = 32u;
constexpr uint32_t kProceduralEntryBytes  = 48u;

enum class ProceduralLayer : uint8_t
{
    Pad     = 0, // Held chords without a beat, loops without a seam
    Harmony = 1, // Guitars, piano
    Bass    = 2,
    Drums   = 3,
    Count   = 4,
};

enum ProceduralMoodFlags : uint16_t
{
    kProcMoodDay      = 0x0001u,
    kProcMoodNight    = 0x0002u,
    kProcMoodDawnDusk = 0x0004u,
    kProcMoodHighAlt  = 0x0008u,
    kProcMoodForest   = 0x0010u,
    kProcMoodStorm    = 0x0020u,
    kProcMoodSnow     = 0x0040u,
};

enum ProceduralClipFlags : uint16_t
{
    kProcClipSolo = 0x0001u, // Can play without drums and bass
    kProcClipRaw  = 0x0002u, // Cut from the file as it is, not separated
    kProcClipPlace = 0x0004u, // Belongs to its moods and is hardly ever heard elsewhere
};

struct ProceduralPackHeader
{
    uint32_t magic = 0u;
    uint16_t version = 0u;
    uint16_t clipCount = 0u;
    uint32_t sampleRate = 0u;
    uint32_t totalFileBytes = 0u;
    uint32_t directoryCrc32 = 0u;
    uint32_t barFramesQ8[2] = {}; // Length of a bar of each song, in 1/256 frame
};

struct ProceduralClip
{
    uint32_t nameCrc = 0u;
    ProceduralLayer layer = ProceduralLayer::Pad;
    uint8_t channels = 1u;
    uint8_t song = 0u;       // 0 freeride, 1 MENU: clips of two songs only meet through a pad, as their tempos differ
    uint8_t energy = 0u;     // 0 calm, 1 driving, 2 full
    uint16_t moodMask = 0u;
    uint16_t gainQ8 = 256u;
    uint32_t dataOffset = 0u;
    uint32_t dataBytes = 0u;
    uint32_t frameCount = 0u;
    uint32_t firstBar = 0u;  // Frame of the first downbeat; what is before it is for the crossfade
    uint16_t bars = 0u;      // 0 for pads
    uint16_t flags = 0u;
    uint32_t fits[4] = {};   // Bit n: may sound together with clip n; for two guitars: may follow it

    bool Fits(uint32_t clip) const { return ((fits[clip / 32u] >> (clip % 32u)) & 1u) != 0u; }
};

// Live Free-Ride world state sampled at ~4 Hz from WorldSoundInput / weather / terrain.
struct ProceduralMusicTelemetry
{
    float speedMps = 0.0f;       // Vehicle speed (m/s)
    float altitudeMeters = 0.0f; // Camera/vehicle elevation Y (m)
    float hourOfDay = 12.0f;     // [0..24)
    float cloud = 0.0f;          // [0..1]
    float rain = 0.0f;           // [0..1]
    float snow = 0.0f;           // [0..1]
    float windMps = 0.0f;        // Wind speed (m/s)
    float trees = 0.0f;          // [0..1] forest density
    float meadow = 0.0f;         // [0..1] meadow openness
    bool offRoad = false;        // > 10 m from road
    bool tornado = false;        // Nearby tornado disaster
};

struct ProceduralMusicStats
{
    uint64_t framesGenerated = 0u;
    uint32_t sections = 0u;      // Sections begun
    uint32_t clipsStarted = 0u;
    uint32_t activeVoices = 0u;  // Clips being decoded
    uint32_t reads = 0u;         // From the card
    // Where the time of the thread went, with what interrupted it; Vita only
    uint32_t readMicros = 0u, clipMicros = 0u, mixMicros = 0u;
    // How near it came to a gap. Vita only: the longest single read, and the longest time beyond what it asked for in
    // which the thread did not get on otherwise (no core for it)
    uint32_t readMicrosMax = 0u, heldMicrosMax = 0u;
    uint32_t lowestFrames = 0u;  // The least there was in the ring since it was full for the first time
    float filterCutoffHz = 0.0f; // Of pads and harmony
    uint8_t song = 0u;
    uint8_t level = 0u;          // 0 pad, 1 and harmony, 2 and drums, 3 and bass, 4 full
    int16_t clip[static_cast<size_t>(ProceduralLayer::Count)] = {-1, -1, -1, -1}; // What each layer plays
    uint32_t clipBar[static_cast<size_t>(ProceduralLayer::Count)] = {};           // The bar of the clip it began with
};

// Checks and reads header and directory (the first kProceduralHeaderBytes + clipCount * kProceduralEntryBytes bytes).
bool ParseProceduralPackDirectory(const uint8_t* bytes, size_t byteCount, uint64_t totalFileBytes,
                                  ProceduralPackHeader* outHeader, std::vector<ProceduralClip>* outClips);

// IEEE 802.3 CRC-32 helper matching `zlib.crc32` in `tools/build_procedural_music.py`.
uint32_t ProceduralCrc32(const uint8_t* data, size_t size);

class ProceduralMusicPlayer
{
public:
    ProceduralMusicPlayer();
    ~ProceduralMusicPlayer();

    ProceduralMusicPlayer(const ProceduralMusicPlayer&) = delete;
    ProceduralMusicPlayer& operator=(const ProceduralMusicPlayer&) = delete;

    // Opens `packPath` (`ux0:data/fuel/MUSIC/freeride_proc.pack`), attaches its MusicRing to `mixer`, and starts the
    // low-priority background generator thread on PS Vita. On failure (e.g. missing pack), frees all memory and leaves
    // the previous MusicRing attached to `mixer`.
    bool Open(AudioMixer* mixer, const char* packPath, uint32_t seed = 1u);

    // Opens a pack image directly from memory (used by host unit tests).
    bool OpenMemory(AudioMixer* mixer, const uint8_t* packBytes, size_t packSize, uint32_t seed = 1u);

    // Stops the worker thread, closes the pack file, restores the mixer's previous MusicRing, and frees 100% of heap
    // memory (`HeapBytesUsed() == 0`). Called automatically when the option is turned OFF or when a race loads.
    void Close();

    // High-level lifecycle helper for the game loop:
    //   - When `wantActive == false`: calls Close() immediately (0 heap, 0 thread) and clears any missing-pack latch.
    //   - When `wantActive == true`: opens `packPath` once; if `packPath` is missing on disk, latches the miss without
    //     allocating heap or polling `open()` on subsequent frames until `wantActive` goes false again.
    // Returns true when procedural Free-Ride music is actively running and owning the mixer's MusicRing.
    bool SetActive(bool wantActive, AudioMixer* mixer, const char* packPath, uint32_t seed = 1u,
                   const char* otherPath = nullptr); // the pack that came with the program, when there is none at `packPath`

    bool IsOpen() const { return impl_ != nullptr; }
    bool MissingPackLatched() const { return missingPack_; }

    // Updates live world telemetry (safe to call from the game thread at any rate).
    void SetTelemetry(const ProceduralMusicTelemetry& telemetry);

    // Fades the output out or in within a quarter of a second.
    void SetMuted(bool muted);

    // On host builds (where no background Vita thread is spawned), generates audio ahead into MusicRing.
    // Does nothing when OFF (`!IsOpen()`) or on PS Vita.
    void Pump(uint32_t maxFrames = 0u);

    // Exact dynamic heap bytes owned by this instance (`0` when OFF or closed; `< 256 KiB` when ON).
    size_t HeapBytesUsed() const;

    ProceduralMusicStats GetStats() const;

    // Pieces of the mixer in which this music was not there in time, since the program began
    uint32_t Underruns() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    bool missingPack_ = false;
    uint32_t underruns_ = 0u; // Of the times it was open before
};

} // namespace fuelgx
