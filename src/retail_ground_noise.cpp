#include "retail_ground_noise.h"

#include <algorithm>

namespace fuelgx
{
namespace retail_ground
{

void GroundPlasma::Init(const GroundPlasmaDef& def, const uint8_t* permutation256)
{
    m_perm = permutation256;
    m_octaves = def.octaves;
    m_seed = def.seed;
    m_invFine = static_cast<float>(1 << def.octaves) / def.cellSize;
    m_hashX = (1u << (13u - def.octaves)) * 0xC5Bu;
    m_hashZ = (1u << (13u - def.octaves)) * 0xA31u;
    float r = 1.0f;
    for (int32_t k = 0; k <= m_octaves; ++k, r *= 0.5f)
    {
        const float f = (r * 0.0005f + 1.0f) * r * def.amplitude;
        const float slope = def.baseSlope - def.base;
        m_levels[k] = {f * slope / 255.0f, f * def.base / 255.0f, 1.414214f * f * slope / 255.0f,
                       1.414214f * f * def.base * 4.0f / 255.0f};
    }
    for (Leaf& leaf : m_leaves)
        leaf = Leaf();
}

void GroundPlasma::BuildLeaf(int32_t ix, int32_t iz, Leaf* leaf) const
{
    const uint8_t* perm = m_perm;
    const uint32_t rx = static_cast<uint32_t>(ix >> m_octaves);
    const uint32_t rz = static_cast<uint32_t>(iz >> m_octaves);
    const uint32_t h = (rx + static_cast<uint32_t>(m_seed)) * 0x41543u + rz * 0x47411u;
    constexpr float kByte = 1.0f / 255.0f;
    // Corners: 0 = (x0,z0), 1 = (x1,z0), 2 = (x1,z1), 3 = (x0,z1).
    float c0 = perm[(h >> 16) & 255u] * kByte;
    float c1 = perm[((h + 0x41543u) >> 16) & 255u] * kByte;
    float c2 = perm[((h + 0x88954u) >> 16) & 255u] * kByte;
    float c3 = perm[((h + 0x47411u) >> 16) & 255u] * kByte;
    uint32_t x0 = rx << m_octaves;
    uint32_t z0 = rz << m_octaves;
    for (int32_t k = 0; k < m_octaves; ++k)
    {
        const Level& lv = m_levels[k];
        const uint32_t half = 1u << (m_octaves - 1 - k);
        const uint32_t xm = x0 + half, zm = z0 + half;
        const auto hash = [&](uint32_t mx, uint32_t mz)
        { return static_cast<float>(perm[((mx * m_hashX + mz * m_hashZ) >> 8) & 255u]) - 127.5f; };
        const auto edge = [&](float a, float b, uint32_t mx, uint32_t mz)
        {
            const float avg = (a + b) * 0.5f;
            return avg + (lv.edgeA * avg + std::fabs(a - b) * (0.5f / 255.0f) + lv.edgeB) * hash(mx, mz);
        };
        const float sum = c0 + c1 + c2 + c3;
        const float centre = (sum + (lv.centreA * sum + (std::fabs(c2 - c0) + std::fabs(c3 - c1)) * kByte +
                                     lv.centreB) * hash(xm, zm)) * 0.25f;
        const bool right = (static_cast<uint32_t>(ix) & half) != 0u;
        const bool low = (static_cast<uint32_t>(iz) & half) != 0u;
        const float side = right ? edge(c1, c2, x0 + 2u * half, zm) : edge(c0, c3, x0, zm);
        const float cap = low ? edge(c3, c2, xm, z0 + 2u * half) : edge(c0, c1, xm, z0);
        if (!right && !low)
        {
            c1 = cap;
            c2 = centre;
            c3 = side;
        }
        else if (right && !low)
        {
            c0 = cap;
            c2 = side;
            c3 = centre;
        }
        else if (right)
        {
            c0 = centre;
            c1 = side;
            c3 = cap;
        }
        else
        {
            c0 = side;
            c1 = centre;
            c2 = cap;
        }
        if (right)
            x0 = xm;
        if (low)
            z0 = zm;
    }
    leaf->ix = ix;
    leaf->iz = iz;
    leaf->c00 = c0;
    leaf->dx = c1 - c0;
    leaf->dz = c3 - c0;
    leaf->dxz = c2 - c1 - c3 + c0;
}

float GroundPlasma::Eval(float x, float z)
{
    const float u = x * m_invFine, v = z * m_invFine;
    const int32_t ix = FloorToInt(u), iz = FloorToInt(v);
    Leaf& leaf = m_leaves[(iz & kLeafMask) * (kLeafMask + 1) + (ix & kLeafMask)];
    if (leaf.ix != ix || leaf.iz != iz)
        BuildLeaf(ix, iz, &leaf);
    const float fx = u - static_cast<float>(ix), fz = v - static_cast<float>(iz);
    return leaf.c00 + leaf.dx * fx + (leaf.dz + leaf.dxz * fx) * fz;
}

void GroundMap::Init(const Format6ElevationGrid* grid, float scale)
{
    m_grid = (grid != nullptr && grid->IsValid() && grid->info.maxQuantValue > 0.0f) ? grid : nullptr;
    for (Cell& cell : m_cells)
        cell.ix = cell.iz = INT32_MIN;
    if (m_grid == nullptr)
        return;
    m_gridScale = static_cast<float>(grid->info.width) / 140000.0f;
    m_gridOffset = static_cast<float>(grid->info.width) * 0.5f;
    m_valueScale = scale / grid->info.maxQuantValue;
}

const GroundMap::Cell& GroundMap::Fetch(float x, float z, float* u, float* v)
{
    const float gx = x * m_gridScale + m_gridOffset, gz = z * m_gridScale + m_gridOffset;
    const int32_t ix = FloorToInt(gx), iz = FloorToInt(gz);
    *u = gx - static_cast<float>(ix);
    *v = gz - static_cast<float>(iz);
    Cell& cell = m_cells[(iz & kCellMask) * (kCellMask + 1) + (ix & kCellMask)];
    if (cell.ix == ix && cell.iz == iz)
        return cell;
    cell.ix = ix;
    cell.iz = iz;

    // Cells outside [1, size - 3] are mirrored back into the grid.
    const int32_t last = static_cast<int32_t>(m_grid->info.width) - 3;
    const auto texel = [last](int32_t base, int32_t offset)
    {
        if (base < 1)
            return std::clamp<int32_t>(3 - base - offset, 0, last + 2);
        if (base > last)
            return std::clamp<int32_t>(2 * last + 1 - base - offset, 0, last + 2);
        return base + offset;
    };
    // Beyond the borders in z the game copies the last value of a row over the others when it mirrors (0x0069CC00).
    const bool beyond = iz < 1 || iz > last;
    float rows[4][4]; // rows[j][power of u]
    for (int32_t j = 0; j < 4; ++j)
    {
        const uint32_t tz = static_cast<uint32_t>(texel(iz, j - 1));
        float p[4];
        for (int32_t i = 0; i < 4; ++i)
            p[i] = static_cast<float>(m_grid->SampleRawTexel(static_cast<uint32_t>(texel(ix, beyond ? 2 : i - 1)), tz));
        rows[j][0] = (p[0] + 4.0f * p[1] + p[2]) * (1.0f / 6.0f);
        rows[j][1] = (p[2] - p[0]) * 0.5f;
        rows[j][2] = (p[0] + p[2]) * 0.5f - p[1];
        rows[j][3] = (p[3] - p[0]) * (1.0f / 6.0f) + (p[1] - p[2]) * 0.5f;
    }
    for (int32_t r = 0; r < 4; ++r)
    {
        const float p0 = rows[0][r], p1 = rows[1][r], p2 = rows[2][r], p3 = rows[3][r];
        cell.c[r][0] = (p0 + 4.0f * p1 + p2) * (1.0f / 6.0f) * m_valueScale;
        cell.c[r][1] = (p2 - p0) * 0.5f * m_valueScale;
        cell.c[r][2] = ((p0 + p2) * 0.5f - p1) * m_valueScale;
        cell.c[r][3] = ((p3 - p0) * (1.0f / 6.0f) + (p1 - p2) * 0.5f) * m_valueScale;
    }
    return cell;
}

float GroundMap::Eval(float x, float z)
{
    if (m_grid == nullptr)
        return 0.0f;
    float u, v;
    const Cell& cell = Fetch(x, z, &u, &v);
    float r[4];
    for (int32_t i = 0; i < 4; ++i)
        r[i] = cell.c[i][0] + v * (cell.c[i][1] + v * (cell.c[i][2] + v * cell.c[i][3]));
    return r[0] + u * (r[1] + u * (r[2] + u * r[3]));
}

float GroundMap::EvalNormal(float x, float z, Vec3f* normal)
{
    if (m_grid == nullptr)
    {
        *normal = {0.0f, 1.0f, 0.0f};
        return 0.0f;
    }
    float u, v;
    const Cell& cell = Fetch(x, z, &u, &v);
    float r[4], d[4];
    for (int32_t i = 0; i < 4; ++i)
    {
        const float* c = cell.c[i];
        r[i] = c[0] + v * (c[1] + v * (c[2] + v * c[3]));
        d[i] = c[1] + v * (2.0f * c[2] + v * 3.0f * c[3]);
    }
    const float dhdu = r[1] + u * (2.0f * r[2] + u * 3.0f * r[3]);
    const float dhdv = d[0] + u * (d[1] + u * (d[2] + u * d[3]));
    const float ny = 1.0f / m_gridScale;
    const float inv = 1.0f / std::sqrt(dhdu * dhdu + ny * ny + dhdv * dhdv);
    *normal = {-dhdu * inv, ny * inv, -dhdv * inv};
    return r[0] + u * (r[1] + u * (r[2] + u * r[3]));
}

} // namespace retail_ground
} // namespace fuelgx
