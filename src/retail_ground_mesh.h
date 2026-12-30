// The drawn ground: a quadtree of square tiles of 24 x 24 cells around the camera whose vertices move to the next
// coarser tile over a distance band (ground.vhl). Tile size 24 m .. 12288 m, cells 1 m .. 512 m.
// Port of the tile generator of FUEL.exe (points 0x007F92C0, vertices and material groups 0x007F9B50).
// This part knows no renderer: retail_ground_draw.* keeps the tiles in GPU memory.
#pragma once

#include <cmath>
#include <cstdint>
#include <vector>

#include "retail_ground_field.h"

namespace fuelgx
{
namespace retail_ground
{

constexpr int32_t kTileCells = 24;
constexpr int32_t kTileSide = kTileCells + 1;
constexpr uint32_t kTileVertices = static_cast<uint32_t>(kTileSide * kTileSide);
constexpr uint32_t kTileIndices = static_cast<uint32_t>(kTileCells * kTileCells * 6);
constexpr float kFinestTile = 24.0f;
// The triangles of a part are ordered by blocks of 6 x 6 cells, which are culled one by one.
constexpr int32_t kBlockCells = 6;
constexpr int32_t kTileBlocks = kTileCells / kBlockCells;
constexpr uint32_t kBlockCount = static_cast<uint32_t>(kTileBlocks * kTileBlocks);
constexpr uint32_t kTileLevels = 11; // 24 m << level; level 10 (24576 m) is the root

// GroundVertex_Z, declaration 13. Colours are D3DCOLOR (blue in the low byte).
struct GroundVertex
{
    float pos0[3];
    uint32_t normal0;
    float pos1[3];
    int16_t blend[4]; // occlusion 0 and 1 (/256), morph start, 1 / morph length (/16384)
    uint32_t color0;  // alpha = weight of the second material
    uint32_t normal1;
    uint32_t color1;  // alpha = weight of the third material
    int16_t gloss[4]; // specular 0 and 1, decal alpha 0 and 1 (/256)
    int16_t decalUv[4]; // /4096
    int16_t uv[4];      // /256
};
static_assert(sizeof(GroundVertex) == 72, "GroundVertex_Z");

// A tile is split while the horizontal distance to its centre is below this times its size. Retail uses 2.0625
// everywhere (measured on six frames), where a cell covers up to 20 pixels of its 1800 pixel wide picture. 1.6 gives
// 14 pixels of 960 and is the least that keeps neighbours within one level of each other. The levels whose band fades
// the near materials (into 96 m) and the 100 m textures (into 768 m) keep the retail distance, the levels after
// them lead back to 1.6: f(n + 1) >= (f(n) + 1.58) / 2.
// `splitPercent` (default 100) scales the split distances while preserving the 1-level neighbour invariant
// f(n + 1) >= (f(n) + 1.582) / 2 and MorphStart >= 0, keeping crisp foreground tiles with zero cracks.
constexpr float SplitDistance(uint32_t level, bool coarse = false, uint32_t splitPercent = 100u, uint32_t minLevel = 0u)
{
    if (level == 0u)
        return 0.0f;
    constexpr float kSplit[] = {0.0f, 1.6f, 2.0625f, 1.85f, 1.75f, 2.0625f, 1.85f, 1.75f, 1.7f, 1.65f, 1.6f, 1.6f};
    if (splitPercent == 100u)
        return coarse ? 1.6f : kSplit[level];
    const float scale = static_cast<float>(splitPercent) * 0.01f;
    float prev = 0.0f;
    for (uint32_t l = 1u; l <= level; ++l)
    {
        if (l <= minLevel)
        {
            prev = 0.0f;
            continue;
        }
        const float base = coarse ? 1.6f : kSplit[l];
        float v = base * scale;
        if (l == minLevel + 1u)
        {
            if (v < 0.875f)
                v = 0.875f; // 2 * v - 1.75 >= 0 so MorphStart stays non-negative
        }
        else
        {
            const float floor = 0.5f * (prev + 1.582f);
            if (v < floor)
                v = floor;
        }
        prev = v;
    }
    return prev;
}
// Distance at which the vertices of a tile start to move to the next level; they arrive half a tile further.
constexpr float MorphStart(uint32_t level, bool coarse = false, uint32_t splitPercent = 100u, uint32_t minLevel = 0u)
{
    return (2.0f * SplitDistance(level + 1u, coarse, splitPercent, minLevel) - 1.75f) * kFinestTile *
           static_cast<float>(1u << level);
}
// Metres over which they do. `fadePercent` below 100: a later start with the same end, so that less of the picture has the
// upper and the lower textures of a tile over each other.
constexpr float MorphBand(uint32_t level, uint32_t fadePercent)
{
    return 0.005f * static_cast<float>(fadePercent) * kFinestTile * static_cast<float>(1u << level);
}

// Pixel shader tier for a ground block at nearest view depth `depth`: 0 = full 3-bump, 1 = 1-bump, 2 = 0-bump.
// Distances <= 0 disable that tier; distance == 1 applies unconditionally (including the block under the camera, depth == 0).
constexpr uint8_t GroundShaderTier(float depth, float oneBumpDist, float noBumpDist)
{
    if (noBumpDist > 0.0f && (noBumpDist <= 1.0f || depth > noBumpDist))
        return 2u;
    if (oneBumpDist > 0.0f && (oneBumpDist <= 1.0f || depth > oneBumpDist))
        return 1u;
    return 0u;
}

// Effective ground/horizon draw reach in metres for `farview` (<= 0 = retail 50200 m, > 0 clamped to [1000, 50200]).
constexpr float GroundFarDistance(int farViewMeters)
{
    if (farViewMeters <= 0)
        return 50200.0f;
    if (farViewMeters < 1000)
        return 1000.0f;
    if (farViewMeters > 50200)
        return 50200.0f;
    return static_cast<float>(farViewMeters);
}

struct TileKey
{
    int32_t x = 0, z = 0; // index of the tile in units of its size
    uint32_t level = 0;
    float Size() const { return kFinestTile * static_cast<float>(1u << level); }
    bool operator==(const TileKey& o) const { return x == o.x && z == o.z && level == o.level; }
};

// With the shorter split of `groundsplit` the near materials end at 48 m, in the original at 138. On slopes the 100 m rock beyond them has a
// strong relief whose dark patches make whole walls dark, so blocks with rock keep their near materials up to the end of the 96 m tiles
// (125 to 139 m with groundsplit 70). The tiles themselves stay as they are.
constexpr bool SteepTile(uint32_t level, bool coarseSplit) { return coarseSplit && (level == 1u || level == 2u); }
// Share of the rock in soil, rock and turf at a slope (0x007F7EA0)
inline float RockShare(float normalY)
{
    const float up = 2.0f * normalY - 1.0f, t = (up < 0.0f ? 0.0f : up > 1.0f ? 1.0f : up) * 2.0f - 1.0f;
    return 1.0f - ((2.0f - std::fabs(t)) * t * 0.5f + 0.5f);
}
// A block with a vertex above this counts. The vertices of an edge count for the blocks on both sides, so next to a block without near
// materials there is hardly any rock, only turf, which looks the same in both.
constexpr float kSteepRock = 0.25f;

// Triangles of one tile with the same textures.
struct GroundPart
{
    enum Pass : uint8_t
    {
        kNear,    // material layers in 5 m tiles; fades out over the morph band when a base lies below
        kBase,    // soil, rock and turf in 100 m tiles
        kFar,     // the same in 1000 m tiles
    };
    uint8_t layer[3] = {kNoLayer, kNoLayer, kNoLayer}; // bitmap slots of GenWorld_Z
    uint8_t pass = kBase;
    bool blended = false; // drawn over another part of the tile
    uint16_t decal = kNoDecal; // material slot of GenWorld_Z
    uint32_t firstVertex = 0, vertexCount = 0;
    uint32_t firstIndex = 0, indexCount = 0; // indices are relative to firstVertex
    uint16_t blockEnd[kBlockCount] = {};     // end of each block within the part, in indices
    // Hanging edges (GroundTile::edges): `edgeEnd` is the end of each block along each side, HangingEdge(side, block along it)
    uint32_t firstEdge = 0;
    uint16_t edgeEnd[4 * kTileBlocks] = {};
};

// Sides of a tile: highest x, lowest x, highest z, lowest z
constexpr uint32_t HangingEdge(uint32_t side, uint32_t block) { return side * static_cast<uint32_t>(kTileBlocks) + block; }
// The sides block n has part in, one bit each
constexpr uint32_t BlockSides(uint32_t n)
{
    constexpr uint32_t kLast = static_cast<uint32_t>(kTileBlocks) - 1u;
    const uint32_t i = n % static_cast<uint32_t>(kTileBlocks), j = n / static_cast<uint32_t>(kTileBlocks);
    return (i == 0u ? 1u : 0u) | (i == kLast ? 2u : 0u) | (j == 0u ? 4u : 0u) | (j == kLast ? 8u : 0u);
}
constexpr uint32_t BlockEdge(uint32_t n, uint32_t side)
{
    constexpr uint32_t kBlocks = static_cast<uint32_t>(kTileBlocks);
    return HangingEdge(side, side < 2u ? n / kBlocks : n % kBlocks);
}
// The sides of a tile that face the eye
inline uint32_t SidesTowards(const TileKey& key, float x, float z)
{
    const float size = key.Size(), x0 = static_cast<float>(key.x) * size, z0 = static_cast<float>(key.z) * size;
    return (x > x0 + size ? 1u : 0u) | (x < x0 ? 2u : 0u) | (z > z0 + size ? 4u : 0u) | (z < z0 ? 8u : 0u);
}

// Lowest and highest point of 3 x 3 pieces of a block (2 x 2 cells each, in the order of the blocks), in 255ths between those of the block,
// rounded outwards. The vertices with an odd number move into their even neighbour, so the borders of these pieces stay where they are.
constexpr int32_t kBlockPieces = 3;
struct BlockPieces
{
    uint8_t low[kBlockPieces * kBlockPieces], high[kBlockPieces * kBlockPieces]; // GroundHorizon reads both as 18 bytes in a row
};
static_assert(sizeof(BlockPieces) == 18, "BlockPieces");

// The lake over the 7 x 7 lattice points of a block, counted like its cells. Rivers are not in it: they are drawn see-through.
struct BlockLake
{
    uint64_t wet = 0u;    // one bit a point
    float level = 1e9f;   // the lowest water over them
    float dry = 1e9f;     // the lowest height of the other points, before and after the morph
};
constexpr uint64_t kAllWet = (1ull << ((kBlockCells + 1) * (kBlockCells + 1))) - 1ull;

struct GroundTile
{
    TileKey key;
    // Block n covers the cells kBlockCells * (n % kTileBlocks) and up from the edge with the highest x, and
    // kBlockCells * (n / kTileBlocks) and up from the one with the highest z.
    float blockMinY[kBlockCount] = {}, blockMaxY[kBlockCount] = {};
    BlockPieces pieces[kBlockCount] = {};
    BlockLake lake[kBlockCount];
    std::vector<GroundVertex> vertices;
    std::vector<uint16_t> indices;
    std::vector<GroundPart> parts;
    // Walls down from the sides of the tile (SetEdges), indices as in `indices`. Where tiles of two sizes meet, the coarser one moves to the
    // next size before the finer one has arrived, which leaves a gap; the wall of the tile behind it closes it with the colours of its edge.
    std::vector<uint16_t> edges;
    // Bit n: block n has rock on slopes; set in the 48 and 96 m tiles of the shorter split only, see SteepTile. A 96 m tile has near
    // parts for these blocks.
    uint32_t steep = 0u;
    // A vertex of the opaque parts for every lattice point, for draws that need positions only.
    uint16_t lattice[kTileVertices] = {};
};

// Triangles of one block of CoarseBlockCells(step) squared cells when only every `step`-th lattice point (1, 2, 4, 8) of
// a tile is drawn. Writes vertex numbers of the tile plus `base`, returns the end of the output.
constexpr int32_t CoarseBlockCells(int32_t step) { return step <= 2 ? kBlockCells : step * 3; }
inline uint16_t* WriteCoarseBlock(const uint16_t* lattice, int32_t step, int32_t bx, int32_t bz, uint16_t base, uint16_t* out)
{
    const int32_t cells = CoarseBlockCells(step);
    for (int32_t j = bz * cells; j < (bz + 1) * cells; j += step)
    {
        const uint16_t* near = lattice + j * kTileSide + bx * cells;
        const uint16_t* far = near + step * kTileSide;
        for (int32_t i = 0; i < cells; i += step)
        {
            const uint16_t a = static_cast<uint16_t>(near[i] + base), b = static_cast<uint16_t>(near[i + step] + base);
            const uint16_t c = static_cast<uint16_t>(far[i] + base), d = static_cast<uint16_t>(far[i + step] + base);
            *out++ = a;
            *out++ = b;
            *out++ = c;
            *out++ = b;
            *out++ = d;
            *out++ = c;
        }
    }
    return out;
}

// Light that reaches the ground through the trees, 0 .. 1 (0x00772110).
using CanopyLightFn = float (*)(void* user, float x, float y, float z);

class GroundTileBuilder
{
public:
    explicit GroundTileBuilder(const GroundWorld* world);
    void SetCanopyLight(CanopyLightFn fn, void* user)
    {
        m_canopy = fn;
        m_canopyUser = user;
    }
    // Parts of the near pass with fewer triangles are dissolved into the others; 0 = groups as in retail.
    void SetMinPartTriangles(uint32_t count) { m_minPartTriangles = count; }
    // Cells next to each other in the order of the triangles: a block of 6 row by row, or in two halves of 3 for a chip that
    // keeps fewer than 14 vertices. The same for all tiles, since full parts share one list.
    void SetNarrowStrips(bool narrow) { m_stripCells = narrow ? kBlockCells / 2 : kBlockCells; }
    void SetEdges(bool on) { m_edges = on; } // GroundTile::edges
    // Split distance settings matching TileSelection::Run (coarseSplit, splitPercent, minLevel).
    void SetSplit(bool coarse, uint32_t splitPercent = 100u, uint32_t minLevel = 0u, uint32_t fadePercent = 100u)
    {
        m_fadePercent = fadePercent;
        m_coarseSplit = coarse;
        m_splitPercent = splitPercent;
        m_minLevel = minLevel;
    }
    void Build(const TileKey& key, GroundTile* tile);

private:
    // One lattice point of the tile with what the vertices need of its surface (the 0x90-byte retail record).
    struct Point
    {
        float height, morphHeight;
        Vec3f normal, morphNormal;
        float occlusion, morphOcclusion;
        uint32_t near, mid, far; // colours, alpha = gloss
        uint8_t weight[4], layer[4];
        uint16_t decal;
        float decalAlpha, decalU, decalV;
        float roadShare;
        float lake; // level of the lake over the point, kNoWater without one
    };
    // Vertex before packing (0x9C bytes in retail).
    struct Work
    {
        float pos[2][3];
        float normal[2][3];
        float occlusion[2], gloss[2], decalAlpha[2];
        float decalUv[2][2], uv[2][2];
        float colour[2][4];
        uint8_t weight1, weight2;
    };
    float Light(float x, float y, float z) const { return m_canopy ? m_canopy(m_canopyUser, x, y, z) : 1.0f; }
    static Vec3f Normal(float x, float y, float z)
    {
        const float inv = 1.0f / std::sqrt(x * x + y * y + z * z);
        return {x * inv, y * inv, z * inv};
    }
    void BuildPoints(const TileKey& key);
    void BuildPieces(GroundTile* tile) const;
    void BuildLake(GroundTile* tile) const;
    float SetSurface(const GroundPoint& at, Point* p, float light);
    uint16_t DecalOf(const uint16_t* corners) const;
    void BuildWork(const TileKey& key);
    void CutDecals();
    uint32_t SteepBlocks() const;
    void AddNearParts(float size, uint32_t blocks, GroundTile* tile); // of the blocks whose bit is set
    void AddWholeParts(float size, GroundPart::Pass pass, bool blended, GroundTile* tile);
    void AddPart(const GroundPart& part, float uvScale, float size, GroundTile* tile);
    void AddEdges(GroundPart* part, GroundTile* tile) const;
    float TurfShare(const Point& p) const;

    GroundField m_field;
    CanopyLightFn m_canopy = nullptr;
    void* m_canopyUser = nullptr;
    std::vector<Point> m_points;
    std::vector<GroundPoint> m_state;
    std::vector<Work> m_work;
    std::vector<float> m_heights; // lattice with a border of two
    std::vector<uint16_t> m_corners; // triangles of the part being built
    std::vector<uint16_t> m_ordered; // the same by blocks
    std::vector<uint16_t> m_slot;
    std::vector<GroundPart> m_parts;
    uint32_t m_minPartTriangles = 0;
    bool m_coarseSplit = false;
    uint32_t m_splitPercent = 100u;
    uint32_t m_minLevel = 0u;
    uint32_t m_fadePercent = 100u;
    int32_t m_stripCells = kBlockCells;
    bool m_edges = false;
};

} // namespace retail_ground
} // namespace fuelgx
