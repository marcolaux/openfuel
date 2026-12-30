// The last step of our own music, for races and for Free Ride: as loud as the game's own tracks, and never above full scale.
//
// The recordings in the packs leave room for whatever may sound together. Here the sum is turned up by a fixed amount. What
// would go over the top is turned down before it is heard, 4 ms ahead and without a step; the tips of short strokes are bent by up to 2 dB
// instead, so that a drum does not press the guitars down. AudioMixer's own limiter is behind this and finds nothing to do.
#pragma once

#include <math.h>
#include <stdint.h>
#include <string.h>

#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

namespace fuelgx
{

class MusicLoudness
{
public:
    static constexpr uint32_t kPiece = 16u;           // Frames that are looked at together: half a millisecond
    static constexpr uint32_t kPieces = 8u;
    static constexpr uint32_t kDelay = kPiece * kPieces; // Frames by which the music comes out later, always the same

    // What stays straight, the highest that comes out, and what may go into the bend: there it is level
    static constexpr float kStraight = 0.70f, kTop = 0.97f, kMost = 2.0f * kTop - kStraight;

    // (a + b + c) * makeup, all with left and right in turn, `c` may be null; then `master`, which changes by `slope` with every frame.
    // `frames`: a multiple of kPiece. Returns `master` after the last one.
    float Run(const float* a, const float* b, const float* c, float makeup, float master, float slope, uint32_t frames, int16_t* out)
    {
        for (uint32_t f = 0u; f < frames; f += kPiece, a += kPiece * 2u, b += kPiece * 2u, out += kPiece * 2u)
        {
            float was[kPiece * 2u];
            float* const line = line_ + at_ * kPiece * 2u;
            memcpy(was, line, sizeof(was));
            const float peak = Take(a, b, c, makeup, line);
            c = c ? c + kPiece * 2u : nullptr;
            const float to = Next(peak > kMost ? kMost / peak : 1.0f);
            master = Give(was, gain_, (to - gain_) * (1.0f / static_cast<float>(kPiece)), master, slope, out);
            gain_ = to;
        }
        return master;
    }

    float Gain() const { return gain_; } // 1 = nothing is turned down

private:
    static constexpr float kFast = 0.0060f;  // Per piece: back in some 80 ms after a stroke,
    static constexpr float kSlow = 0.00050f; // but only to where it was on average in the last second

    float line_[kDelay * 2u] = {};
    float need_[kPieces] = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f}; // The gain each piece in the line can bear
    float hold_[kPieces] = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
    float low_ = 1.0f, mean_ = 1.0f, gain_ = 1.0f;
    uint32_t at_ = 0u; // Of the oldest piece in all three

    // The gain at the end of the piece that comes out now. The lowest of nine pieces, averaged over eight: every value in the average has
    // seen the piece that comes out, so the average cannot be too high for it.
    float Next(float need)
    {
        float lowest = need;
        for (const float n : need_)
            lowest = n < lowest ? n : lowest;
        need_[at_] = need;
        const float back = low_ + (mean_ > low_ ? (mean_ - low_) * kFast : 0.0f) + (1.0f - low_) * kSlow;
        low_ = lowest < back ? lowest : back;
        mean_ += (low_ - mean_) * kSlow;
        hold_[at_] = low_;
        at_ = (at_ + 1u) % kPieces;
        float sum = 0.0f;
        for (const float h : hold_)
            sum += h;
        return sum * (1.0f / static_cast<float>(kPieces));
    }

    static float Take(const float* a, const float* b, const float* c, float makeup, float* to)
    {
        uint32_t i = 0u;
        float peak = 0.0f;
#ifdef __ARM_NEON
        float32x4_t most = vdupq_n_f32(0.0f);
        for (; i < kPiece * 2u; i += 4u)
        {
            float32x4_t x = vaddq_f32(vld1q_f32(a + i), vld1q_f32(b + i));
            x = vmulq_n_f32(c ? vaddq_f32(x, vld1q_f32(c + i)) : x, makeup);
            most = vmaxq_f32(most, vabsq_f32(x));
            vst1q_f32(to + i, x);
        }
        const float32x2_t two = vmax_f32(vget_low_f32(most), vget_high_f32(most));
        peak = vget_lane_f32(vpmax_f32(two, two), 0);
#endif
        for (; i < kPiece * 2u; ++i)
        {
            to[i] = (a[i] + b[i] + (c ? c[i] : 0.0f)) * makeup;
            const float x = fabsf(to[i]);
            peak = x > peak ? x : peak;
        }
        return peak;
    }

    static float Give(const float* from, float gain, float step, float master, float slope, int16_t* out)
    {
        constexpr float kBend = 0.25f / (kTop - kStraight);
        uint32_t i = 0u;
#ifdef __ARM_NEON
        if (master + slope == master) // Nearly always: neither coming nor going
        {
            const float32x4_t none = vdupq_n_f32(0.0f), straight = vdupq_n_f32(kStraight);
            const float32x2_t first = vdup_n_f32(gain), second = vdup_n_f32(gain + step);
            float32x4_t g = vcombine_f32(first, second);
            const float32x4_t on = vdupq_n_f32(2.0f * step);
            for (; i < kPiece; i += 2u, g = vaddq_f32(g, on))
            {
                const float32x4_t x = vmulq_f32(vld1q_f32(from + i * 2u), g), size = vabsq_f32(x);
                const float32x4_t over = vmaxq_f32(vsubq_f32(size, straight), none);
                const float32x4_t y = vsubq_f32(size, vmulq_n_f32(vmulq_f32(over, over), kBend));
                const float32x4_t v = vmulq_n_f32(vbslq_f32(vcltq_f32(x, none), vnegq_f32(y), y), master * 32767.0f);
                vst1_s16(out + i * 2u, vqmovn_s32(vcvtq_s32_f32(v)));
            }
        }
#endif
        for (; i < kPiece; ++i)
        {
            master += slope;
            const float g = gain + step * static_cast<float>(i);
            for (uint32_t c = i * 2u; c < i * 2u + 2u; ++c)
            {
                const float x = from[c] * g, size = fabsf(x), over = size > kStraight ? size - kStraight : 0.0f;
                const float y = (size - over * over * kBend) * master * 32767.0f;
                out[c] = static_cast<int16_t>(x < 0.0f ? -y : y);
            }
        }
        return master;
    }
};

} // namespace fuelgx
