// The loops of ProceduralMusicPlayer that run for every sample. Each one is a NEON part followed by a plain loop for the
// rest, which is all of it where there is no NEON. Both calculate the same in the same order, so the sound does not depend
// on which one ran; sums that would round differently in another order are written out for that reason.
#pragma once

#include <fuelgx/fuel_audio.h>

#include <algorithm>
#include <math.h>
#include <stdint.h>
#include <string.h>

#ifdef __ARM_NEON
#include <arm_neon.h>
#endif
#ifdef __ARM_FEATURE_SAT
#include <arm_acle.h>
#endif

namespace fuelgx
{
namespace procmix
{

// ---- Xbox ADPCM: what a nibble does at each of the 89 step sizes, looked up instead of worked out ----------------------

struct AdpcmTable
{
    static constexpr uint32_t kRowBits = 11u; // Below: the next row (step index * 16); above: the difference, with its sign
    int32_t entry[89u * 16u] = {};

    constexpr AdpcmTable()
    {
        constexpr int32_t kStep[89] = {
            7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118,
            130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060,
            1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484,
            7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767};
        for (int32_t index = 0; index < 89; ++index)
        {
            for (int32_t nibble = 0; nibble < 16; ++nibble)
            {
                const int32_t step = kStep[index];
                int32_t diff = (step >> 3) + ((nibble & 1) != 0 ? step >> 2 : 0) + ((nibble & 2) != 0 ? step >> 1 : 0) +
                               ((nibble & 4) != 0 ? step : 0);
                diff = (nibble & 8) != 0 ? -diff : diff;
                int32_t next = index + ((nibble & 7) < 4 ? -1 : ((nibble & 7) - 3) * 2);
                next = next < 0 ? 0 : (next > 88 ? 88 : next);
                entry[index * 16 + nibble] = diff * (1 << kRowBits) + next * 16;
            }
        }
    }
};
inline constexpr AdpcmTable kAdpcm;

struct AdpcmState
{
    int32_t value;
    uint32_t row;

    explicit AdpcmState(const uint8_t* head)
        : value(static_cast<int16_t>(static_cast<uint16_t>(head[0] | (head[1] << 8)))), row((head[2] > 88u ? 88u : head[2]) * 16u)
    {
    }
    int16_t Step(uint32_t nibble)
    {
        const int32_t e = kAdpcm.entry[row + nibble];
#ifdef __ARM_FEATURE_SAT
        value = __ssat(value + (e >> AdpcmTable::kRowBits), 16);
#else
        value = std::min(std::max(value + (e >> AdpcmTable::kRowBits), -32768), 32767);
#endif
        row = static_cast<uint32_t>(e) & ((1u << AdpcmTable::kRowBits) - 1u);
        return static_cast<int16_t>(value);
    }
};

// One block of kXboxAdpcmSamplesPerBlock frames; the same samples as DecodeXboxImaAdpcmMono and -Stereo
inline void DecodeMono(const uint8_t* src, int16_t* out)
{
    AdpcmState s(src);
    for (uint32_t i = 0u; i < 32u; ++i)
    {
        const uint32_t b = src[4u + i];
        out[i * 2u] = s.Step(b & 15u);
        out[i * 2u + 1u] = s.Step(b >> 4);
    }
}

inline void DecodeStereo(const uint8_t* src, int16_t* out)
{
    AdpcmState l(src), r(src + 4);
    for (const uint8_t* p = src + 8; p < src + 72; p += 8)
    {
        for (uint32_t i = 0u; i < 4u; ++i, out += 4)
        {
            const uint32_t a = p[i], b = p[i + 4u];
            out[0] = l.Step(a & 15u);
            out[1] = r.Step(b & 15u);
            out[2] = l.Step(a >> 4);
            out[3] = r.Step(b >> 4);
        }
    }
}

// ---- A clip into the mix: `mix` has left and right in turn, `send` one value for each frame ----------------------------

// `gain` changes by `step` with every frame; at most kRampFrames then.
constexpr uint32_t kRampFrames = 16u;

inline void AddStereo(const int16_t* pcm, uint32_t n, float gain, float step, float sendGain, float* mix, float* send)
{
    uint32_t i = 0u;
#ifdef __ARM_NEON
    float ramp[kRampFrames * 2u];
    if (step != 0.0f)
    {
        float g = gain;
        for (uint32_t k = 0u; k < n; ++k, g += step)
            ramp[k * 2u] = ramp[k * 2u + 1u] = g;
    }
    float32x4_t g0 = vdupq_n_f32(gain), g1 = g0;
    for (; i + 4u <= n; i += 4u)
    {
        const int16x8_t s = vld1q_s16(pcm + i * 2u);
        if (step != 0.0f)
        {
            g0 = vld1q_f32(ramp + i * 2u);
            g1 = vld1q_f32(ramp + i * 2u + 4u);
        }
        const float32x4_t a = vmulq_f32(vcvtq_f32_s32(vmovl_s16(vget_low_s16(s))), g0);
        const float32x4_t b = vmulq_f32(vcvtq_f32_s32(vmovl_s16(vget_high_s16(s))), g1);
        float* const m = mix + i * 2u;
        vst1q_f32(m, vaddq_f32(vld1q_f32(m), a));
        vst1q_f32(m + 4, vaddq_f32(vld1q_f32(m + 4), b));
        if (sendGain != 0.0f)
        {
            const float32x4_t both = vcombine_f32(vpadd_f32(vget_low_f32(a), vget_high_f32(a)), vpadd_f32(vget_low_f32(b), vget_high_f32(b)));
            vst1q_f32(send + i, vaddq_f32(vld1q_f32(send + i), vmulq_n_f32(both, sendGain)));
        }
    }
    if (step != 0.0f && i < n)
        gain = ramp[i * 2u];
#endif
    for (; i < n; ++i, gain += step)
    {
        const float l = static_cast<float>(pcm[i * 2u]) * gain, r = static_cast<float>(pcm[i * 2u + 1u]) * gain;
        mix[i * 2u] += l;
        mix[i * 2u + 1u] += r;
        send[i] += (l + r) * sendGain;
    }
}

inline void AddMono(const int16_t* pcm, uint32_t n, float gain, float step, float sendGain, float* mix, float* send)
{
    uint32_t i = 0u;
#ifdef __ARM_NEON
    float ramp[kRampFrames];
    if (step != 0.0f)
    {
        float g = gain;
        for (uint32_t k = 0u; k < n; ++k, g += step)
            ramp[k] = g;
    }
    float32x4_t g0 = vdupq_n_f32(gain);
    for (; i + 4u <= n; i += 4u)
    {
        if (step != 0.0f)
            g0 = vld1q_f32(ramp + i);
        const float32x4_t v = vmulq_f32(vcvtq_f32_s32(vmovl_s16(vld1_s16(pcm + i))), g0);
        const float32x4x2_t both = vzipq_f32(v, v);
        float* const m = mix + i * 2u;
        vst1q_f32(m, vaddq_f32(vld1q_f32(m), both.val[0]));
        vst1q_f32(m + 4, vaddq_f32(vld1q_f32(m + 4), both.val[1]));
        if (sendGain != 0.0f)
            vst1q_f32(send + i, vaddq_f32(vld1q_f32(send + i), vmulq_n_f32(vaddq_f32(v, v), sendGain)));
    }
    if (step != 0.0f && i < n)
        gain = ramp[i];
#endif
    for (; i < n; ++i, gain += step)
    {
        const float v = static_cast<float>(pcm[i]) * gain;
        mix[i * 2u] += v;
        mix[i * 2u + 1u] += v;
        send[i] += 2.0f * v * sendGain;
    }
}

// ---- A small room around everything: four delay lines at half rate, each fed by all of them ----------------------------

struct Room
{
    static constexpr uint32_t kLine = 2048u;                               // Frames of a line, at half rate
    static constexpr uint32_t kSteps = 256u;                               // Of one call; a part of kLine
    static constexpr uint32_t kLength[4] = {1123u, 1373u, 1637u, 1949u};   // All longer than a call: what comes out is known

