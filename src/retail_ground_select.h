// Which ground tiles to draw around a point and which to generate next. Knows no renderer (tests/retail_ground_test.cpp).
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "retail_ground_mesh.h"

namespace fuelgx
{
namespace retail_ground
{

// Horizontal distance of a point to the nearest and the farthest point of a square.
inline void SquareDistance(float x0, float z0, float size, float x, float z, float* nearest, float* farthest)
{
    const float cx = std::fabs(x0 + 0.5f * size - x), cz = std::fabs(z0 + 0.5f * size - z), half = 0.5f * size;
    const float nx = std::max(cx - half, 0.0f), nz = std::max(cz - half, 0.0f);
    *nearest = std::sqrt(nx * nx + nz * nz);
    *farthest = std::sqrt((cx + half) * (cx + half) + (cz + half) * (cz + half));
}

class TileSelection
{
public:
    struct Request
    {
        TileKey key;
        float distance; // to the tile, less than 0 for the one below the point
        bool open;      // nothing stands in for it
        bool frees;     // finer tiles stand in for it, which go when it comes
    };
    std::vector<TileKey> drawn;    // cover the visible ground once; tiles that are not ready leave a hole
    std::vector<Request> missing;  // tiles that belong here but are not ready
    std::vector<TileKey> waiting;  // ready, but a coarser one is drawn until their neighbours are ready too
    bool complete = false;         // no holes (a coarser or finer tile may stand in)
    float margin = 0.0f;           // tiles this far beyond the far distance are drawn too; their holes do not count

    struct NoFiner
    {
        bool operator()(const TileKey&) const { return false; }
    };

    // `ready(key)` tells whether a tile can be drawn. A tile that cannot is replaced by a coarser one or finer ones, so
    // tiles in use must stay ready until their successors are. `root` is the coarsest level of the caller's tiles.
    // `finer(key)` tells whether any tile below is ready; without it only the four direct children stand in.
    // `coarse` above 0 (reflection cube) splits a tile only while the point is nearer to its edge than this times its size.
    template <typename Ready, typename Finer = NoFiner>
    void Run(float x, float z, float farDistance, Ready&& ready, uint32_t root = kTileLevels - 1u, float coarse = 0.0f,
             uint32_t minLevel = 0u, bool coarseSplit = false, uint32_t splitPercent = 100u, Finer&& finer = Finer())
    {
        m_coarse = coarse;
        m_minLevel = minLevel < root ? minLevel : root;
        m_coarseSplit = coarseSplit;
        m_splitPercent = splitPercent;
        drawn.clear();
        missing.clear();
        waiting.clear();
        complete = true;
        const float size = TileKey{0, 0, root}.Size();
        const float reach = farDistance + margin;
        const int32_t x0 = FloorToInt((x - reach) / size), x1 = FloorToInt((x + reach) / size);
        const int32_t z0 = FloorToInt((z - reach) / size), z1 = FloorToInt((z + reach) / size);
        for (int32_t iz = z0; iz <= z1; ++iz)
        {
            for (int32_t ix = x0; ix <= x1; ++ix)
            {
                if (!Cover({ix, iz, root}, x, z, farDistance, ready, finer))
                    complete = false;
            }
        }
    }

    static float Distance(const TileKey& key, float x, float z)
    {
        const float size = key.Size();
        const float dx = (static_cast<float>(key.x) + 0.5f) * size - x, dz = (static_cast<float>(key.z) + 0.5f) * size - z;
        return std::sqrt(dx * dx + dz * dz) - 0.75f * size;
    }

private:
    float m_coarse = 0.0f;
    uint32_t m_minLevel = 0u;
    bool m_coarseSplit = false;
    uint32_t m_splitPercent = 100u;

    static TileKey Child(const TileKey& key, int32_t n)
    {
        return {key.x * 2 + (n & 1), key.z * 2 + (n >> 1), key.level - 1u};
    }

    // Whether no visible part of the square is left open.
    template <typename Ready, typename Finer>
    bool Cover(const TileKey& key, float x, float z, float farDistance, Ready& ready, Finer& finer)
    {
        const float size = key.Size();
        const float x0 = static_cast<float>(key.x) * size, z0 = static_cast<float>(key.z) * size;
        float nearest, farthest;
        SquareDistance(x0, z0, size, x, z, &nearest, &farthest);
        if (nearest > farDistance + margin)
            return true;
        const float dx = x0 + 0.5f * size - x, dz = z0 + 0.5f * size - z;
        const float centre = std::sqrt(dx * dx + dz * dz);
        const size_t first = drawn.size(), firstMissing = missing.size();
        const bool split = m_coarse > 0.0f
                               ? nearest < m_coarse * size
                               : centre < SplitDistance(key.level, m_coarseSplit, m_splitPercent, m_minLevel) * size;
        if (key.level > m_minLevel && split)
        {
            bool all = true;
            for (int32_t n = 0; n < 4; ++n)
                all &= Cover(Child(key, n), x, z, farDistance, ready, finer);
            if (all)
                return true;
            if (!ready(key))
                return false;
            for (size_t i = firstMissing; i < missing.size(); ++i)
                missing[i].open = missing[i].frees = false;
            waiting.insert(waiting.end(), drawn.begin() + static_cast<ptrdiff_t>(first), drawn.end());
            drawn.resize(first);
            drawn.push_back(key);
            return true;
        }
        if (ready(key))
        {
            drawn.push_back(key);
            return true;
        }
        bool all = key.level > m_minLevel;
        for (int32_t n = 0; n < 4 && key.level > m_minLevel; ++n)
            all &= StandIn(Child(key, n), x, z, farDistance, ready, finer);
        missing.push_back({key, Distance(key, x, z), drawn.size() == first, drawn.size() > first});
        return all || nearest > farDistance;
    }

    template <typename Ready, typename Finer>
    bool StandIn(const TileKey& key, float x, float z, float farDistance, Ready& ready, Finer& finer)
    {
        if (ready(key))
        {
            drawn.push_back(key);
            return true;
        }
        const bool below = finer(key);
        bool all = below;
        for (int32_t n = 0; n < 4 && below; ++n)
            all &= StandIn(Child(key, n), x, z, farDistance, ready, finer);
        if (all)
            return true;
        const float size = key.Size();
        float nearest, farthest;
        SquareDistance(static_cast<float>(key.x) * size, static_cast<float>(key.z) * size, size, x, z, &nearest, &farthest);
        return nearest > farDistance;
    }
};

} // namespace retail_ground
} // namespace fuelgx
