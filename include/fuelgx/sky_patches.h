// The dome of the sky in patches: only those in view are drawn, as few runs of one index list (`skysectors`). The triangles
// are those of the whole dome, corner for corner, so the picture is the same.
#pragma once

#include <math.h>
#include <stdint.h>

#include "fuelgx/renderer.h"

namespace fuelgx
{

constexpr uint32_t kSkySlices = 96u;
constexpr uint32_t kSkyRings = 48u;
constexpr uint32_t kSkyDomeIndices = kSkySlices * kSkyRings * 6u;

// A patch is 4 slices wide: from one ring to the next its 5 vertices are still in the chip's cache, however small that is.
constexpr uint32_t kSkyPatchSlices = 4u;
constexpr uint32_t kSkySectors = kSkySlices / kSkyPatchSlices;
constexpr uint32_t kSkyBands = 2u;
constexpr uint32_t kSkyBandRing[kSkyBands + 1u] = {0u, 19u, kSkyRings}; // from the zenith down; ring 19: 30 degrees up
constexpr uint32_t kMaxSkyRuns = 2u * kSkyBands; // a band is in view around at most one direction: two runs where the list ends

// Elevation of a ring, dense at the horizon where the inscattered light changes fastest: +90 .. -20 degrees.
inline float SkyRingElevation(uint32_t ring)
{
    constexpr float kHalfPi = 1.57079632679f;
    constexpr uint32_t kUpper = kSkyRings - 8u;
    if (ring <= kUpper)
        return kHalfPi * powf(1.0f - static_cast<float>(ring) / static_cast<float>(kUpper), 1.7f);
    return -(20.0f / 90.0f * kHalfPi) * static_cast<float>(ring - kUpper) / 8.0f;
}

inline void PutSkyQuad(uint16_t* idx, uint32_t ring, uint32_t slice)
{
    const uint16_t a = static_cast<uint16_t>(ring * (kSkySlices + 1u) + slice), b = static_cast<uint16_t>(a + kSkySlices + 1u);
    const uint16_t a1 = static_cast<uint16_t>(a + 1u), b1 = static_cast<uint16_t>(b + 1u);
    const uint16_t quad[6] = {a, a1, b, b, a1, b1};
    for (uint32_t i = 0u; i < 6u; ++i)
        idx[i] = quad[i];
}

// kSkyDomeIndices of them: band by band, in a band sector by sector.
inline void FillSkyPatchIndices(uint16_t* idx)
{
    for (uint32_t band = 0u; band < kSkyBands; ++band)
        for (uint32_t sector = 0u; sector < kSkySectors; ++sector)
            for (uint32_t ring = kSkyBandRing[band]; ring < kSkyBandRing[band + 1u]; ++ring)
                for (uint32_t s = 0u; s < kSkyPatchSlices; ++s, idx += 6)
                    PutSkyQuad(idx, ring, sector * kSkyPatchSlices + s);
}

struct SkyBandEdge // of kSkyBandRing
{
    float sine = 0.0f, cosine = 0.0f;
};

// `n`: normal of a plane through the eye, pointing into the view, `around` its direction on the ground (atan2f(z, x)). False
// when all of the patch is on the other side, by more than about a degree. A triangle lies between its corners, so the
// sphere's part decides for it too.
inline bool SkyPatchInside(const Vec3f& n, float around, const SkyBandEdge& top, const SkyBandEdge& bottom, uint32_t sector)
{
    constexpr float kTwoPi = 6.28318530718f, kSlack = 0.02f;
    // The sector's direction nearest to the normal's.
    constexpr float kHalf = 0.5f * kTwoPi / static_cast<float>(kSkySectors);
    float turn = fabsf(around - kHalf * static_cast<float>(2u * sector + 1u)); // below 3 pi
    if (turn > kTwoPi)
        turn -= kTwoPi;
    turn = fminf(turn, kTwoPi - turn);
    const float along = sqrtf(n.x * n.x + n.z * n.z) * cosf(fmaxf(turn - kHalf, 0.0f));
    // Largest along * cos(e) + n.y * sin(e) between the band's elevations: at an end, or where its slope is 0.
    float most = fmaxf(along * top.cosine + n.y * top.sine, along * bottom.cosine + n.y * bottom.sine);
    if (n.y * bottom.cosine > along * bottom.sine && n.y * top.cosine < along * top.sine)
        most = sqrtf(along * along + n.y * n.y);
    return most >= -kSlack * sqrtf(n.x * n.x + n.y * n.y + n.z * n.z);
}

struct SkyRun
{
    uint32_t startIndex = 0u, triangles = 0u;
};

// The parts of FillSkyPatchIndices' list in view of `planes` (four, through the eye, normals inward: WorldCullView).
inline uint32_t SkyRunsInView(const Vec4f* planes, SkyRun (&runs)[kMaxSkyRuns])
{
    SkyBandEdge edges[kSkyBands + 1u];
    for (uint32_t i = 0u; i <= kSkyBands; ++i)
    {
        const float e = SkyRingElevation(kSkyBandRing[i]);
        edges[i] = {sinf(e), cosf(e)};
    }
    float around[4];
    for (uint32_t i = 0u; i < 4u; ++i)
        around[i] = atan2f(planes[i].z, planes[i].x);

    uint32_t count = 0u;
    for (uint32_t band = 0u; band < kSkyBands; ++band)
    {
        const uint32_t patch = (kSkyBandRing[band + 1u] - kSkyBandRing[band]) * kSkyPatchSlices * 2u; // triangles
        const uint32_t first = kSkyBandRing[band] * kSkySlices * 6u;
        const uint32_t bandRuns = count;
        bool open = false;
        for (uint32_t sector = 0u; sector < kSkySectors; ++sector)
        {
            bool in = true;
            for (uint32_t i = 0u; i < 4u && in; ++i)
                in = SkyPatchInside({planes[i].x, planes[i].y, planes[i].z}, around[i], edges[band], edges[band + 1u],
                                    sector);
            if (in && !open && count == bandRuns + 2u)
                --count; // a third piece: what lies between is drawn too
            else if (in && !open)
                runs[count].startIndex = first + sector * patch * 3u;
            if (in)
                runs[count].triangles = (first + (sector + 1u) * patch * 3u - runs[count].startIndex) / 3u;
            if (!in && open)
                ++count;
            open = in;
        }
        if (open)
            ++count;
    }
    return count;
}

} // namespace fuelgx