    int16_t line[4][kLine] = {};
    float damp[4] = {};
    float last[2] = {};
    uint32_t pos = 0u;

    // `send`: 2 * kSteps frames. `wet`: as many, left and right in turn.
    void Run(const float* send, float* wet)
    {
        int16_t heard[4][kSteps];
        for (uint32_t i = 0u; i < 4u; ++i)
        {
            const uint32_t from = (pos + kLine - kLength[i]) % kLine;
            const uint32_t n = kLine - from < kSteps ? kLine - from : kSteps;
            memcpy(heard[i], line[i] + from, n * sizeof(int16_t));
            memcpy(heard[i] + n, line[i], (kSteps - n) * sizeof(int16_t));
        }
        float v[kSteps][4];
        uint32_t t = 0u;
#ifdef __ARM_NEON
        float32x4_t d = vld1q_f32(damp);
        for (; t < kSteps; t += 4u)
        {
            const int16x4x2_t ab = vzip_s16(vld1_s16(heard[0] + t), vld1_s16(heard[1] + t));
            const int16x4x2_t cd = vzip_s16(vld1_s16(heard[2] + t), vld1_s16(heard[3] + t));
            const int32x2x2_t x = vzip_s32(vreinterpret_s32_s16(ab.val[0]), vreinterpret_s32_s16(cd.val[0]));
            const int32x2x2_t y = vzip_s32(vreinterpret_s32_s16(ab.val[1]), vreinterpret_s32_s16(cd.val[1]));
            const int16x4_t four[4] = {vreinterpret_s16_s32(x.val[0]), vreinterpret_s16_s32(x.val[1]), vreinterpret_s16_s32(y.val[0]),
                                       vreinterpret_s16_s32(y.val[1])};
            for (uint32_t k = 0u; k < 4u; ++k)
            {
                const float32x4_t out = vmulq_n_f32(vcvtq_f32_s32(vmovl_s16(four[k])), 1.0f / 32768.0f);
                d = vaddq_f32(d, vmulq_n_f32(vsubq_f32(out, d), 0.42f));
                vst1q_f32(v[t + k], d);
            }
        }
        vst1q_f32(damp, d);
#endif
        for (; t < kSteps; ++t)
        {
            for (uint32_t i = 0u; i < 4u; ++i)
            {
                damp[i] += 0.42f * (static_cast<float>(heard[i][t]) * (1.0f / 32768.0f) - damp[i]);
                v[t][i] = damp[i];
            }
        }

        float next[kSteps + 1u][2]; // [0]: of the call before
        next[0][0] = last[0];
        next[0][1] = last[1];
        t = 0u;
#ifdef __ARM_NEON
        const float32x4_t most = vdupq_n_f32(0.99f), least = vdupq_n_f32(-0.99f);
        for (; t < kSteps; t += 4u)
        {
            const float32x4x4_t w = vld4q_f32(v[t]);
            const float32x4x2_t s = vld2q_f32(send + t * 2u);
            const float32x4_t in = vmulq_n_f32(vaddq_f32(s.val[0], s.val[1]), 0.5f);
            const float32x4_t half = vmulq_n_f32(vaddq_f32(vaddq_f32(vaddq_f32(w.val[0], w.val[1]), w.val[2]), w.val[3]), 0.5f);
            for (uint32_t i = 0u; i < 4u; ++i)
            {
                const float32x4_t x = vaddq_f32(in, vmulq_n_f32(vsubq_f32(w.val[i], half), 0.80f));
                vst1_s16(line[i] + pos + t, vmovn_s32(vcvtq_s32_f32(vmulq_n_f32(vminq_f32(vmaxq_f32(x, least), most), 32767.0f))));
            }
            const float32x4x2_t n = {{vsubq_f32(w.val[0], w.val[2]), vsubq_f32(w.val[1], w.val[3])}};
            vst2q_f32(next[t + 1u], n);
        }
#endif
        for (; t < kSteps; ++t)
        {
            const float in = 0.5f * (send[t * 2u] + send[t * 2u + 1u]);
            const float half = 0.5f * (v[t][0] + v[t][1] + v[t][2] + v[t][3]);
            for (uint32_t i = 0u; i < 4u; ++i)
            {
                const float x = in + 0.80f * (v[t][i] - half);
                line[i][pos + t] = static_cast<int16_t>((x < -0.99f ? -0.99f : (x > 0.99f ? 0.99f : x)) * 32767.0f);
            }
            next[t + 1u][0] = v[t][0] - v[t][2];
            next[t + 1u][1] = v[t][1] - v[t][3];
        }
        pos = (pos + kSteps) % kLine;
        last[0] = next[kSteps][0];
        last[1] = next[kSteps][1];

        // Back to the full rate: every other frame lies half way
        t = 0u;
#ifdef __ARM_NEON
        for (; t < kSteps; ++t)
        {
            const float32x2_t a = vld1_f32(next[t]), b = vld1_f32(next[t + 1u]);
            vst1q_f32(wet + t * 4u, vcombine_f32(a, vmul_n_f32(vadd_f32(a, b), 0.5f)));
        }
#endif
        for (; t < kSteps; ++t)
        {
            for (uint32_t c = 0u; c < 2u; ++c)
            {
                wet[t * 4u + c] = next[t][c];
                wet[t * 4u + 2u + c] = 0.5f * (next[t][c] + next[t + 1u][c]);
            }
        }
    }
};

// ---- The way out -------------------------------------------------------------------------------------------------------

struct LowPass // Biquad; b1 = 2 * b0, b2 = b0
{
    float b0 = 1.0f, a1 = 0.0f, a2 = 0.0f;
};

// In place, left and right in turn. `state`: both sides of the first delay, then of the second.
inline void Filter(const LowPass& f, float (&state)[2][2], float* mix, uint32_t frames)
{
    const float twice = 2.0f * f.b0;
    uint32_t i = 0u;
#ifdef __ARM_NEON
    float32x2_t s0 = vld1_f32(state[0]), s1 = vld1_f32(state[1]);
    const float32x2_t b0 = vdup_n_f32(f.b0), b1 = vdup_n_f32(twice), a1 = vdup_n_f32(f.a1), a2 = vdup_n_f32(f.a2);
    for (; i < frames; ++i)
    {
        const float32x2_t x = vld1_f32(mix + i * 2u), bx = vmul_f32(b0, x);
        const float32x2_t y = vadd_f32(bx, s0);
        s0 = vadd_f32(vsub_f32(vmul_f32(b1, x), vmul_f32(a1, y)), s1);
        s1 = vsub_f32(bx, vmul_f32(a2, y));
        vst1_f32(mix + i * 2u, y);
    }
    vst1_f32(state[0], s0);
    vst1_f32(state[1], s1);
#endif
    for (; i < frames; ++i)
    {
        for (uint32_t c = 0u; c < 2u; ++c)
        {
            const float x = mix[i * 2u + c];
            const float y = f.b0 * x + state[0][c];
            state[0][c] = twice * x - f.a1 * y + state[1][c];
            state[1][c] = f.b0 * x - f.a2 * y;
            mix[i * 2u + c] = y;
        }
    }
}

} // namespace procmix
} // namespace fuelgx
