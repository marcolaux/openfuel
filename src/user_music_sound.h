// From the samples of a decoder to 48 kHz in stereo.
#pragma once

#include <stdint.h>

#include "user_music_module/user_music_module.h"

namespace fuelgx
{
namespace usermusic
{

// One piece of samples to stereo between -1 and 1; more channels are mixed down. `format`: UM_* or kPcm*.
// `from`, `count`: frames. `planes` as in UmPcm.
void ToStereo(const void* const* planes, int format, bool planar, uint32_t channels, uint32_t from, uint32_t count, float* outLR);

class Resampler
{
public:
    static constexpr uint32_t kTo = 48000u;
    static constexpr uint32_t kIn = 256u;         // Frames at once
    static constexpr uint32_t kMostTaps = 128u;
    static constexpr uint32_t kTable = 10240u;
    // The most that Process gives for one frame: 48,000 / 7,000 of them, and one
    static constexpr uint32_t kMostOut = 8u;

    // The table takes some milliseconds on the Vita when the rate is a new one
    void SetRate(uint32_t rate);
    uint32_t Rate() const { return rate_; }
    void Clear(); // Silence before what comes now
    // Takes `count` frames (at most kIn), gives up to count * kMostOut
    uint32_t Process(const float* inLR, uint32_t count, float* outLR);

private:
    uint32_t rate_ = 0u, taps_ = 0u, phases_ = 1u;
    uint32_t up_ = 1u, down_ = 1u; // 48,000 / rate as a fraction
    uint32_t next_ = 0u;           // Of the next frame to give: how many frames of the input it lies ahead, and
    uint32_t phase_ = 0u;          // the rest, in up_-ths
    float history_[(kMostTaps + kIn) * 2u];
    float table_[kTable + 8u];
};

void ToPcm16(const float* lr, uint32_t frames, int16_t* out);

} // namespace usermusic
} // namespace fuelgx
