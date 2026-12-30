#pragma once
// src/vehicle_effects_math.h: small helpers shared by vehicle_effects.cpp and screen_effects.cpp
#include <algorithm>
#include <cstdint>
#include <cstring>

namespace fuelgx
{

inline float Lerp(float a, float b, float t) { return a + (b - a) * t; }
inline float Clamp(float v, float lo, float hi) { return std::min(std::max(v, lo), hi); }

inline float Random01(uint32_t* state)
{
    uint32_t x = *state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return static_cast<float>(x >> 8) * (1.0f / 16777216.0f);
}

inline uint16_t Half(float v)
{
    uint32_t bits = 0u;
    std::memcpy(&bits, &v, 4u);
    const uint32_t sign = (bits >> 16) & 0x8000u;
    const int32_t exponent = static_cast<int32_t>((bits >> 23) & 0xFFu) - 127;
    if (exponent > 15)
        return static_cast<uint16_t>(sign | 0x7BFFu);
    if (exponent < -14)
        return static_cast<uint16_t>(sign);
    return static_cast<uint16_t>(sign | (static_cast<uint32_t>(exponent + 15) << 10) | ((bits & 0x7FFFFFu) >> 13));
}

} // namespace fuelgx
