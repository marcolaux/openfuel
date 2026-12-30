// fuelgx/sand_storm.h
//
// The sand storm of the original (SpecialEffectsSandMesh_G, SpecialEffectsSandTank_G): a closed wall of sand at a fixed
// place of a race. Where it stands: ExtractSandStormPlaces (race_rtc.h). Which code and which PP numbers of
// Param/pp001.tsc each value is from: docs/WORLD_OBJECTS.md, "Sand storm".
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "fuelgx/renderer.h"

namespace fuelgx
{

// It begins when the player's vehicle comes into `startBox`, the box of the nearest node above the storm's with STARTFX.
struct SandStormPlace
{
    Vec3f centre = {0.0f, 0.0f, 0.0f};
    float halfX = 0.0f, halfZ = 0.0f; // half the box of the node, times .8 as the original (0x005ECC4D)
    Mat4 startBox = {};               // unit cube to world
    bool hasStartBox = false;
};

// Whether `p` is in the unit cube (-.5 to .5) that `box` places in the world.
inline bool PointInPlacedBox(const Mat4& box, const Vec3f& p)
{
    // The rows are at right angles to each other: the scales are even and the turns are pure
    const float d[3] = {p.x - box.m[12], p.y - box.m[13], p.z - box.m[14]};
    for (uint32_t axis = 0u; axis < 3u; ++axis)
    {
        const float* row = box.m + axis * 4u;
        const float along = d[0] * row[0] + d[1] * row[1] + d[2] * row[2];
        if (std::fabs(along) > 0.5f * (row[0] * row[0] + row[1] * row[1] + row[2] * row[2]))
            return false;
    }
    return true;
}

} // namespace fuelgx

