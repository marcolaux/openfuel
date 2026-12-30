// Copy of 16-bit indices with a base added: the ground and the plants rewrite their index lists of every frame into GPU
// memory, a few hundred thousand of them. NEON, sixteen at a time. Portable, host-tested.
#pragma once

#include <stdint.h>

#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

namespace fuelgx
{

// dst[i] = (uint16_t)(src[i] + base) for i < count; returns dst + count. The two must not overlap.
inline uint16_t* RebaseIndices(uint16_t* dst, const uint16_t* src, uint32_t count, uint32_t base)
{
    uint32_t i = 0u;
#ifdef __ARM_NEON
    const uint16x8_t add = vdupq_n_u16(static_cast<uint16_t>(base));
    for (; i + 16u <= count; i += 16u)
    {
        const uint16x8_t a = vaddq_u16(vld1q_u16(src + i), add), b = vaddq_u16(vld1q_u16(src + i + 8u), add);
        vst1q_u16(dst + i, a);
        vst1q_u16(dst + i + 8u, b);
    }
#endif
    for (; i < count; ++i)
        dst[i] = static_cast<uint16_t>(src[i] + base);
    return dst + count;
}

} // namespace fuelgx
