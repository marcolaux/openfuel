#pragma once
// The sound of the race start flight: two Sound_Z records of RTC/TELEPORT_HELICO.DPC, started and stopped by the events of
// the cutscene. See docs/MENUS.md, "Race start".

#include "fuelgx/sound_bank.h"

#include <cstddef>
#include <cstdint>

namespace fuelgx
{

constexpr uint32_t kFlightTrackSound = 0x9435370Fu; // 18 s, stereo: from the start, stopped at the end
constexpr uint32_t kFlightShotSound = 0xF1B3892Bu;  // 1.1 s, mono
constexpr float kFlightShotAt = 12.267f, kFlightTrackEnd = 16.667f;

// Where Sound_Z records lie in an archive without a stream index. False when one is not there.
bool FindArchiveSounds(const char* path, const uint32_t* links, SoundRef* const* sounds, size_t count);
bool FindFlightSounds(const char* path, SoundRef* track, SoundRef* shot);

class FlightSound
{
public:
    // Every picture. While `flying` the samples are held and played by the flight's time (they start once the time runs);
    // otherwise the voices end and the samples go. `path` must stay valid.
    void Step(AudioMixer& mixer, SoundBank& bank, bool flying, float time, const char* path);
    bool held() const { return held_; }
    bool trackPlayed() const { return trackPlayed_; }

private:
    int track_ = -1, shot_ = -1;
    VoiceId voices_[3] = {kInvalidVoiceId, kInvalidVoiceId, kInvalidVoiceId}; // track left and right, shot
    bool held_ = false, trackPlayed_ = false, shotPlayed_ = false;
};

} // namespace fuelgx