namespace fuelgx::sandstorm
{

constexpr uint32_t kColumns = 60u; // PP 5381: the last stands on the first
constexpr uint32_t kRows = 8u;     // PP 5380
constexpr uint32_t kVertices = kColumns * kRows;
constexpr uint32_t kIndices = (kColumns - 1u) * (kRows - 1u) * 6u;
constexpr float kHeight = 180.0f; // PP 5389
constexpr float kSunk = 20.0f;    // PP 5390: the foot is this far in the ground
constexpr float kDrawRange = 10000.0f;

// SandStormVertex_Z
struct Vertex
{
    float pos[4];      // POSITION0, from the middle of the storm
    float normalU[4];  // TEXCOORD0
    float tangentV[4]; // TEXCOORD1
    float diffuse[4];  // TEXCOORD2
    float binormal[3]; // TEXCOORD3
};
static_assert(sizeof(Vertex) == 76u, "SandStormVertex_Z stride");

// The wall from above, seen from its middle, at `t` = 0 (foot) to 1 (top): 0x005EA870.
inline Vec2f OutlineAt(uint32_t column, float t, float halfX, float halfZ)
{
    const float a = 6.28318531f * static_cast<float>(column % (kColumns - 1u)) / static_cast<float>(kColumns - 1u);
    const float bulge = 1.0f + 0.15f * std::sin(3.14159265f * (0.4f + 0.6f * t)); // PP 5382, 5383
    return {(std::cos(a) - std::sin(a)) * halfX * bulge, (std::cos(a) + std::sin(a)) * halfZ * bulge};
}

// `footY`: the ground under each column, `colour`: that of the ground. Both `base` and the result count from `baseY`.
inline void BuildWall(float halfX, float halfZ, const float footY[kColumns], const Vec3f& colour, float baseY,
                      Vertex out[kVertices])
{
    float mean = 0.0f;
    for (uint32_t c = 0u; c < kColumns; ++c)
        mean += footY[c] / static_cast<float>(kColumns);
    const auto at = [&](uint32_t c, float t) -> Vec3f {
        const Vec2f o = OutlineAt(c, t, halfX, halfZ);
        const float foot = footY[c % (kColumns - 1u)];
        return {o.x, foot + (mean - foot) * t + kHeight * t - kSunk - baseY, o.y};
    };
    const auto unit = [](Vec3f v) -> Vec3f {
        const float l = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
        return l > 0.0f ? Vec3f{v.x / l, v.y / l, v.z / l} : Vec3f{0.0f, 1.0f, 0.0f};
    };
    for (uint32_t c = 0u; c < kColumns; ++c)
    {
        const float a = 6.28318531f * static_cast<float>(c) / static_cast<float>(kColumns - 1u);
        for (uint32_t r = 0u; r < kRows; ++r)
        {
            const float t = static_cast<float>(r) / static_cast<float>(kRows - 1u);
            const Vec3f p = at(c, t), next = at(c + 1u, t);
            const Vec3f n = unit({std::cos(a) - std::sin(a), std::sin(3.14159265f * (0.4f + 0.6f * t)), std::cos(a) + std::sin(a)});
            const Vec3f tangent = unit({p.x - next.x, p.y - next.y, p.z - next.z});
            const Vec3f binormal = {tangent.y * n.z - tangent.z * n.y, tangent.z * n.x - tangent.x * n.z,
                                    tangent.x * n.y - tangent.y * n.x};
            const float light = 1.5f * t; // PP 5388: dark at the foot
            out[c * kRows + r] = {{p.x, p.y, p.z, 1.0f},
                                  {n.x, n.y, n.z, static_cast<float>(c) / static_cast<float>(kColumns - 1u)},
                                  {tangent.x, tangent.y, tangent.z, t},
                                  {colour.x * light, colour.y * light, colour.z * light, 1.0f},
                                  {binormal.x, binormal.y, binormal.z}};
        }
    }
}

// The order of the original (0x005EA414): its culling leaves the side that is seen from outside.
inline void BuildIndices(uint16_t out[kIndices])
{
    for (uint32_t c = 0u; c + 1u < kColumns; ++c)
        for (uint32_t r = 0u; r + 1u < kRows; ++r)
        {
            const uint16_t a = static_cast<uint16_t>(c * kRows + r), b = static_cast<uint16_t>(a + kRows);
            const uint16_t quad[6] = {a, static_cast<uint16_t>(b + 1u), static_cast<uint16_t>(a + 1u), a, b, static_cast<uint16_t>(b + 1u)};
            out = std::copy(quad, quad + 6, out);
        }
}

// Metres over the ground from the foot of the wall to a point `dx`, `dz` from its middle; 0 inside.
inline float DistanceToWall(float halfX, float halfZ, float dx, float dz)
{
    float best = 1e30f;
    bool inside = false;
    for (uint32_t c = 0u; c + 1u < kColumns; ++c)
    {
        const Vec2f a = OutlineAt(c, 0.0f, halfX, halfZ), b = OutlineAt(c + 1u, 0.0f, halfX, halfZ);
        if ((a.y > dz) != (b.y > dz) && dx < a.x + (b.x - a.x) * (dz - a.y) / (b.y - a.y))
            inside = !inside;
        const float ex = b.x - a.x, ez = b.y - a.y;
        const float k = std::clamp(((dx - a.x) * ex + (dz - a.y) * ez) / std::max(ex * ex + ez * ez, 1e-6f), 0.0f, 1.0f);
        best = std::min(best, std::hypot(dx - a.x - ex * k, dz - a.y - ez * k));
    }
    return inside ? 0.0f : best;
}

// How much of the walls is left when the nearest is this far away: all from 100 m on, nothing at 10 m (PP 5397 to 5399).
inline float WallAlpha(float nearestMeters) { return std::clamp((nearestMeters - 10.0f) / 90.0f, 0.0f, 1.0f); }

// How much of a wall there is this long after its storm began. Not in the original, where a wall is there at once.
constexpr float kFadeInSeconds = 2.0f;
inline float FadeIn(float seconds) { return std::clamp(seconds / kFadeInSeconds, 0.0f, 1.0f); }

// How much of the storm the camera is in: nothing from 250 m on, all of it at 20 m and inside (PP 5392, 5393).
inline float StormAmount(float nearestMeters) { return std::clamp((250.0f - nearestMeters) / 230.0f, 0.0f, 1.0f); }

// `weatherfix 0` only: the fog near a storm when the air went by its root. Now the fog of the weather is at least the amount itself,
// as in the original (0x005BBA59), and thickens gently by its fourth power (FogAir).
inline float RootFogAmount(float stormAmount)
{
    constexpr float kClear = 0.7f, kFog = 500.0f;
    const float root = kClear * (std::pow((kClear + kFog) / kClear, stormAmount) - 1.0f) / kFog;
    return std::min(root * root, 1.0f);
}

} // namespace fuelgx::sandstorm
