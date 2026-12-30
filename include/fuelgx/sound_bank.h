// fuelgx/sound_bank.h
//
// Samples of the game's sound effects in memory. They are shared by everybody who plays them, counted, and read by a
// thread of their own, so that a frame never waits for the memory card. See docs/GAME_AUDIO.md.
#pragma once

#include <fuelgx/fuel_audio.h>
#include <fuelgx/world_streaming.h>

#include <memory>

namespace fuelgx
{

// Where a sample is and what it is (Sound_Z). The archive's path and index must outlive the bank.
struct SoundRef
{
    const char* archivePath = nullptr;
    const StreamIndexTable* index = nullptr;
    uint32_t linkId = 0u;     // 0 = none
    uint32_t bytes = 0u;      // 0 = not known
    uint32_t sampleRate = 0u;
    uint16_t flags = 0u;      // SoundZFlags
    uint32_t fileOffset = 0u; // not 0: `bytes` of 16-bit PCM lie here, in an archive without a stream index
};

struct SoundBankStats
{
    uint32_t samples = 0u, loading = 0u;
    uint32_t failed = 0u; // Missing in the archive or not 16 bit
    uint32_t pcmBytes = 0u, adpcmBytes = 0u;
};

class SoundBank
{
public:
    static constexpr int kMaxSamples = 384; // 80 of all vehicles, 11 for each of 13 vehicles, 60 of the game

    SoundBank();
    ~SoundBank();
    SoundBank(const SoundBank&) = delete;
    SoundBank& operator=(const SoundBank&) = delete;

    // Samples are read by a thread on the Vita, and in LoadNow elsewhere. Stop after all voices have ended.
    bool Start();
    void Stop();

    // Everything below belongs to one thread, the game's.
    // Takes a sample into use and has it loaded if need be; -1 when the bank is full. `exact`: PCM instead of ADPCM.
    int Acquire(const SoundRef& sound, bool exact);
    void AddUser(int sample);
    void Release(int sample);
    // Frees what nobody uses. The voices of released samples must have been stopped.
    void Sweep();
    // Where there is no thread, reads what was asked for. Nothing on the Vita.
    void LoadNow();

    bool Ready(int sample) const;
    bool Looping(int sample) const;
    bool Stereo(int sample) const;
    float Seconds(int sample) const; // 0 while not ready
    // Voice of a sample that is ready. A stereo sample has its right side in a second voice, which `right` receives.
    VoiceId Play(AudioMixer::Batch& batch, int sample, bool loop, float gain, float pitch, float pan,
                 VoiceId* right = nullptr) const;

    SoundBankStats Stats() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace fuelgx
