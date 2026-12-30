// The two field primitives behind every ground quantity of the retail generator (FUEL.exe):
//   GroundPlasma - midpoint-displacement fractal on a hashed lattice (0x0069B1B0 / 0x0045BB50 / 0x0045C1C0)
//   GroundMap    - uniform cubic B-spline over a Binary_Z Format-6 grid (0x0069C500 / 0x006AC460)
// Both are pure functions of the world position; the caches inside only avoid repeated work, so every
// thread needs its own instance.
#pragma once

#include <cmath>
#include <cstdint>

#include "fuelgx/world_terrain.h"

namespace fuelgx
{
namespace retail_ground
{

inline float Clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }
inline float Lerp(float a, float b, float t) { return a + (b - a) * t; }
inline int32_t FloorToInt(float v)
{
    const int32_t i = static_cast<int32_t>(v);
    return i - (v < static_cast<float>(i) ? 1 : 0);
}

// Parabolic S-curve through (0,0), (0.5,0.5), (1,1).
inline float SmoothS(float t)
{
    const float x = 2.0f * t - 1.0f;
    return x * (2.0f - std::fabs(x)) * 0.5f + 0.5f;
}
// S-curve with 8th-power shoulders.
inline float SteepS(float t)
{
    const float x = 2.0f * t - 1.0f;
    const float a = 1.0f - std::fabs(x);
    const float p2 = a * a, p4 = p2 * p2;
    const float y = 1.0f - p4 * p4;
    return 0.5f + (x <= 0.0f ? -y : y) * 0.5f;
}
// 1 - (1 - t)^2 and 1 - (1 - t)^4.
inline float EaseOut2(float t) { return (2.0f - t) * t; }
inline float EaseOut4(float t) { return ((4.0f - t) * t * t + (4.0f - 6.0f * t)) * t; }

struct GroundPlasmaDef
{
    uint8_t octaves;
    float cellSize;
    int32_t seed;
    float base;      // displacement independent of the corner values
    float baseSlope; // displacement added per corner value is (baseSlope - base)
    float amplitude;
};

class GroundPlasma
{
public:
    void Init(const GroundPlasmaDef& def, const uint8_t* permutation256);
    float Eval(float x, float z);

private:
    struct Level
    {
        float edgeA, edgeB, centreA, centreB;
    };
    struct Leaf
    {
        int32_t ix = INT32_MIN, iz = INT32_MIN;
        float c00 = 0.0f, dx = 0.0f, dz = 0.0f, dxz = 0.0f;
    };
    void BuildLeaf(int32_t ix, int32_t iz, Leaf* leaf) const;

    static constexpr int32_t kLeafMask = 7;
    const uint8_t* m_perm = nullptr;
    int32_t m_octaves = 0;
    int32_t m_seed = 0;
    float m_invFine = 0.0f;
    uint32_t m_hashX = 0, m_hashZ = 0;
    Level m_levels[8] = {};
    Leaf m_leaves[(kLeafMask + 1) * (kLeafMask + 1)];
};

class GroundMap
{
public:
    // `scale` converts the raw grid value (0..maxQuant) after normalisation.
    void Init(const Format6ElevationGrid* grid, float scale);
    bool Valid() const { return m_grid != nullptr; }
    float Eval(float x, float z);
    // Value and upward normal; the value is taken as metres.
    float EvalNormal(float x, float z, Vec3f* normal);

private:
    struct Cell
    {
        int32_t ix = INT32_MIN, iz = INT32_MIN;
        float c[4][4]; // c[power of u][power of v]
    };
    const Cell& Fetch(float x, float z, float* u, float* v);

    static constexpr int32_t kCellMask = 3;
    const Format6ElevationGrid* m_grid = nullptr;
    float m_gridScale = 0.0f;
    float m_gridOffset = 0.0f;
    float m_valueScale = 0.0f;
    Cell m_cells[(kCellMask + 1) * (kCellMask + 1)];
};

} // namespace retail_ground
} // namespace fuelgx
