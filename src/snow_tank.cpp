#include "fuelgx/snow_tank.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "fuelgx/vehicle_effects.h"

namespace fuelgx
{
namespace
{

constexpr float kGrey = 2.0f, kAlpha = 1.0f;        // Param 5001, 5004 (the vertex program puts .3 in place of the alpha)
constexpr float kFarScale = 0.2f;                   // 5002
constexpr float kFlakeSize = 0.08f;                 // 5005, half a side in metres
constexpr float kWave = 1.2f, kWaveFrequency = 5.0f; // 5006, 5007
constexpr float kAspect = 0.75f;                    // 5008, not read by the vertex program
constexpr float kFallFull = -1.0f, kFallThin = -0.5f; // 5026, 5027: in dense and in thin snow
constexpr float kWindShare = 0.5f;                  // 0x009960C0

} // namespace

void StepSnowTank(SnowTank* tank, float amount, const Vec3f& wind, float dt)
{
    if (!tank || !(amount > 0.0f) || !(dt > 0.0f))
        return;
    const float fall = kFallThin + std::min(amount, 1.0f) * (kFallFull - kFallThin); // 0x005E0240
    tank->fallen.x += dt * kWindShare * wind.x;
    tank->fallen.y += dt * (fall + kWindShare * wind.y);
    tank->fallen.z += dt * kWindShare * wind.z;
}

uint32_t SnowFlakeCount(float amount, uint32_t flakes)
{
    return static_cast<uint32_t>(std::clamp(amount, 0.0f, 1.0f) * static_cast<float>(flakes));
}

uint32_t FillSnowFlakes(SpecialEffectsVertex* out, uint32_t flakes, uint32_t seed)
{
    // Picture 49 of FX_ATLAS_0: 1/16 of it from .75, .875 on. As FLOAT16.
    constexpr uint16_t kU[2] = {0x3A00u, 0x3A80u}, kV[2] = {0x3B00u, 0x3B80u}, kCorner[2] = {0xBC00u, 0x3C00u};
    const auto next = [&seed] {
        seed ^= seed << 13;
        seed ^= seed >> 17;
        seed ^= seed << 5;
        return static_cast<float>(seed >> 8) * (2.0f / 16777216.0f) - 1.0f;
    };
    for (uint32_t i = 0u; i < flakes; ++i)
    {
        const float place[4] = {next(), next(), next(), next()};
        for (uint32_t c = 0u; c < 4u; ++c, ++out)
        {
            std::memcpy(out->positionRotation, place, sizeof(place));
            out->uvscale[0] = kU[c >> 1];
            out->uvscale[1] = kV[1u - (c & 1u)];
            out->uvscale[2] = kCorner[c >> 1];
            out->uvscale[3] = kCorner[c & 1u];
            std::memset(out->rgba, 0, sizeof(out->rgba)); // not read
        }
    }
    return seed;
}

void SnowConstants(const SnowTank& tank, const Vec3f& wind, const Vec3f& eye, const Vec3f& forward, float out[kSnowConstantVectors][4])
{
    const float c[kSnowConstantVectors][4] = {
        {kGrey, kGrey, kGrey, kAlpha},
        {tank.fallen.x, tank.fallen.y, tank.fallen.z, kSnowBoxHalf},
        {kFlakeSize, kWave, kWaveFrequency, kAspect},
        {kFarScale, 0.0f, 0.0f, 0.0f},
        {eye.x + kSnowBoxHalf * forward.x, eye.y + kSnowBoxHalf * forward.y, eye.z + kSnowBoxHalf * forward.z, 0.0f},
        {kSnowBoxHalf * forward.x, kSnowBoxHalf * forward.y, kSnowBoxHalf * forward.z, kSnowBoxHalf},
        {wind.x, wind.y, wind.z, wind.z},
    };
    std::memcpy(out, c, sizeof(c));
}

} // namespace fuelgx
