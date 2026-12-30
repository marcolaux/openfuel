#include "user_music_sound.h"

#include "user_music_files.h"

#include <math.h>
#include <string.h>

#include <algorithm>

#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

namespace fuelgx
{
namespace usermusic
{

namespace
{

float Sample(const uint8_t* p, int format)
{
    switch (format)
    {
        case UM_FLOAT:
        {
            float v;
            memcpy(&v, p, 4u);
            return v > -8.0f && v < 8.0f ? v : 0.0f; // A WAV may hold anything, NaN too
        }
        case UM_S16: return static_cast<float>(static_cast<int16_t>(p[0] | (p[1] << 8))) * (1.0f / 32768.0f);
        case UM_S32:
        {
            int32_t v;
            memcpy(&v, p, 4u);
            return static_cast<float>(v) * (1.0f / 2147483648.0f);
        }
        case kPcmU8: return (static_cast<float>(p[0]) - 128.0f) * (1.0f / 128.0f);
        case kPcmS24:
            return static_cast<float>(static_cast<int32_t>((uint32_t(p[0]) << 8) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 24))) *
                   (1.0f / 2147483648.0f);
        case kPcmF64:
        {
            double v;
            memcpy(&v, p, 8u);
            return v > -8.0 && v < 8.0 ? static_cast<float>(v) : 0.0f;
        }
    }
    return 0.0f;
}

uint32_t BytesOf(int format)
{
    return format == UM_S16 ? 2u : format == kPcmU8 ? 1u : format == kPcmS24 ? 3u : format == kPcmF64 ? 8u : 4u;
}

} // namespace

void ToStereo(const void* const* planes, int format, bool planar, uint32_t channels, uint32_t from, uint32_t count, float* out)
{
    const uint32_t bytes = BytesOf(format), step = planar ? bytes : bytes * channels;
    // The usual ones without a call for each sample
    if (channels == 2u && planar && format == UM_FLOAT)
    {
        const float *l = static_cast<const float*>(planes[0]) + from, *r = static_cast<const float*>(planes[1]) + from;
        uint32_t i = 0u;
#ifdef __ARM_NEON
        for (; i + 4u <= count; i += 4u)
        {
            const float32x4x2_t v = {{vld1q_f32(l + i), vld1q_f32(r + i)}};
            vst2q_f32(out + i * 2u, v);
        }
#endif
        for (; i < count; ++i)
            out[i * 2u] = l[i], out[i * 2u + 1u] = r[i];
        return;
    }
    if (channels == 2u && !planar && format == UM_S16)
    {
        const uint8_t* p = static_cast<const uint8_t*>(planes[0]) + from * step;
        uint32_t i = 0u;
#ifdef __ARM_NEON
        for (; i + 8u <= count * 2u; i += 8u)
        {
            const int16x8_t v = vreinterpretq_s16_u8(vld1q_u8(p + i * 2u));
            vst1q_f32(out + i, vcvtq_n_f32_s32(vmovl_s16(vget_low_s16(v)), 15));
            vst1q_f32(out + i + 4u, vcvtq_n_f32_s32(vmovl_s16(vget_high_s16(v)), 15));
        }
#endif
        for (; i < count * 2u; ++i)
            out[i] = static_cast<float>(static_cast<int16_t>(p[i * 2u] | (p[i * 2u + 1u] << 8))) * (1.0f / 32768.0f);
        return;
    }
    // Left, right, centre, bass, then pairs behind and beside; the bass is left out, as is usual
    static const float weights[UM_MAX_CHANNELS + 1][UM_MAX_CHANNELS][2] = {
        {},
        {{1, 1}},
        {{1, 0}, {0, 1}},
        {{1, 0}, {0, 1}, {.7f, .7f}},
        {{1, 0}, {0, 1}, {.7f, 0}, {0, .7f}},
        {{1, 0}, {0, 1}, {.7f, .7f}, {.7f, 0}, {0, .7f}},
        {{1, 0}, {0, 1}, {.7f, .7f}, {0, 0}, {.7f, 0}, {0, .7f}},
        {{1, 0}, {0, 1}, {.7f, .7f}, {0, 0}, {.5f, .5f}, {.7f, 0}, {0, .7f}},
        {{1, 0}, {0, 1}, {.7f, .7f}, {0, 0}, {.7f, 0}, {0, .7f}, {.7f, 0}, {0, .7f}},
    };
    float sum = 0.0f;
    for (uint32_t c = 0u; c < channels; ++c)
        sum += weights[channels][c][0];
    const float scale = 1.0f / std::max(1.0f, sum * 0.8f); // Not all are loud at the same moment; the mixer limits the rest
    memset(out, 0, count * 2u * sizeof(float));
    for (uint32_t c = 0u; c < channels; ++c)
    {
        const float l = weights[channels][c][0] * scale, r = weights[channels][c][1] * scale;
        if (l == 0.0f && r == 0.0f)
            continue;
        const uint8_t* p = planar ? static_cast<const uint8_t*>(planes[c]) + from * step
                                  : static_cast<const uint8_t*>(planes[0]) + from * step + c * bytes;
        for (uint32_t i = 0u; i < count; ++i, p += step)
        {
            const float v = Sample(p, format);
            out[i * 2u] += v * l;
            out[i * 2u + 1u] += v * r;
        }
    }
}

void Resampler::Clear()
{
    memset(history_, 0, sizeof(history_));
    next_ = 0u;
    phase_ = 0u;
}

void Resampler::SetRate(uint32_t rate)
{
    Clear();
    if (rate == rate_)
        return;
    rate_ = rate;
    uint32_t a = kTo, b = rate;
    while (b != 0u)
    {
        const uint32_t t = a % b;
        a = b, b = t;
    }
    up_ = kTo / a;
    down_ = rate / a;
    // More taps for a rate above 48 kHz, as many as the low-pass gets longer
    const float ratio = std::max(1.0f, static_cast<float>(rate) / static_cast<float>(kTo));
    taps_ = std::min(kMostTaps, static_cast<uint32_t>(32.0f * ratio + 7.0f) & ~7u);
    phases_ = std::min(up_, kTable / taps_); // Rates that go together badly with 48,000 take the nearest one
    const float cut = 0.5f / ratio * 0.94f; // Of the rate of the file
    const float half = static_cast<float>(taps_) * 0.5f;
    for (uint32_t p = 0u; p < phases_; ++p)
    {
        float* t = table_ + p * taps_;
        const float shift = static_cast<float>(p) / static_cast<float>(phases_);
        float sum = 0.0f;
        for (uint32_t i = 0u; i < taps_; ++i)
        {
            const float x = static_cast<float>(i) - (half - 1.0f) - shift;
            const float s = x == 0.0f ? 2.0f * cut : sinf(6.2831853f * cut * x) / (3.14159265f * x);
            const float w = x / half;
            // Blackman, a little narrower
            t[i] = w > -1.0f && w < 1.0f ? s * (0.42f + 0.5f * cosf(3.14159265f * w) + 0.08f * cosf(6.2831853f * w)) : 0.0f;
            sum += t[i];
        }
        for (uint32_t i = 0u; i < taps_; ++i)
            t[i] /= sum;
    }
}

uint32_t Resampler::Process(const float* in, uint32_t count, float* out)
{
    if (rate_ == kTo || rate_ == 0u)
    {
        memcpy(out, in, count * 2u * sizeof(float));
        return count;
    }
    // history_: the last taps_ - 1 frames, then the new ones
    const uint32_t before = taps_ - 1u;
    memcpy(history_ + before * 2u, in, count * 2u * sizeof(float));
    uint32_t made = 0u;
    while (next_ < count)
    {
        const float* x = history_ + next_ * 2u;
        const float* t = table_ + (up_ == phases_ ? phase_ : static_cast<uint32_t>(uint64_t(phase_) * phases_ / up_)) * taps_;
#ifdef __ARM_NEON
        // Eight taps at once (there are always whole eights), in sums of their own: one would wait for its last addition
        float32x4_t l = vdupq_n_f32(0.0f), r = l, l2 = l, r2 = l;
        for (uint32_t i = 0u; i < taps_; i += 8u)
        {
            const float32x4x2_t v = vld2q_f32(x + i * 2u), w = vld2q_f32(x + i * 2u + 8u);
            const float32x4_t c = vld1q_f32(t + i), d = vld1q_f32(t + i + 4u);
            l = vmlaq_f32(l, v.val[0], c);
            r = vmlaq_f32(r, v.val[1], c);
            l2 = vmlaq_f32(l2, w.val[0], d);
            r2 = vmlaq_f32(r2, w.val[1], d);
        }
        l = vaddq_f32(l, l2);
        r = vaddq_f32(r, r2);
        const float32x2_t both = vpadd_f32(vadd_f32(vget_low_f32(l), vget_high_f32(l)), vadd_f32(vget_low_f32(r), vget_high_f32(r)));
        vst1_f32(out + made * 2u, both);
#else
        float l = 0.0f, r = 0.0f;
        for (uint32_t i = 0u; i < taps_; ++i)
            l += x[i * 2u] * t[i], r += x[i * 2u + 1u] * t[i];
        out[made * 2u] = l, out[made * 2u + 1u] = r;
#endif
        ++made;
        phase_ += down_;
        for (; phase_ >= up_; phase_ -= up_) // Once or not at all below 48 kHz; the Vita has no instruction to divide
            ++next_;
    }
    next_ -= count;
    memmove(history_, history_ + count * 2u, before * 2u * sizeof(float));
    return made;
}

void ToPcm16(const float* lr, uint32_t frames, int16_t* out)
{
    const uint32_t n = frames * 2u;
    uint32_t i = 0u;
#ifdef __ARM_NEON
    for (; i + 8u <= n; i += 8u) // As a number with 31 bits behind the point: it saturates by itself
    {
        const int32x4_t a = vcvtq_n_s32_f32(vld1q_f32(lr + i), 31), b = vcvtq_n_s32_f32(vld1q_f32(lr + i + 4u), 31);
        vst1q_s16(out + i, vcombine_s16(vqrshrn_n_s32(a, 16), vqrshrn_n_s32(b, 16)));
    }
#endif
    for (; i < n; ++i)
    {
        const float v = lr[i] * 32768.0f;
        out[i] = static_cast<int16_t>(v >= 32767.0f ? 32767.0f : v <= -32768.0f ? -32768.0f : v + (v >= 0.0f ? 0.5f : -0.5f));
    }
}

} // namespace usermusic
} // namespace fuelgx
