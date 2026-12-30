// The bed of a lake whose water is drawn opaque (tunable lakebed). Knows no renderer (tests/lake_bed_test.cpp).
//
// The cheap lake covers what is behind it, so its bed is worked out for nothing. A block of the ground may stay away when no line of sight
// comes to it: the line falls to a height H between the block and the water, and where it does so the ground or the drawn water stands higher
// than H. Then it has met one of the two before. Every drawn block says how high the lower of the two stands (`top`); a block with a top below H is
// open for the lines of this height, and the bed behind an open one is drawn.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#include "fuelgx/retail_water.h"
#include "fuelgx/world_lod.h"
#include "retail_ground_mesh.h"

namespace fuelgx
{
namespace retail_ground
{

constexpr float kLakeWave = 0.4f; // the shader lowers the water by up to this much (C_WATER3.y)

// The cells of one drawn water tile whose two triangles are opaque lake. Counted from the lowest x and z.
struct LakeCells
{
    float x0 = 0.0f, z0 = 0.0f, size = 0.0f;
    float level = 0.0f; // the lowest one of its vertices
    int32_t cells = 0;
    uint32_t row[kRetailWaterTileCells] = {};
    bool any = false;

    // From the lake triangles of a tile (BuildRetailWaterTile); those of a river are in another list and leave their cell open.
    void Set(float x, float z, float tileSize, int32_t cellsSide, const std::vector<RetailWaterVertex>& vertices, const std::vector<uint16_t>& indices)
    {
        *this = LakeCells();
        x0 = x;
        z0 = z;
        size = tileSize;
        cells = cellsSide;
        level = 1e9f;
        uint32_t half[kRetailWaterTileCells] = {}; // cells with one triangle so far
        const float perMetre = static_cast<float>(cellsSide) / tileSize;
        for (size_t k = 0; k + 2u < indices.size(); k += 3u)
        {
            float lowX = 1e9f, lowZ = 1e9f;
            for (size_t c = k; c < k + 3u; ++c)
            {
                const RetailWaterVertex& v = vertices[indices[c]];
                lowX = std::min(lowX, v.x);
                lowZ = std::min(lowZ, v.z);
                level = std::min(level, v.y);
            }
            const int32_t i = static_cast<int32_t>((lowX - x) * perMetre + 0.5f), j = static_cast<int32_t>((lowZ - z) * perMetre + 0.5f);
            if (i < 0 || j < 0 || i >= cellsSide || j >= cellsSide)
                continue;
            const uint32_t bit = 1u << i;
            row[j] |= half[j] & bit;
            half[j] |= bit;
            any = any || (row[j] & bit) != 0u;
        }
    }
    float CellSize() const { return size / static_cast<float>(cells); }
    // Are all cells of this tile that touch the rectangle lake? Rectangles outside the tile are.
    bool Covers(float ax, float az, float bx, float bz) const
    {
        const float perMetre = static_cast<float>(cells) / size;
        const int32_t i0 = std::max(static_cast<int32_t>(std::floor((ax - x0) * perMetre - 0.01f)), 0), j0 = std::max(static_cast<int32_t>(std::floor((az - z0) * perMetre - 0.01f)), 0);
        const int32_t i1 = std::min(static_cast<int32_t>(std::floor((bx - x0) * perMetre + 0.01f)), cells - 1), j1 = std::min(static_cast<int32_t>(std::floor((bz - z0) * perMetre + 0.01f)), cells - 1);
        if (i1 < i0)
            return true;
        const uint32_t need = ((2u << (i1 - i0)) - 1u) << i0;
        for (int32_t j = j0; j <= j1; ++j)
            if ((row[j] & need) != need)
                return false;
        return true;
    }
};

// The shader's waves lower the corners of large and small cells by different amounts, which opens cracks between water tiles of two sizes. The
// bed showed through them; with it gone there would be nothing. So large rectangles lie below the lake cells of a tile, lower than any wave,
// and reach a little under the neighbours. They are the last vertices and triangles of the tile, and hidden but for the cracks.
constexpr float kLakeLidDepth = kLakeWave + 0.05f;
inline void AddLakeLid(const LakeCells& lake, std::vector<RetailWaterVertex>* vertices, std::vector<uint16_t>* indices)
{
    if (!lake.any)
        return;
    const RetailWaterVertex like = (*vertices)[(*indices)[indices->size() / 6u * 3u]];
    const float cell = lake.CellSize();
    uint32_t left[kRetailWaterTileCells];
    std::copy(lake.row, lake.row + kRetailWaterTileCells, left);
    for (int32_t j = 0; j < lake.cells; ++j)
        while (left[j] != 0u)
        {
            // As wide as the lake is around the first cell without a lid, then as far as it stays that wide. They overlap where they can.
            const int32_t at = __builtin_ctz(left[j]);
            int32_t i0 = at, i1 = at, j0 = j, j1 = j;
            while (i0 > 0 && (lake.row[j] >> (i0 - 1) & 1u))
                --i0;
            while (i1 + 1 < lake.cells && (lake.row[j] >> (i1 + 1) & 1u))
                ++i1;
            const uint32_t bits = ((2u << (i1 - i0)) - 1u) << i0;
            while (j0 > 0 && (lake.row[j0 - 1] & bits) == bits)
                --j0;
            while (j1 + 1 < lake.cells && (lake.row[j1 + 1] & bits) == bits)
                ++j1;
            for (int32_t k = j0; k <= j1; ++k)
                left[k] &= ~bits;
            const float under = 0.25f * cell; // the neighbours, at the sides of the tile
            const float ax = lake.x0 + static_cast<float>(i0) * cell - (i0 == 0 ? under : 0.0f), bx = lake.x0 + static_cast<float>(i1 + 1) * cell + (i1 + 1 == lake.cells ? under : 0.0f);
            const float az = lake.z0 + static_cast<float>(j0) * cell - (j0 == 0 ? under : 0.0f), bz = lake.z0 + static_cast<float>(j1 + 1) * cell + (j1 + 1 == lake.cells ? under : 0.0f);
            const uint16_t first = static_cast<uint16_t>(vertices->size());
            for (int32_t k = 0; k < 4; ++k)
            {
                RetailWaterVertex v = like;
                v.x = v.u = (k & 1) ? bx : ax;
                v.z = v.v = (k & 2) ? bz : az;
                v.y = lake.level - kLakeLidDepth;
                vertices->push_back(v);
            }
            for (const int k : {0, 2, 1, 1, 2, 3})
                indices->push_back(static_cast<uint16_t>(first + k));
        }
}

// The opaque lake of the picture being made, or none. `serial` is another number when it has changed, never 0.
struct LakeSheet
{
    std::vector<LakeCells> tiles;
    uint32_t serial = 1u;
    int mode = 0; // tunable lakebed
};

// What the drawn water makes of a tile's blocks.
struct LakeTops
{
    float top[kBlockCount];  // no point of the picture in the block lies lower than this
    float level[kBlockCount]; // of a block in `bed`: the water over all of it
    uint32_t bed = 0u;
    uint64_t made = 0u; // of which water tiles, 0: not yet
};

// Do these water tiles, which do not overlap, fill the square?
inline bool Inside(const std::vector<const LakeCells*>& tiles, float x0, float z0, float size)
{
    float water = 0.0f;
    for (const LakeCells* w : tiles)
        water += (std::min(x0 + size, w->x0 + w->size) - std::max(x0, w->x0)) * (std::min(z0 + size, w->z0 + w->size) - std::max(z0, w->z0));
    return water >= 0.999f * size * size;
}

// `sheet`: every water tile of the picture, also those without a lake. `near`: room to work in. `out` is that of the picture before.
inline void FindLakeTops(const TileKey& key, const BlockLake* lake, const float* minY, const float* maxY, const std::vector<LakeCells>& sheet, std::vector<const LakeCells*>* near,
                         LakeTops* out)
{
    const float size = key.Size(), block = size / static_cast<float>(kTileBlocks), cell = size / static_cast<float>(kTileCells);
    const float x0 = static_cast<float>(key.x) * size, z0 = static_cast<float>(key.z) * size;
    near->clear();
    for (const LakeCells& w : sheet)
        if (w.x0 <= x0 + size && x0 <= w.x0 + w.size && w.z0 <= z0 + size && z0 <= w.z0 + w.size)
            near->push_back(&w);
    uint64_t made = 1469598103934665603ull;
    for (const LakeCells* w : *near)
        for (const float v : {w->x0, w->z0, w->size, w->any ? w->level : 0.0f})
        {
            uint32_t bits;
            std::memcpy(&bits, &v, 4u);
            made = (made ^ bits) * 1099511628211ull;
        }
    if (made == out->made)
        return; // the same water as before
    out->made = made;
    out->bed = 0u;
    float lowest = 1e9f;
    bool all = true; // the whole tile lies below lake cells
    for (size_t i = 0; i < near->size() && all; ++i)
    {
        const LakeCells& w = *(*near)[i];
        const float ax = std::max(x0, w.x0), bx = std::min(x0 + size, w.x0 + w.size), az = std::max(z0, w.z0), bz = std::min(z0 + size, w.z0 + w.size);
        all = w.Covers(ax, az, bx, bz);
        lowest = std::min(lowest, w.any ? w.level : lowest);
    }
    for (uint32_t n = 0; n < kBlockCount; ++n)
    {
        out->top[n] = minY[n];
        const BlockLake& b = lake[n];
        if (b.wet == 0u)
            continue;
        if (all && b.wet == kAllWet && Inside(*near, x0, z0, size))
        {
            const float level = std::min(b.level, lowest);
            out->top[n] = out->level[n] = level;
            out->bed |= maxY[n] < level - kLakeWave - 0.1f ? 1u << n : 0u;
            continue;
        }
        const float highX = x0 + size - block * static_cast<float>(n % kTileBlocks), highZ = z0 + size - block * static_cast<float>(n / kTileBlocks);
        const float lowX = highX - block, lowZ = highZ - block;
        float level = b.level, water = 0.0f; // `water`: square metres of the block that lie in drawn tiles
        bool covered = true;
        for (const LakeCells* w : *near)
        {
            const float ax = std::max(lowX, w->x0), bx = std::min(highX, w->x0 + w->size), az = std::max(lowZ, w->z0), bz = std::min(highZ, w->z0 + w->size);
            if (ax > bx || az > bz)
                continue;
            water += (bx - ax) * (bz - az);
            level = std::min(level, w->any ? w->level : level);
            if (w->Covers(ax, az, bx, bz))
                continue;
            // A shore. Cells of the water without a wet corner are left out; where the cells of the ground are not larger, each of them
            // lies in one cell of the water, and it is enough that those around every wet point are there.
            covered = covered && b.wet != kAllWet && w->CellSize() > 0.99f * cell;
            for (uint64_t rest = b.wet; covered && rest != 0u; rest &= rest - 1u)
            {
                const int32_t at = __builtin_ctzll(rest);
                const float x = highX - cell * static_cast<float>(at % (kBlockCells + 1)), z = highZ - cell * static_cast<float>(at / (kBlockCells + 1));
                covered = x < ax || x > bx || z < az || z > bz || w->Covers(x, z, x, z);
            }
            if (!covered)
                break;
        }
        if (!covered || water < 0.999f * block * block)
            continue;
        out->top[n] = std::min(level, b.dry);
        out->level[n] = level;
        if (b.wet == kAllWet && maxY[n] < level - kLakeWave - 0.1f)
            out->bed |= 1u << n;
    }
}

// Finds the beds no line of sight comes to.
class LakeBeds
{
public:
    void Begin(const Vec3f& eye)
    {
        m_eye = eye;
        m_open.clear();
        m_beds.clear();
        m_tiles.clear();
        m_highest = -1e9f;
        m_lowest = 1e9f;
    }
    // The blocks AddBed names from here on lie in this square.
    void AddTile(float x, float z, float size) { m_tiles.push_back({Look(x, z, size), 1e9f, 0.0f, -1e9f, Beds(), Beds()}); }
    void AddBed(float x, float z, float size, float minY, float maxY, float level, uint32_t id)
    {
        Bed b;
        b.at = Look(x, z, size);
        const float h = level - kLakeWave - 0.05f;
        if (m_eye.y < level + kLeastAbove || b.at.nearest <= 0.0f)
            return;
        b.height = h;
        b.from = b.at.nearest * (m_eye.y - h) / (m_eye.y - minY);
        b.to = b.at.farthest * (m_eye.y - h) / (m_eye.y - maxY);
        b.id = id;
        m_highest = std::max(m_highest, h);
        m_lowest = std::min(m_lowest, h);
        m_farthest = std::max(m_beds.empty() ? 0.0f : m_farthest, b.to);
        m_beds.push_back(b);
        Tile& t = m_tiles.back();
        t.from = std::min(t.from, b.from);
        t.to = std::max(t.to, b.to);
        t.height = std::max(t.height, h);
        t.end = Beds();
    }
    // After the beds: every drawn block with a top below Highest, also those the view leaves out by their height.
    float Highest() const { return m_highest; }
    float Lowest() const { return m_lowest; }
    float Farthest() const { return m_farthest; }
    bool Empty() const { return m_beds.empty(); }
    void AddOpen(float x, float z, float size, float top)
    {
        if (top >= m_highest)
            return;
        const Square s = Look(x, z, size);
        if (s.nearest < m_farthest)
            m_open.push_back({s, top});
    }
    uint32_t Opens() const { return static_cast<uint32_t>(m_open.size()); }
    uint32_t Beds() const { return static_cast<uint32_t>(m_beds.size()); }
    template <typename Hidden>
    void Run(Hidden&& hidden)
    {
        for (const Tile& t : m_tiles)
        {
            m_near.clear(); // open blocks that matter to some of the tile's
            for (const Open& o : m_open)
                if (t.first != t.end && Between(t, o))
                    m_near.push_back(o);
            for (uint32_t i = t.first; i < t.end; ++i)
            {
                const Bed& b = m_beds[i];
                if (std::none_of(m_near.begin(), m_near.end(), [&b](const Open& o) { return Between(b, o); }))
                    hidden(b.id);
            }
        }
    }

private:
    static constexpr float kLeastAbove = 2.0f; // the eye above the water; nearer to it the near plane could cut the water open
    struct Square
    {
        float x, z, half; // the middle, from the eye
        float nearest, farthest;
        float sine, cosine; // of half the angle its circle is seen under, by the distance of the middle; sine < 0: the eye is in the circle
    };
    struct Open
    {
        Square at;
        float top;
    };
    struct Bed
    {
        Square at;
        float height, from, to; // where lines of sight to the block come down to `height`
        uint32_t id;
    };
    struct Tile
    {
        Square at;
        float from, to, height; // the widest of its beds
        uint32_t first, end;    // in m_beds
    };
    template <typename Behind>
    static bool Between(const Behind& b, const Open& o)
    {
        return o.top < b.height && o.at.nearest <= b.to && o.at.farthest >= b.from && Overlap(b.at, o.at);
    }
    Square Look(float x, float z, float size) const
    {
        Square s;
        s.half = 0.5f * size;
        s.x = x + s.half - m_eye.x;
        s.z = z + s.half - m_eye.z;
        const float ax = std::fabs(s.x), az = std::fabs(s.z);
        const float nx = std::max(ax - s.half, 0.0f), nz = std::max(az - s.half, 0.0f);
        s.nearest = std::sqrt(nx * nx + nz * nz);
        s.farthest = std::sqrt((ax + s.half) * (ax + s.half) + (az + s.half) * (az + s.half));
        const float away = s.x * s.x + s.z * s.z, r = 2.0002f * s.half * s.half; // both squared
        s.sine = away > r ? std::sqrt(r) : -1.0f;
        s.cosine = away > r ? std::sqrt(away - r) : 0.0f;
        return s;
    }
    // Does a ray from the eye meet both squares? Too often yes, by their circles.
    static bool Overlap(const Square& a, const Square& b)
    {
        if (b.nearest <= 0.0f)
            return true;
        const float along = a.x * b.x + a.z * b.z, across = std::fabs(a.x * b.z - a.z * b.x);
        if (a.sine < 0.0f || b.sine < 0.0f)
            return true;
        // The angle between them against the sum of the half angles, by its sine and cosine, all times both distances
        const float sine = a.sine * b.cosine + a.cosine * b.sine, cosine = a.cosine * b.cosine - a.sine * b.sine;
        return cosine <= 0.0f || (along > 0.0f && across <= sine);
    }

    Vec3f m_eye = {0.0f, 0.0f, 0.0f};
    float m_highest = -1e9f, m_lowest = 1e9f, m_farthest = 0.0f; // of all beds
    std::vector<Open> m_open, m_near;
    std::vector<Bed> m_beds;
    std::vector<Tile> m_tiles;
};

} // namespace retail_ground
} // namespace fuelgx
