#include "retail_ground_mesh.h"

#include <algorithm>
#include <cmath>

namespace fuelgx
{
namespace retail_ground
{

namespace
{

constexpr int32_t kBorder = 2;
constexpr int32_t kLattice = kTileSide + 2 * kBorder;

constexpr float kFineColourSize = 30.0f;  // smaller tiles are drawn with the colour between the grass blades
constexpr float kFarColourSize = 600.0f;  // tiles from here on have the grass mixed into their colour
constexpr float kDistantSize = 1536.0f;    // tiles beyond the streamed roads
constexpr float kNearUv = 0.2f, kBaseUv = 0.01f, kFarUv = 0.001f;
constexpr uint32_t kKeptWeightPercent = 40u;
constexpr uint8_t kSoilBitmap = 17u, kRockBitmap = 20u, kTurfBitmap = 21u;

uint8_t ToByte(float v)
{
    return static_cast<uint8_t>(FloorToInt(Clamp01(v) * 255.0f + 0.5f));
}

int16_t ToShort(float v)
{
    return static_cast<int16_t>(std::min(32767, std::max(-32768, FloorToInt(v + 0.5f))));
}

uint32_t PackColour(const GroundColour& c, float alpha)
{
    return (static_cast<uint32_t>(ToByte(alpha)) << 24) | (static_cast<uint32_t>(ToByte(c.r)) << 16) |
           (static_cast<uint32_t>(ToByte(c.g)) << 8) | ToByte(c.b);
}

uint32_t PackNormal(const float* n)
{
    return PackColour({n[0] * 0.5f + 0.5f, n[1] * 0.5f + 0.5f, n[2] * 0.5f + 0.5f}, 0.0f);
}

void Unpack(uint32_t c, float* rgba)
{
    rgba[0] = static_cast<float>((c >> 16) & 255u);
    rgba[1] = static_cast<float>((c >> 8) & 255u);
    rgba[2] = static_cast<float>(c & 255u);
    rgba[3] = static_cast<float>(c >> 24);
}

// Light left in a hollow: the curvature of the four neighbours along the normal (0x007F90D0).
float HollowLight(float y, float left, float right, float up, float down, float step)
{
    const float dx = left - right, dz = up - down;
    const float inv = 1.0f / std::sqrt(dx * dx + dz * dz + 4.0f * step * step);
    const float ny = 2.0f * step * inv;
    // The horizontal parts of the neighbours cancel out, their heights do not.
    const float c = ny * (y - (left + right + up + down) * 0.25f) / step;
    const float s = std::fabs(c);
    return ((4.0f - s) * c * c + (4.0f - 6.0f * s)) * c * 1.5f + 1.0f;
}

} // namespace

// The level of the opaque water over a point, by the rules of VisibleWater and RetailWaterSurface
static float LakeLevel(const GroundField& field, const GroundPoint& at, const GroundSurface& s)
{
    const float level = WaterLevel(at, s);
    if (level == kNoWater || s.gulchShare > 0.99f)
        return kNoWater;
    return at.gulchDepth > 2.0f || field.LakeDepth({at.x, at.height, at.z}) > 2.0f ? level : kNoWater;
}

GroundTileBuilder::GroundTileBuilder(const GroundWorld* world)
    : m_field(world), m_points(kTileVertices), m_state(kTileVertices), m_work(kTileVertices),
      m_heights(static_cast<size_t>(kLattice) * kLattice), m_slot(kTileVertices)
{
}

float GroundTileBuilder::TurfShare(const Point& p) const
{
    float sum = 0.0f;
    for (int32_t i = 0; i < 4; ++i)
    {
        const uint8_t id = p.layer[i];
        if ((id >= 6u && id <= 9u) || id == 24u || (id >= 36u && id <= 39u))
            sum += static_cast<float>(p.weight[i]);
    }
    return p.roadShare + sum * (1.0f / 255.0f);
}

void GroundTileBuilder::BuildPoints(const TileKey& key)
{
    const float size = key.Size(), step = size / static_cast<float>(kTileCells);
    const float maxX = static_cast<float>(key.x + 1) * size, maxZ = static_cast<float>(key.z + 1) * size;
    const bool fine = size < 120.0f;
    const bool wide = size < 60.0f;
    const auto lattice = [&](int32_t i, int32_t j) -> float& {
        return m_heights[static_cast<size_t>((j + kBorder) * kLattice + i + kBorder)];
    };
    GroundPoint point;
    if (fine)
    {
        const auto fill = [&](int32_t i, int32_t j) {
            lattice(i, j) = m_field.Height(maxX - static_cast<float>(i) * step, maxZ - static_cast<float>(j) * step);
        };
        for (int32_t k = 0; k < kTileSide; ++k)
        {
            for (int32_t b = 1; b <= (wide && (k & 1) == 0 ? 2 : 1); ++b)
            {
                fill(-b, k);
                fill(kTileCells + b, k);
                fill(k, -b);
                fill(k, kTileCells + b);
            }
        }
    }
    for (int32_t j = 0; j < kTileSide; ++j)
    {
        for (int32_t i = 0; i < kTileSide; ++i)
        {
            Point& p = m_points[static_cast<size_t>(j * kTileSide + i)];
            const float x = maxX - static_cast<float>(i) * step, z = maxZ - static_cast<float>(j) * step;
            // The surface record of the fine tiles is needed after all heights are known; the coarse ones carry
            // everything themselves.
            if (fine)
            {
                m_field.Evaluate(x, z, &point);
                lattice(i, j) = point.height;
                p.height = p.morphHeight = point.height;
                p.morphNormal = point.mapNormal;
                m_state[static_cast<size_t>(j * kTileSide + i)] = point;
                continue;
            }
            if (size >= kDistantSize)
                m_field.EvaluateDistant(x, z, &point);
            else
                m_field.Evaluate(x, z, &point);
            const float landscape = std::max(point.mapHeight, point.mesaHeight);
            if (size >= 240.0f)
                point.height = landscape;
            p.height = point.height;
            p.morphHeight = landscape;
            p.normal = p.morphNormal = point.mapNormal;
            SetSurface(point, &p, 1.0f);
            const float hollow = Clamp01(m_field.Map(kMapOcclusion, x, z));
            p.occlusion = std::floor(hollow * 64.0f + 0.5f) * (1.0f / 64.0f);
            p.morphOcclusion = hollow;
        }
    }
    if (!fine)
        return;
    for (int32_t j = 0; j < kTileSide; ++j)
    {
        for (int32_t i = 0; i < kTileSide; ++i)
        {
            Point& p = m_points[static_cast<size_t>(j * kTileSide + i)];
            const GroundPoint& at = m_state[static_cast<size_t>(j * kTileSide + i)];
            // The index runs against the axes: i + 1 is the neighbour at x - step.
            const float left = lattice(i + 1, j), right = lattice(i - 1, j);
            const float up = lattice(i, j + 1), down = lattice(i, j - 1);
            p.normal = Normal(left - right, 2.0f * step, up - down);
            const float light = Light(at.x, p.height, at.z);
            const float cover = SetSurface(at, &p, light);
            const float hollow = HollowLight(p.height, left, right, up, down, step);
            p.occlusion = std::floor(Clamp01(cover * hollow) * 64.0f + 0.5f) * (1.0f / 64.0f);
            if (((i | j) & 1) != 0)
                continue; // morph values come from the even neighbours
            if (wide)
            {
                p.morphNormal = Normal(lattice(i + 2, j) - lattice(i - 2, j), 4.0f * step,
                                       lattice(i, j + 2) - lattice(i, j - 2));
                p.morphOcclusion = Clamp01(cover * hollow);
            }
            else
                p.morphOcclusion = Clamp01(m_field.Map(kMapOcclusion, at.x, at.z));
        }
    }
}

// Returns the light under trees and cover, in the steps of 1/64 retail stores.
float GroundTileBuilder::SetSurface(const GroundPoint& at, Point* p, float light)
{
    GroundSurface s;
    m_field.Surface(at, p->normal, light, &s);
    p->near = PackColour(s.near, s.tarmac);
    p->mid = PackColour(s.mid, s.tarmac);
    p->far = PackColour(s.far, 0.0f);
    for (int32_t i = 0; i < 4; ++i)
    {
        p->weight[i] = ToByte(s.layerWeight[i]);
        p->layer[i] = s.layerId[i];
    }
    p->decal = s.decal;
    p->decalAlpha = std::floor(Clamp01(s.decalAlpha) * 64.0f) * (1.0f / 64.0f);
    p->decalU = s.decalU;
    p->decalV = s.decalV;
    p->roadShare = std::floor(Clamp01(s.roadShare) * 64.0f) * (1.0f / 64.0f);
    p->lake = LakeLevel(m_field, at, s);
    return std::floor(Clamp01(s.occlusion) * 64.0f) * (1.0f / 64.0f);
}

void GroundTileBuilder::BuildWork(const TileKey& key)
{
    const float size = key.Size(), step = size / static_cast<float>(kTileCells);
    const float maxX = static_cast<float>(key.x + 1) * size, maxZ = static_cast<float>(key.z + 1) * size;
    float firstV = 1e9f;
    bool decals = false;
    for (const Point& p : m_points)
    {
        if (p.decal != kNoDecal && p.decalAlpha > 0.001f)
        {
            firstV = std::min(firstV, p.decalV);
            decals = true;
        }
    }
    firstV = decals ? std::floor(firstV) : 0.0f;

    float waveX[kTileSide], waveZ[kTileSide];
    for (int32_t i = 0; i < kTileSide; ++i)
    {
        const float x = maxX - static_cast<float>(i) * step, z = maxZ - static_cast<float>(i) * step;
        waveX[i] = 2.0f * std::sin(x * 0.2f) + 5.0f * std::sin(x * 0.02f);
        waveZ[i] = 2.0f * std::sin(z * 0.2f) + 5.0f * std::sin(z * 0.02f);
    }
    for (int32_t j = 0; j < kTileSide; ++j)
    {
        for (int32_t i = 0; i < kTileSide; ++i)
        {
            const size_t index = static_cast<size_t>(j * kTileSide + i);
            const Point& p = m_points[index];
            Work& w = m_work[index];
            const float x = maxX - static_cast<float>(i) * step, z = maxZ - static_cast<float>(j) * step;
            w.pos[0][0] = w.pos[1][0] = x;
            w.pos[0][1] = p.height;
            w.pos[1][1] = p.morphHeight;
            w.pos[0][2] = w.pos[1][2] = z;
            w.normal[0][0] = p.normal.x;
            w.normal[0][1] = p.normal.y;
            w.normal[0][2] = p.normal.z;
            w.normal[1][0] = p.morphNormal.x;
            w.normal[1][1] = p.morphNormal.y;
            w.normal[1][2] = p.morphNormal.z;
            w.occlusion[0] = Clamp01(p.occlusion * 0.8f + 0.2f);
            w.occlusion[1] = Clamp01(p.morphOcclusion * 0.8f + 0.2f);
            w.decalAlpha[0] = w.decalAlpha[1] = p.decalAlpha;
            w.decalUv[0][0] = w.decalUv[1][0] = p.decalU;
            w.decalUv[0][1] = w.decalUv[1][1] = p.decalV - firstV;
            w.uv[0][0] = w.uv[1][0] = x + waveZ[j];
            w.uv[0][1] = w.uv[1][1] = z + waveX[i];
            const uint32_t own = size < kFineColourSize ? p.mid : size < kFarColourSize ? p.near : p.far;
            const uint32_t next = size * 2.0f < kFineColourSize ? p.mid : size * 2.0f < kFarColourSize ? p.near : p.far;
            Unpack(own, w.colour[0]);
            Unpack(next, w.colour[1]);
            w.gloss[0] = static_cast<float>((size < kFineColourSize ? p.mid : p.near) >> 24) * (0.25f / 255.0f);
            w.gloss[1] = static_cast<float>(p.near >> 24) * (0.25f / 255.0f);
        }
    }
    // The other vertices move into their even neighbour, which is a vertex of the next coarser tile.
    for (int32_t j = 0; j < kTileSide; ++j)
    {
        for (int32_t i = 0; i < kTileSide; ++i)
        {
            if (((i | j) & 1) == 0)
                continue;
            Work& w = m_work[static_cast<size_t>(j * kTileSide + i)];
            const Work& to = m_work[static_cast<size_t>((j & ~1) * kTileSide + (i & ~1))];
            std::copy(to.pos[1], to.pos[1] + 3, w.pos[1]);
            std::copy(to.normal[1], to.normal[1] + 3, w.normal[1]);
            std::copy(to.colour[1], to.colour[1] + 4, w.colour[1]);
            std::copy(to.decalUv[1], to.decalUv[1] + 2, w.decalUv[1]);
            std::copy(to.uv[1], to.uv[1] + 2, w.uv[1]);
            w.occlusion[1] = to.occlusion[1];
            w.gloss[1] = to.gloss[1];
            w.decalAlpha[1] = to.decalAlpha[1];
        }
    }
    if (decals)
        CutDecals();
}

// Where the coordinates of two roads meet the decal would be squeezed into one cell: hide it there.
void GroundTileBuilder::CutDecals()
{
    static constexpr int8_t kAround[8][2] = {{-1, 0}, {-1, -1}, {-1, 1}, {1, 0}, {1, -1}, {1, 1}, {0, -1}, {0, 1}};
    for (int32_t j = 0; j < kTileSide; ++j)
    {
        for (int32_t i = 0; i < kTileSide; ++i)
        {
            Work& w = m_work[static_cast<size_t>(j * kTileSide + i)];
            if (w.decalAlpha[0] <= 0.01f)
                continue;
            for (const auto& d : kAround)
            {
                const int32_t ni = i + d[0], nj = j + d[1];
                if (ni < 0 || ni >= kTileSide || nj < 0 || nj >= kTileSide)
                    continue;
                Work& n = m_work[static_cast<size_t>(nj * kTileSide + ni)];
                if (n.decalAlpha[0] > 0.01f && (std::fabs(n.decalUv[0][0] - w.decalUv[0][0]) > 0.5f ||
                                                std::fabs(n.decalUv[0][1] - w.decalUv[0][1]) > 0.5f))
                    w.decalAlpha[0] = n.decalAlpha[0] = 0.0f;
            }
        }
    }
}

constexpr float kEdgeCells = 0.5f; // a hanging edge reaches this many cells below the edge
// Corner points of triangle `half` of a cell.
static void CellCorners(int32_t i, int32_t j, int32_t half, uint16_t* c)
{
    const uint16_t at = static_cast<uint16_t>(j * kTileSide + i);
    c[0] = static_cast<uint16_t>(at + half);
    c[1] = static_cast<uint16_t>(half == 0 ? at + 1 : at + kTileSide + 1);
    c[2] = static_cast<uint16_t>(at + kTileSide);
}

// Packs the triangles collected in m_corners with the weights set in m_work.
void GroundTileBuilder::AddPart(const GroundPart& description, float uvScale, float size, GroundTile* tile)
{
    GroundPart part = description;
    part.firstVertex = static_cast<uint32_t>(tile->vertices.size());
    part.firstIndex = static_cast<uint32_t>(tile->indices.size());
    // The third corner of a triangle is the one below its cell.
    const auto blockOf = [](uint16_t third) {
        return static_cast<uint32_t>((third / kTileSide - 1) / kBlockCells * kTileBlocks + third % kTileSide / kBlockCells);
    };
    const uint32_t strips = static_cast<uint32_t>(kBlockCells / m_stripCells); // of a block, one after the other
    const auto stripOf = [&](uint16_t third) {
        return blockOf(third) * strips + static_cast<uint32_t>(third % kTileSide % kBlockCells / m_stripCells);
    };
    uint32_t start[kBlockCount * 2u + 1u] = {};
    for (size_t k = 2u; k < m_corners.size(); k += 3u)
        start[stripOf(m_corners[k]) + 1u] += 3u;
    for (uint32_t n = 0; n < kBlockCount * strips; ++n)
    {
        start[n + 1u] += start[n];
        part.blockEnd[n / strips] = static_cast<uint16_t>(start[n + 1u]);
    }
    m_ordered.resize(m_corners.size());
    for (size_t k = 0; k < m_corners.size(); k += 3u)
    {
        uint32_t& at = start[stripOf(m_corners[k + 2u])];
        std::copy(&m_corners[k], &m_corners[k] + 3, &m_ordered[at]);
        at += 3u;
    }

    std::fill(m_slot.begin(), m_slot.end(), 0xFFFFu);
    tile->indices.resize(part.firstIndex + m_ordered.size());
    uint16_t* index = tile->indices.data() + part.firstIndex;
    float minU = 1e18f, minV = 1e18f;
    uint32_t count = 0;
    for (const uint16_t c : m_ordered)
    {
        if (m_slot[c] == 0xFFFFu)
        {
            m_slot[c] = static_cast<uint16_t>(count++);
            const Work& w = m_work[c];
            minU = std::min(minU, std::min(w.uv[0][0], w.uv[1][0]) * uvScale);
            minV = std::min(minV, std::min(w.uv[0][1], w.uv[1][1]) * uvScale);
        }
        *index++ = m_slot[c];
    }
    minU = std::floor(minU);
    minV = std::floor(minV);
    tile->vertices.resize(part.firstVertex + count);
    const float band = MorphBand(tile->key.level, m_fadePercent);
    const int16_t morphStart = ToShort(MorphStart(tile->key.level, m_coarseSplit, m_splitPercent, m_minLevel) + 0.5f * size - band),
                  morphScale = ToShort(16384.0f / band);
    for (size_t c = 0; c < m_slot.size(); ++c)
    {
        if (m_slot[c] == 0xFFFFu)
            continue;
        const Work& w = m_work[c];
        if (!part.blended)
            tile->lattice[c] = static_cast<uint16_t>(part.firstVertex + m_slot[c]);
        GroundVertex& v = tile->vertices[part.firstVertex + m_slot[c]];
        for (int32_t k = 0; k < 3; ++k)
        {
            v.pos0[k] = w.pos[0][k];
            v.pos1[k] = w.pos[1][k];
        }
        v.normal0 = PackNormal(w.normal[0]);
        v.normal1 = PackNormal(w.normal[1]);
        v.blend[0] = ToShort(w.occlusion[0] * 256.0f);
        v.blend[1] = ToShort(w.occlusion[1] * 256.0f);
        v.blend[2] = morphStart;
        v.blend[3] = morphScale;
        const auto colour = [](const float* rgb, uint8_t alpha) {
            return (static_cast<uint32_t>(alpha) << 24) | (static_cast<uint32_t>(rgb[0] + 0.5f) << 16) |
                   (static_cast<uint32_t>(rgb[1] + 0.5f) << 8) | static_cast<uint32_t>(rgb[2] + 0.5f);
        };
        v.color0 = colour(w.colour[0], w.weight1);
        v.color1 = colour(w.colour[1], w.weight2);
        for (int32_t k = 0; k < 2; ++k)
        {
            v.gloss[k] = ToShort(w.gloss[k] * 256.0f);
            v.gloss[2 + k] = ToShort(w.decalAlpha[k] * 256.0f);
            v.decalUv[2 * k] = ToShort(w.decalUv[k][0] * 4096.0f);
            v.decalUv[2 * k + 1] = ToShort(w.decalUv[k][1] * 4096.0f);
            v.uv[2 * k] = ToShort((w.uv[k][0] * uvScale - minU) * 256.0f);
            v.uv[2 * k + 1] = ToShort((w.uv[k][1] * uvScale - minV) * 256.0f);
        }
    }
    part.vertexCount = count;
    part.indexCount = static_cast<uint32_t>(m_corners.size());
    part.firstEdge = static_cast<uint32_t>(tile->edges.size());
    if (m_edges)
        AddEdges(&part, tile);
    tile->parts.push_back(part);
}

// A wall under the sides of the tile. Each block along a side has two lower corners, which it shares with the next one; the cells' edges are
// joined to them as two fans with a triangle between them. The vertices of a side move along it only, so the wall stays in its plane.
void GroundTileBuilder::AddEdges(GroundPart* part, GroundTile* tile) const
{
    bool has[4][kTileCells] = {};
    for (size_t k = 0; k < m_corners.size(); k += 3u)
    {
        const int32_t third = m_corners[k + 2u], j = third / kTileSide - 1, i = third % kTileSide;
        const bool second = m_corners[k] != j * kTileSide + i; // CellCorners
        if (!second && i == 0)
            has[0][j] = true;
        if (second && i == kTileCells - 1)
            has[1][j] = true;
        if (!second && j == 0)
            has[2][i] = true;
        if (second && j == kTileCells - 1)
            has[3][i] = true;
    }
    const auto point = [](int32_t side, int32_t k) {
        constexpr int32_t kLast = kTileCells;
        return static_cast<size_t>(side == 0 ? k * kTileSide : side == 1 ? k * kTileSide + kLast : side == 2 ? k : kLast * kTileSide + k);
    };
    constexpr int32_t kAround = kTileBlocks + 1; // corners of blocks along a side
    const auto cornerOf = [](size_t at) { return at / kTileSide / kBlockCells * kAround + at % kTileSide / kBlockCells; };
    // Below the line through every cell's edge, or a triangle of a fan would turn round, and below the finer ground in front.
    float low[kAround * kAround];
    std::fill(low, low + kAround * kAround, 1e9f);
    for (int32_t side = 0; side < 4; ++side)
        for (int32_t k = 0; k < kTileCells; ++k)
        {
            const int32_t from = k / kBlockCells * kBlockCells, to = from + kBlockCells, corner = k - from < kBlockCells / 2 ? from : to;
            const auto line = [&](int32_t b, int32_t v) {
                const float ya = m_work[point(side, k)].pos[v][1], yb = m_work[point(side, b)].pos[v][1];
                const float y = std::min(std::min(ya, yb), ya + (yb - ya) * static_cast<float>(corner - k) / static_cast<float>(b - k));
                for (const int32_t end : {from, to})
                    low[cornerOf(point(side, end))] = std::min(low[cornerOf(point(side, end))], y);
            };
            line(k + 1, 0);
            if ((k & 1) == 0)
                line(k + 2, 1);
        }
    uint16_t made[kAround * kAround];
    std::fill(made, made + kAround * kAround, 0xFFFFu);
    for (int32_t side = 0; side < 4; ++side)
    {
        const bool turned = side == 0 || side == 3; // which way round the wall faces outwards
        // The vertex below a corner of a block, with the colours of the corner or else of vertex `like`
        const auto bottom = [&](int32_t k, uint16_t like) {
            const size_t at = point(side, k);
            uint16_t& vertex = made[cornerOf(at)];
            if (vertex == 0xFFFFu)
            {
                GroundVertex v = tile->vertices[part->firstVertex + (m_slot[at] != 0xFFFFu ? m_slot[at] : like)];
                v.pos0[0] = v.pos1[0] = m_work[at].pos[0][0];
                v.pos0[1] = v.pos1[1] = low[cornerOf(at)] - kEdgeCells * tile->key.Size() / static_cast<float>(kTileCells);
                v.pos0[2] = v.pos1[2] = m_work[at].pos[0][2];
                vertex = static_cast<uint16_t>(part->vertexCount++);
                tile->vertices.push_back(v);
            }
            return vertex;
        };
        const auto add = [&](uint16_t a, uint16_t b, uint16_t c) {
            tile->edges.push_back(a);
            tile->edges.push_back(turned ? c : b);
            tile->edges.push_back(turned ? b : c);
        };
        for (int32_t k = 0; k < kTileCells; ++k)
        {
            const int32_t from = k / kBlockCells * kBlockCells, to = from + kBlockCells;
            if (has[side][k])
            {
                const uint16_t a = m_slot[point(side, k)], b = m_slot[point(side, k + 1)];
                add(b, a, bottom(k - from < kBlockCells / 2 ? from : to, a));
                if (k - from == kBlockCells / 2)
                    add(a, bottom(from, a), bottom(to, a));
            }
            part->edgeEnd[HangingEdge(static_cast<uint32_t>(side), static_cast<uint32_t>(k / kBlockCells))] =
                static_cast<uint16_t>(tile->edges.size() - part->firstEdge);
        }
    }
}

uint16_t GroundTileBuilder::DecalOf(const uint16_t* corners) const
{
    // Order of retail: first, third, second corner.
    for (const int32_t k : {0, 2, 1})
    {
        if (m_points[corners[k]].decal != kNoDecal)
            return m_points[corners[k]].decal;
    }
    return kNoDecal;
}

// Groups by the three heaviest layers of each triangle (0x007F9B50 from 0x007FA7A0).
void GroundTileBuilder::AddNearParts(float size, uint32_t blocks, GroundTile* tile)
{
    constexpr int32_t kTriangles = kTileCells * kTileCells * 2;
    constexpr uint16_t kUnassigned = 0xFFFFu, kLeftOut = 0xFFFEu;
    struct Triangle
    {
        uint8_t layer[3];
        uint16_t decal;
        uint16_t part;
    };
    Triangle triangles[kTriangles];
    const uint32_t threshold = size <= 30.0f ? 0x20u : 0x40u;
    uint16_t corners[3];
    for (int32_t t = 0; t < kTriangles; ++t)
    {
        Triangle& tri = triangles[t];
        CellCorners((t / 2) % kTileCells, (t / 2) / kTileCells, t & 1, corners);
        const int32_t cell = t / 2, block = cell / kTileCells / kBlockCells * kTileBlocks + cell % kTileCells / kBlockCells;
        tri.part = (blocks >> block & 1u) != 0u ? kUnassigned : kLeftOut;
        if (tri.part == kLeftOut)
            continue;
        tri.decal = DecalOf(corners);
        // The three strongest layers of the corners, the lower one first when two are equal.
        uint32_t top[3] = {0u, 0u, 0u}, id[3] = {0u, 0u, 0u};
        for (uint32_t n = 0; n < 12u; ++n)
        {
            const uint32_t layer = m_points[corners[n >> 2]].layer[n & 3u];
            uint32_t weight = m_points[corners[n >> 2]].weight[n & 3u];
            if (weight == 0u || layer == kNoLayer)
                continue;
            uint32_t at = 3u;
            bool known = false;
            for (uint32_t k = 0; k < 3u; ++k)
            {
                if (top[k] == 0u || id[k] != layer)
                    continue;
                known = weight <= top[k];
                for (uint32_t m = k; m < 2u && !known; ++m) // comes back in further up
                {
                    top[m] = top[m + 1u];
                    id[m] = id[m + 1u];
                }
                if (!known)
                    top[2] = 0u;
                break;
            }
            if (known)
                continue;
            while (at > 0u && (weight > top[at - 1u] || (weight == top[at - 1u] && layer < id[at - 1u])))
                --at;
            for (uint32_t k = 2u; k > at; --k)
            {
                top[k] = top[k - 1u];
                id[k] = id[k - 1u];
            }
            if (at < 3u)
            {
                top[at] = weight;
                id[at] = layer;
            }
        }
        const uint32_t used = top[2] > threshold ? 3u : top[1] > threshold ? 2u : 1u;
        std::sort(id, id + used);
        for (uint32_t k = 0; k < 3u; ++k)
            tri.layer[k] = k < used ? static_cast<uint8_t>(id[k]) : kNoLayer;
    }

    std::vector<GroundPart>& parts = m_parts;
    parts.clear();
    for (;;)
    {
        GroundPart part;
        part.pass = GroundPart::kNear;
        part.blended = size > 30.0f;
        bool open = false;
        for (const Triangle& tri : triangles)
        {
            if (tri.part != kUnassigned)
                continue;
            open = true;
            if (tri.decal != kNoDecal)
            {
                part.decal = tri.decal;
                break;
            }
        }
        if (!open)
            break;
        for (int32_t rank = 2; rank >= 0 && part.layer[0] == kNoLayer; --rank)
        {
            for (const Triangle& tri : triangles)
            {
                if (tri.part == kUnassigned && tri.decal == part.decal && tri.layer[rank] != kNoLayer)
                {
                    std::copy(tri.layer, tri.layer + 3, part.layer);
                    break;
                }
            }
        }
        for (Triangle& tri : triangles)
        {
            if (tri.part != kUnassigned || (tri.decal != kNoDecal && tri.decal != part.decal))
                continue;
            bool inside = true;
            for (const uint8_t layer : tri.layer)
                inside = inside && (layer == kNoLayer || layer == part.layer[0] || layer == part.layer[1] ||
                                    layer == part.layer[2]);
            if (!inside)
                continue;
            tri.part = static_cast<uint16_t>(parts.size());
            ++part.indexCount;
        }
        parts.push_back(part);
    }

    // Retail draws a handful of triangles with textures of their own hundreds of times per frame. A triangle of
    // such a splinter goes to a neighbour that has its heaviest layers.
    for (int32_t t = 0; t < kTriangles && m_minPartTriangles > 0u; ++t)
    {
        Triangle& tri = triangles[t];
        if (tri.part == kLeftOut || parts[tri.part].indexCount >= m_minPartTriangles)
            continue;
        CellCorners((t / 2) % kTileCells, (t / 2) / kTileCells, t & 1, corners);
        uint32_t best = tri.part, bestWeight = 0u, total = 0u;
        for (const uint16_t c : corners)
        {
            for (const uint8_t w : m_points[c].weight)
                total += w;
        }
        for (uint32_t n = 0; n < parts.size(); ++n)
        {
            const GroundPart& part = parts[n];
            if (part.indexCount < m_minPartTriangles || (tri.decal != kNoDecal && tri.decal != part.decal))
                continue;
            uint32_t weight = 0u;
            for (const uint16_t c : corners)
            {
                const Point& p = m_points[c];
                for (int32_t k = 0; k < 4; ++k)
                {
                    if (p.layer[k] == part.layer[0] || p.layer[k] == part.layer[1] || p.layer[k] == part.layer[2])
                        weight += p.weight[k];
                }
            }
            if (weight > bestWeight)
            {
                bestWeight = weight;
                best = n;
            }
        }
        if (bestWeight * 100u >= total * kKeptWeightPercent)
            tri.part = static_cast<uint16_t>(best);
    }

    for (uint32_t n = 0; n < parts.size(); ++n)
    {
        const GroundPart& part = parts[n];
        m_corners.clear();
        for (int32_t t = 0; t < kTriangles; ++t)
        {
            if (triangles[t].part != n)
                continue;
            CellCorners((t / 2) % kTileCells, (t / 2) / kTileCells, t & 1, corners);
            m_corners.insert(m_corners.end(), corners, corners + 3);
        }
        if (m_corners.empty())
            continue;
        for (const uint16_t c : m_corners)
        {
            const Point& p = m_points[c];
            float w[3] = {0.0f, 0.0f, 0.0f};
            for (int32_t k = 0; k < 3; ++k)
            {
                for (int32_t i = 0; i < 4 && part.layer[k] != kNoLayer; ++i)
                {
                    if (p.layer[i] == part.layer[k])
                    {
                        w[k] = static_cast<float>(p.weight[i]) * (1.0f / 255.0f);
                        break;
                    }
                }
            }
            // Weights of the two blends (0x007F8BE0).
            const float two = w[0] + w[1];
            m_work[c].weight1 = w[1] > 0.0f ? static_cast<uint8_t>(FloorToInt(w[1] / two * 255.0f)) : 0u;
            m_work[c].weight2 =
                w[2] > 0.0f ? static_cast<uint8_t>(FloorToInt(Clamp01(std::max(w[2], 1.0f - two)) * 255.0f)) : 0u;
        }
        AddPart(part, kNearUv, size, tile);
    }
}

uint32_t GroundTileBuilder::SteepBlocks() const
{
    uint32_t steep = 0u;
    for (int32_t n = 0; n < static_cast<int32_t>(kBlockCount); ++n)
        for (int32_t k = 0; k < (kBlockCells + 1) * (kBlockCells + 1); ++k)
        {
            const int32_t j = n / kTileBlocks * kBlockCells + k / (kBlockCells + 1), i = n % kTileBlocks * kBlockCells + k % (kBlockCells + 1);
            if (RockShare(m_points[static_cast<size_t>(j * kTileSide + i)].normal.y) > kSteepRock)
                steep |= 1u << n;
        }
    return steep;
}

// Soil with rock on slopes and turf (0x007F7EA0, 0x007F8390, 0x007F8850).
void GroundTileBuilder::AddWholeParts(float size, GroundPart::Pass pass, bool blended, GroundTile* tile)
{
    for (size_t c = 0; c < m_work.size(); ++c)
    {
        const Point& p = m_points[c];
        const float rock = RockShare(p.normal.y);
        const float turf = Clamp01(TurfShare(p) + (pass == GroundPart::kFar ? 0.0f : 0.75f));
        m_work[c].weight1 = static_cast<uint8_t>(FloorToInt(rock * 255.0f));
        m_work[c].weight2 = static_cast<uint8_t>(FloorToInt(Clamp01(turf - rock) * 255.0f));
    }
    constexpr int32_t kTriangles = kTileCells * kTileCells * 2;
    bool done[kTriangles] = {};
    for (int32_t left = kTriangles; left > 0;)
    {
        GroundPart part;
        part.layer[0] = kSoilBitmap;
        part.layer[1] = kRockBitmap;
        part.layer[2] = kTurfBitmap;
        part.pass = pass;
        part.blended = blended;
        bool first = true;
        m_corners.clear();
        for (int32_t t = 0; t < kTriangles; ++t)
        {
            if (done[t])
                continue;
            uint16_t corners[3];
            CellCorners((t / 2) % kTileCells, (t / 2) / kTileCells, t & 1, corners);
            const uint16_t decal = pass == GroundPart::kFar ? kNoDecal : DecalOf(corners);
            if (first)
                part.decal = decal;
            else if (decal != part.decal)
                continue;
            first = false;
            done[t] = true;
            --left;
            m_corners.insert(m_corners.end(), corners, corners + 3);
        }
        AddPart(part, pass == GroundPart::kFar ? kFarUv : kBaseUv, size, tile);
    }
}

void GroundTileBuilder::BuildPieces(GroundTile* tile) const
{
    constexpr int32_t kCells = kBlockCells / kBlockPieces;
    for (int32_t n = 0; n < static_cast<int32_t>(kBlockCount); ++n)
    {
        const float base = tile->blockMinY[n], range = tile->blockMaxY[n] - base, scale = range > 0.0f ? 255.0f / range : 0.0f;
        for (int32_t k = 0; k < kBlockPieces * kBlockPieces; ++k)
        {
            const int32_t j0 = n / kTileBlocks * kBlockCells + k / kBlockPieces * kCells, i0 = n % kTileBlocks * kBlockCells + k % kBlockPieces * kCells;
            float lo = 1e9f, hi = -1e9f;
            for (int32_t j = j0; j <= j0 + kCells; ++j)
                for (int32_t i = i0; i <= i0 + kCells; ++i)
                {
                    const Work& w = m_work[static_cast<size_t>(j * kTileSide + i)];
                    lo = std::min(lo, std::min(w.pos[0][1], w.pos[1][1]));
                    hi = std::max(hi, std::max(w.pos[0][1], w.pos[1][1]));
                }
            // A 500th of a step more, for the rounding of the floats here and in GroundHorizon
            tile->pieces[n].low[k] = static_cast<uint8_t>(std::max(std::floor((lo - base) * scale - 0.002f), 0.0f));
            tile->pieces[n].high[k] = static_cast<uint8_t>(std::min(std::ceil((hi - base) * scale + 0.002f), 255.0f));
        }
    }
}

void GroundTileBuilder::BuildLake(GroundTile* tile) const
{
    constexpr int32_t kSide = kBlockCells + 1;
    for (int32_t n = 0; n < static_cast<int32_t>(kBlockCount); ++n)
    {
        BlockLake& b = tile->lake[n];
        b = BlockLake();
        for (int32_t k = 0; k < kSide * kSide; ++k)
        {
            const size_t at = static_cast<size_t>((n / kTileBlocks * kBlockCells + k / kSide) * kTileSide + n % kTileBlocks * kBlockCells + k % kSide);
            if (m_points[at].lake != kNoWater)
            {
                b.wet |= 1ull << k;
                b.level = std::min(b.level, m_points[at].lake);
            }
            else
                b.dry = std::min(b.dry, std::min(m_work[at].pos[0][1], m_work[at].pos[1][1]));
        }
    }
}

void GroundTileBuilder::Build(const TileKey& key, GroundTile* tile)
{
    const float size = key.Size();
    tile->key = key;
    tile->vertices.clear();
    tile->indices.clear();
    tile->edges.clear();
    tile->parts.clear();
    BuildPoints(key);
    BuildWork(key);
    for (int32_t n = 0; n < static_cast<int32_t>(kBlockCount); ++n)
    {
        float lo = 1e9f, hi = -1e9f;
        for (int32_t j = 0; j <= kBlockCells; ++j)
        {
            for (int32_t i = 0; i <= kBlockCells; ++i)
            {
                const Work& w = m_work[static_cast<size_t>((n / kTileBlocks * kBlockCells + j) * kTileSide +
                                                           n % kTileBlocks * kBlockCells + i)];
                lo = std::min(lo, std::min(w.pos[0][1], w.pos[1][1]));
                hi = std::max(hi, std::max(w.pos[0][1], w.pos[1][1]));
            }
        }
        tile->blockMinY[n] = lo;
        tile->blockMaxY[n] = hi;
    }
    BuildPieces(tile);
    BuildLake(tile);
    static_assert(kBlockCount <= 32u, "steep");
    tile->steep = SteepTile(key.level, m_coarseSplit) ? SteepBlocks() : 0u;
    if (size <= 60.0f)
    {
        if (size > 30.0f)
            AddWholeParts(size, GroundPart::kBase, false, tile);
        AddNearParts(size, 0xFFFFFFFFu, tile);
    }
    else if (size <= 240.0f)
    {
        AddWholeParts(size, GroundPart::kBase, false, tile);
        if (tile->steep != 0u)
            AddNearParts(size, tile->steep, tile);
    }
    else
    {
        AddWholeParts(size, GroundPart::kFar, false, tile);
        if (size <= 480.0f)
            AddWholeParts(size, GroundPart::kBase, true, tile);
    }
}

} // namespace retail_ground
} // namespace fuelgx
