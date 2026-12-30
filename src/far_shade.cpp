#include "fuelgx/far_shade.h"

#include <math.h>
#include <string.h>

#include <algorithm>

namespace fuelgx
{
namespace
{
// A point asks the map this far towards the light, at the height its ray has there: what stands nearer is left to the shadow map,
// and neither the slope a point lies on nor the wall it belongs to shades it.
constexpr float kAhead = 10.0f;
constexpr float kSoftness = 5.0f; // metres on level ground from full shade to full light
// The original fades its last slice out over the second half of 315 .. 1600 m of view depth (hlsl_shadow.h, ShadowAttenuation).
constexpr float kFadeBegin = 957.5f, kFadeEnd = 1600.0f;
// Above these climbs of the light (63 and 72 degrees) nothing but a cliff throws a shadow that reaches past the shadow map.
constexpr float kSteepBegin = 2.0f, kSteepEnd = 3.0f;
constexpr float kLeastTall = 5.0f, kLeastWide = 16.0f; // of an object
constexpr float kLeastWideCoarse = 64.0f;
constexpr float kOnGround = 3.0f;         // an object's part that begins higher than this above the ground hangs in the air
constexpr int32_t kLeastRun = 3;          // fine cells in a row: masts and pillars are no walls
constexpr float kHalf = 0.5f;
constexpr float kTreesBegin = 17.5f, kTreesEnd = 27.5f; // view depth: nearer trees are for the shadow map (`landnear`)
constexpr float kTreeRim = 0.5f; // metres at full height round a tree's top. Without it the shade is a sixth too small, for few tops stand on a node
constexpr float kLongestTreeShade = 600.0f;

// Light by view depth alone: from nothing at kFadeBegin (more with a high sun, all with a steep one) to all at kFadeEnd.
void Fading(float rise, float* slope, float* offset)
{
    const float steep = std::min(std::max((rise - kSteepBegin) / (kSteepEnd - kSteepBegin), 0.0f), 1.0f);
    *slope = (1.0f - steep) / (kFadeEnd - kFadeBegin);
    *offset = 1.0f - kFadeEnd * *slope;
}
float Mix(float a, float b, float t) { return a + (b - a) * t; }
float Clamp01(float v) { return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }
Vec3f Transform(const Mat4& m, const Vec3f& p)
{
    return {p.x * m.m[0] + p.y * m.m[4] + p.z * m.m[8] + m.m[12], p.x * m.m[1] + p.y * m.m[5] + p.z * m.m[9] + m.m[13],
            p.x * m.m[2] + p.y * m.m[6] + p.z * m.m[10] + m.m[14]};
}
constexpr uint8_t kCube[36] = {0, 1, 3, 0, 3, 2, 4, 6, 7, 4, 7, 5, 0, 4, 5, 0, 5, 1, 2, 3, 7, 2, 7, 6, 0, 2, 6, 0, 6, 4, 1, 5, 7, 1, 7, 3};
Vec3f CubeCorner(uint32_t i) { return {(i & 1u) ? kHalf : -kHalf, (i & 2u) ? kHalf : -kHalf, (i & 4u) ? kHalf : -kHalf}; }
} // namespace

bool ShadeMapUseless(float way, float lightCos, bool jumped)
{
    constexpr float kTwoDegrees = 1.0f - 6.0e-4f, kEightDegrees = 0.99027f;
    return jumped ? way > 256.0f || lightCos < kTwoDegrees : way > 768.0f || lightCos < kEightDegrees;
}

uint16_t ToHalf(float v)
{
    uint32_t bits;
    memcpy(&bits, &v, sizeof(bits));
    const uint32_t sign = (bits >> 16) & 0x8000u;
    const int32_t exponent = static_cast<int32_t>((bits >> 23) & 0xFFu) - 112;
    if (exponent <= 0)
        return static_cast<uint16_t>(sign); // below 6e-5: nothing here
    if (exponent >= 31)
        return static_cast<uint16_t>(sign | 0x7BFFu);
    const uint32_t rounded = (static_cast<uint32_t>(exponent) << 10 | ((bits >> 13) & 0x3FFu)) + ((bits >> 12) & 1u);
    return static_cast<uint16_t>(sign | std::min(rounded, 0x7BFFu));
}

float FromHalf(uint16_t h)
{
    const uint32_t exponent = (h >> 10) & 31u;
    const uint32_t bits = (h & 0x8000u) << 16 | (exponent ? (exponent + 112u) << 23 | (h & 0x3FFu) << 13 : 0u);
    float v;
    memcpy(&v, &bits, sizeof(v));
    return v;
}

bool ShadeMeshCounts(const Vec3f& low, const Vec3f& high)
{
    return high.y - low.y >= kLeastTall && std::max(high.x - low.x, high.z - low.z) >= kLeastWide;
}

FarShadeMap::FarShadeMap()
{
    for (int32_t l = 0; l < kLevels; ++l)
    {
        m_ground[l].assign(static_cast<size_t>(Side(l) * Side(l)), kNoShadeGround);
        m_ceiling[l] = m_ground[l];
    }
    m_span.resize(m_ground[0].size());
    m_woods = m_ground[0];
}

void FarShadeMap::Begin(const Vec3f& eye, const Vec3f& toLight)
{
    // Whole coarse cells: the nodes stay in their places from map to map.
    m_x = static_cast<int32_t>(floorf(eye.x / kShadeCoarseCell + 0.5f)) * kShadeCoarseCell;
    m_z = static_cast<int32_t>(floorf(eye.z / kShadeCoarseCell + 0.5f)) * kShadeCoarseCell;
    m_base = floorf(eye.y);
    const float level = sqrtf(toLight.x * toLight.x + toLight.z * toLight.z);
    m_dirX = level > 1.0e-4f ? toLight.x / level : 1.0f;
    m_dirZ = level > 1.0e-4f ? toLight.z / level : 0.0f;
    m_rise = std::min(toLight.y / std::max(level, 1.0e-4f), 100.0f);
}

// The corners in cells from the patch's first, heights in metres.
void FarShadeMap::AddTriangle(const Vec3f& a, const Vec3f& b, const Vec3f& c, Patch* patch)
{
    const float x[3] = {a.x, b.x, c.x}, z[3] = {a.z, b.z, c.z}, y[3] = {a.y, b.y, c.y};
    const float lowX = std::min(x[0], std::min(x[1], x[2])), highX = std::max(x[0], std::max(x[1], x[2]));
    const float lowZ = std::min(z[0], std::min(z[1], z[2])), highZ = std::max(z[0], std::max(z[1], z[2]));
    const float lastX = static_cast<float>(patch->width - 1), lastZ = static_cast<float>(patch->height - 1);
    if (!(highX >= -kHalf && highZ >= -kHalf && lowX <= lastX + kHalf && lowZ <= lastZ + kHalf))
        return;
    if (highX - lowX <= 1.0f && highZ - lowZ <= 1.0f)
    {
        // Nearly all of them: no larger than a cell, their corners say it all
        for (int32_t k = 0; k < 3; ++k)
        {
            const int32_t i = static_cast<int32_t>(x[k] + 1.5f) - 1, j = static_cast<int32_t>(z[k] + 1.5f) - 1;
            if (i < 0 || j < 0 || i >= patch->width || j >= patch->height)
                continue;
            Span& s = patch->cells[static_cast<size_t>(j * patch->width + i)];
            s.low = std::min(s.low, y[k]);
            s.high = std::max(s.high, y[k]);
        }
        return;
    }
    const float x0 = std::max(lowX - kHalf, 0.0f), x1 = std::min(highX + kHalf, lastX);
    const float z0 = std::max(lowZ - kHalf, 0.0f), z1 = std::min(highZ + kHalf, lastZ);
    const float area = (x[1] - x[0]) * (z[2] - z[0]) - (x[2] - x[0]) * (z[1] - z[0]);
    const float invArea = fabsf(area) > 1.0e-4f ? 1.0f / area : 0.0f;
    for (int32_t j = static_cast<int32_t>(ceilf(z0)); j <= static_cast<int32_t>(z1); ++j)
    {
        // What of the triangle lies within half a cell of this row: large ones would ask for the whole square otherwise
        float from = 1.0e9f, to = -1.0e9f;
        for (int32_t e = 0; e < 3; ++e)
        {
            const int32_t f = (e + 1) % 3;
            const float dz = z[f] - z[e], under = static_cast<float>(j) - 0.51f - z[e], over = under + 1.02f;
            float t0 = 0.0f, t1 = 1.0f;
            if (fabsf(dz) > 1.0e-6f)
            {
                t0 = std::max(t0, std::min(under / dz, over / dz));
                t1 = std::min(t1, std::max(under / dz, over / dz));
            }
            else if (under > 0.0f || over < 0.0f)
                continue;
            if (t0 > t1)
                continue;
            const float p = x[e] + t0 * (x[f] - x[e]), q = x[e] + t1 * (x[f] - x[e]);
            from = std::min(from, std::min(p, q));
            to = std::max(to, std::max(p, q));
        }
        const int32_t first = static_cast<int32_t>(ceilf(std::max(x0, from - 0.51f)));
        const int32_t end = static_cast<int32_t>(floorf(std::min(x1, to + 0.51f)));
        for (int32_t i = first; i <= end; ++i)
        {
            const float px = static_cast<float>(i), pz = static_cast<float>(j);
            float low = 1.0e9f, high = -1.0e9f;
            if (invArea != 0.0f)
            {
                const float u = ((px - x[0]) * (z[2] - z[0]) - (x[2] - x[0]) * (pz - z[0])) * invArea;
                const float v = ((x[1] - x[0]) * (pz - z[0]) - (px - x[0]) * (z[1] - z[0])) * invArea;
                if (u >= 0.0f && v >= 0.0f && u + v <= 1.0f)
                    low = high = y[0] + u * (y[1] - y[0]) + v * (y[2] - y[0]);
            }
            // Walls seen from above are lines: the edges within half a cell
            for (int32_t e = 0; e < 3; ++e)
            {
                const int32_t f = (e + 1) % 3;
                const float ex = x[f] - x[e], ez = z[f] - z[e], length = ex * ex + ez * ez;
                const float t = length > 1.0e-8f ? Clamp01(((px - x[e]) * ex + (pz - z[e]) * ez) / length) : 0.0f;
                const float dx = x[e] + t * ex - px, dz = z[e] + t * ez - pz;
                if (dx * dx + dz * dz > kHalf * kHalf + 1.0e-4f)
                    continue;
                const float at = Mix(y[e], y[f], t), other = length > 1.0e-8f ? at : y[f];
                low = std::min(low, std::min(at, other));
                high = std::max(high, std::max(at, other));
            }
            if (high < low)
                continue;
            Span& s = patch->cells[static_cast<size_t>(j * patch->width + i)];
            s.low = std::min(s.low, low);
            s.high = std::max(s.high, high);
        }
    }
}

void FarShadeMap::Fill(const ShadeMesh& mesh, int32_t level, Patch* patch)
{
    patch->cells.assign(static_cast<size_t>(patch->width) * static_cast<size_t>(patch->height), Span{1.0e9f, -1.0e9f});
    const float inv = 1.0f / static_cast<float>(Cell(level));
    const float ox = static_cast<float>(patch->x * Cell(level)), oz = static_cast<float>(patch->z * Cell(level));
    const uint32_t count = mesh.mesh ? static_cast<uint32_t>(mesh.mesh->points.size()) : 8u;
    m_points.resize(count);
    for (uint32_t i = 0; i < count; ++i)
    {
        const Vec3f p = Transform(mesh.world, mesh.mesh ? mesh.mesh->points[i] : CubeCorner(i));
        m_points[i] = {(p.x - ox) * inv, p.y, (p.z - oz) * inv};
    }
    if (mesh.mesh)
        for (size_t k = 0; k + 2u < mesh.mesh->indices.size(); k += 3u)
            AddTriangle(m_points[mesh.mesh->indices[k]], m_points[mesh.mesh->indices[k + 1u]], m_points[mesh.mesh->indices[k + 2u]], patch);
    else
        for (uint32_t k = 0; k < 36u; k += 3u)
            AddTriangle(m_points[kCube[k]], m_points[kCube[k + 1u]], m_points[kCube[k + 2u]], patch);
}

FarShadeMap::Known& FarShadeMap::Find(const ShadeMesh& mesh, size_t hint)
{
    const auto same = [&mesh](const Known& k) {
        return k.mesh.mesh == mesh.mesh && memcmp(&k.mesh.world, &mesh.world, sizeof(mesh.world)) == 0;
    };
    if (hint < m_known.size() && same(m_known[hint]))
        return m_known[hint];
    for (Known& k : m_known)
        if (same(k))
            return k;
    m_known.emplace_back();
    m_known.back().mesh = mesh;
    return m_known.back();
}

void FarShadeMap::AddMesh(Known* known, int32_t level)
{
    const ShadeMesh& mesh = known->mesh;
    const int32_t side = Side(level), cell = Cell(level);
    const float reach = static_cast<float>(side / 2 * cell);
    if (mesh.high.x < static_cast<float>(m_x) - reach || mesh.low.x > static_cast<float>(m_x) + reach ||
        mesh.high.z < static_cast<float>(m_z) - reach || mesh.low.z > static_cast<float>(m_z) + reach)
        return;
    if (level && std::max(mesh.high.x - mesh.low.x, mesh.high.z - mesh.low.z) < kLeastWideCoarse)
        return;
    const int32_t fromX = OriginX(level) / cell, fromZ = OriginZ(level) / cell; // whole cells, see Begin
    Patch square; // for one that is larger than the map: its part in it, new each time
    Patch* patch = &known->patch[level];
    if (!known->ready[level])
    {
        const auto below = [cell](float v) { return static_cast<int32_t>(floorf(v / static_cast<float>(cell))) - 1; };
        patch->x = below(mesh.low.x);
        patch->z = below(mesh.low.z);
        patch->width = below(mesh.high.x) + 4 - patch->x;
        patch->height = below(mesh.high.z) + 4 - patch->z;
        if (patch->width <= side && patch->height <= side)
            known->ready[level] = true;
        else
        {
            square.x = fromX;
            square.z = fromZ;
            square.width = square.height = side;
            patch = &square;
        }
        Fill(mesh, level, patch);
    }
    const int32_t dx = patch->x - fromX, dz = patch->z - fromZ;
    const int32_t i0 = std::max(-dx, 0), i1 = std::min(patch->width, side - dx);
    for (int32_t j = std::max(-dz, 0); j < std::min(patch->height, side - dz); ++j)
        for (int32_t i = i0; i < i1; ++i)
        {
            const Span& from = patch->cells[static_cast<size_t>(j * patch->width + i)];
            Span& to = m_span[static_cast<size_t>((j + dz) * side + i + dx)];
            to.low = std::min(to.low, from.low);
            to.high = std::max(to.high, from.high);
        }
}

// The spans of the objects become ground where they stand on it and belong to something wide.
void FarShadeMap::RaiseGround(int32_t level)
{
    const int32_t side = Side(level);
    float* ground = Heights(level);
    const auto tall = [&](int32_t i, int32_t j, float least) {
        if (i < 0 || j < 0 || i >= side || j >= side)
            return false;
        const size_t n = static_cast<size_t>(j * side + i);
        const Span& s = m_span[n];
        return s.high >= s.low && s.low <= ground[n] + kOnGround && s.high >= least;
    };
    // The heights are written after all cells are judged: `tall` looks at the ground.
    for (int32_t j = 0; j < side; ++j)
        for (int32_t i = 0; i < side; ++i)
        {
            Span& s = m_span[static_cast<size_t>(j * side + i)];
            const float own = ground[j * side + i];
            if (!(s.high > own + 2.0f) || !tall(i, j, s.high))
                continue;
            bool wide = level != 0;
            const float least = Mix(own, s.high, 0.6f);
            constexpr int32_t kWays[4][2] = {{1, 0}, {0, 1}, {1, 1}, {1, -1}};
            for (int32_t w = 0; w < 4 && !wide; ++w)
            {
                int32_t run = 1;
                for (int32_t sign = -1; sign <= 1; sign += 2)
                    for (int32_t k = 1; k < kLeastRun && tall(i + sign * k * kWays[w][0], j + sign * k * kWays[w][1], least); ++k)
                        ++run;
                wide = run >= kLeastRun;
            }
            if (wide)
                m_ceiling[level][static_cast<size_t>(j * side + i)] = s.high; // only as a note
        }
    for (int32_t n = 0; n < side * side; ++n)
        if (m_ceiling[level][static_cast<size_t>(n)] > ground[n])
        {
            ground[n] = m_ceiling[level][static_cast<size_t>(n)];
            ++m_raised;
        }
}

float FarShadeMap::CoarseAt(float x, float z) const
{
    constexpr float kMost = static_cast<float>(kShadeCoarseSide) - 1.001f;
    const float u = std::min(std::max((x - static_cast<float>(OriginX(1))) / kShadeCoarseCell, 0.0f), kMost);
    const float v = std::min(std::max((z - static_cast<float>(OriginZ(1))) / kShadeCoarseCell, 0.0f), kMost);
    const int32_t i = static_cast<int32_t>(u), j = static_cast<int32_t>(v);
    const float* c = m_ceiling[1].data() + j * kShadeCoarseSide + i;
    const float fu = u - static_cast<float>(i), fv = v - static_cast<float>(j);
    return Mix(Mix(c[0], c[1], fu), Mix(c[kShadeCoarseSide], c[kShadeCoarseSide + 1], fu), fv);
}

// ceiling(p) = max(ground, ceiling)(one cell towards the light) - what the light climbs on that way
void FarShadeMap::SweepLevel(int32_t level)
{
    const int32_t side = Side(level), cell = Cell(level);
    const float* ground = Heights(level);
    float* ceiling = m_ceiling[level].data();
    const bool alongX = fabsf(m_dirX) >= fabsf(m_dirZ);
    const float major = alongX ? m_dirX : m_dirZ, minor = alongX ? m_dirZ : m_dirX;
    const int32_t step = major >= 0.0f ? 1 : -1;
    const float shift = minor / fabsf(major); // cells sideways for each cell ahead
    const float drop = m_rise * static_cast<float>(cell) * sqrtf(1.0f + shift * shift);
    const int32_t across = alongX ? side : 1, ahead = alongX ? 1 : side; // index steps
    const int32_t whole = static_cast<int32_t>(floorf(shift));
    const float part = shift - static_cast<float>(whole);
    const float ox = static_cast<float>(OriginX(level)), oz = static_cast<float>(OriginZ(level));
    const auto outside = [&](int32_t m, int32_t n) {
        if (level)
            return ground[m * ahead + n * across] - drop;
        const float x = ox + static_cast<float>(cell * (alongX ? m : n)), z = oz + static_cast<float>(cell * (alongX ? n : m));
        return CoarseAt(x, z);
    };
    for (int32_t k = 0, m = step > 0 ? side - 1 : 0; k < side; ++k, m -= step)
    {
        float* out = ceiling + m * ahead;
        if (k == 0)
        {
            for (int32_t n = 0; n < side; ++n)
                out[n * across] = outside(m, n);
            continue;
        }
        const float* g = ground + (m + step) * ahead;
        const float* c = ceiling + (m + step) * ahead;
        for (int32_t n = 0; n < side; ++n)
        {
            const int32_t a = n + whole, b = a + 1;
            if (a < 0 || b >= side)
            {
                out[n * across] = outside(m, n);
                continue;
            }
            const float one = std::max(g[a * across], c[a * across]), two = std::max(g[b * across], c[b * across]);
            out[n * across] = Mix(one, two, part) - drop;
        }
    }
}

// Written straight into the map, for a sweep would wash out what is two cells wide. The height falls evenly to both sides and on under
// the ground, so that what the shader reads between two cells is right at the rim too.
void FarShadeMap::AddTree(const ShadeTree& tree)
{
    constexpr float kCell = static_cast<float>(kShadeFineCell), kReach = 1.5f * kCell; // past the rim: all four texels of a point
    if (!(tree.radius > 0.0f && tree.height > 0.0f))
        return;
    const float x = (tree.foot.x - static_cast<float>(OriginX(0))) / kCell, z = (tree.foot.z - static_cast<float>(OriginZ(0))) / kCell;
    const float wide = tree.radius + kTreeRim + kReach, steep = tree.height / tree.radius;
    const float length = std::min(tree.height / std::max(m_rise, 0.05f) + kReach, kLongestTreeShade);
    // Row by row across the axis that the shade follows more closely
    const bool alongX = fabsf(m_dirX) >= fabsf(m_dirZ);
    const float major = -(alongX ? m_dirX : m_dirZ), minor = -(alongX ? m_dirZ : m_dirX); // away from the light
    const float from = alongX ? x : z, side = alongX ? z : x;
    const int32_t step = major > 0.0f ? 1 : -1, ahead = alongX ? 1 : kShadeFineSide, across = alongX ? kShadeFineSide : 1;
    const float slant = minor / fabsf(major), half = wide / (kCell * fabsf(major)); // cells
    const int32_t first = static_cast<int32_t>(floorf(from)) - step * 2, count = static_cast<int32_t>(length * fabsf(major) / kCell) + 5;
    bool in = false;
    for (int32_t k = 0, m = first; k < count; ++k, m += step)
    {
        if (m < 0 || m >= kShadeFineSide)
            continue;
        const float rows = (static_cast<float>(m) - from) * static_cast<float>(step), middle = side + rows * slant;
        const int32_t n0 = std::max(static_cast<int32_t>(ceilf(middle - half)), 0);
        const int32_t n1 = std::min(static_cast<int32_t>(floorf(middle + half)), kShadeFineSide - 1);
        bool above = rows <= 2.0f;
        for (int32_t n = n0; n <= n1; ++n)
        {
            const float p = rows * kCell, q = (static_cast<float>(n) - side) * kCell;
            const float along = p * fabsf(major) + q * minor, beside = fabsf(q * fabsf(major) - p * minor);
            const float lower = std::max(beside - kTreeRim, 0.0f) * steep + (along >= 0.0f ? along * m_rise : std::max(-along - kTreeRim, 0.0f) * steep);
            const float top = tree.foot.y + tree.height - lower;
            const size_t at = static_cast<size_t>(m * ahead + n * across);
            m_woods[at] = std::max(m_woods[at], top);
            above = above || top > m_ground[0][at];
            in = true;
        }
        if (!above)
            break; // it has gone into the ground
    }
    m_trees += in;
}

void FarShadeMap::Sweep(const std::vector<ShadeMesh>& meshes, const std::vector<ShadeTree>& trees)
{
    m_raised = m_trees = 0u;
    for (Known& k : m_known)
        k.used = false;
    for (size_t i = 0; i < meshes.size(); ++i)
        Find(meshes[i], i).used = true;
    m_known.erase(std::remove_if(m_known.begin(), m_known.end(), [](const Known& k) { return !k.used; }), m_known.end());
    for (int32_t level = kLevels - 1; level >= 0; --level)
    {
        std::fill(m_ceiling[level].begin(), m_ceiling[level].end(), kNoShadeGround);
        std::fill(m_span.begin(), m_span.end(), Span{1.0e9f, -1.0e9f});
        for (Known& k : m_known)
            AddMesh(&k, level);
        RaiseGround(level);
        SweepLevel(level);
    }
    std::fill(m_woods.begin(), m_woods.end(), kNoShadeGround);
    for (const ShadeTree& t : trees)
        AddTree(t);
}

void FarShadeMap::Finish(FarShade* out) const
{
    out->x = m_x;
    out->z = m_z;
    out->base = m_base;
    out->dirX = m_dirX;
    out->dirZ = m_dirZ;
    out->rise = m_rise;
    out->texels.resize(static_cast<size_t>(kShadeTexWidth * kShadeTexHeight * kShadeTexChannels));
    uint16_t* to = out->texels.data();
    out->soft = 1.0f / (kSoftness * m_rise);
    const auto texel = [&](float v) { return ToHalf(std::min(std::max(v - m_base, -4000.0f), 4000.0f) * out->soft); };
    const uint16_t none = texel(kNoShadeGround);
    for (size_t n = 0; n < m_woods.size(); ++n)
    {
        *to++ = texel(m_ceiling[0][n]);
        *to++ = m_woods[n] > kNoShadeGround ? texel(m_woods[n]) : none;
    }
    out->ready = true;
}

float FarShade::Lit(const Vec3f& p, float viewDepth) const
{
    if (!ready || rise >= kSteepEnd || viewDepth >= kFadeEnd)
        return 1.0f;
    const auto place = [](float at) { return std::min(std::max(at / kShadeFineCell + kShadeFineSide / 2, 0.0f), kShadeFineSide - 1.001f); };
    const float u = place(p.x + kAhead * dirX - static_cast<float>(x)), v = place(p.z + kAhead * dirZ - static_cast<float>(z));
    const uint16_t* from = texels.data();
    const int32_t i = static_cast<int32_t>(u), j = static_cast<int32_t>(v);
    from += (j * kShadeTexWidth + i) * kShadeTexChannels;
    const float fu = u - static_cast<float>(i);
    const float fv = v - static_cast<float>(j), height = (p.y + kAhead * rise - base) * soft;
    const auto over = [&](int32_t channel) {
        const uint16_t *near = from + channel, *next = near + kShadeTexWidth * kShadeTexChannels;
        return height - Mix(Mix(FromHalf(near[0]), FromHalf(near[kShadeTexChannels]), fu),
                            Mix(FromHalf(next[0]), FromHalf(next[kShadeTexChannels]), fu), fv);
    };
    const float trees = std::max(over(1), (kTreesEnd - viewDepth) / (kTreesEnd - kTreesBegin));
    float slope, offset;
    Fading(rise, &slope, &offset);
    return Clamp01(std::max(std::min(over(0), trees), viewDepth * slope + offset));
}

void FarShade::NoShade(float out[kShadeRows][4])
{
    memset(out, 0, kShadeRows * 4u * sizeof(float));
    out[3][3] = 1.0f;
}

void FarShade::VertexConstants(const Mat4& cameraWorld, const Mat4& p, bool flipY, float out[kShadeRows][4]) const
{
    if (!ready || rise >= kSteepEnd)
    {
        NoShade(out);
        return;
    }
    // View space from the position output: x = clip.x * a + w * c, y = clip.y * b + w * d, z = w
    const float a = 1.0f / p.m[0], b = (flipY ? -1.0f : 1.0f) / p.m[5], c = -p.m[8] / p.m[0], d = -p.m[9] / p.m[5];
    const float* m = cameraWorld.m;
    constexpr float kWidth = static_cast<float>(kShadeFineSide * kShadeFineCell);
    // Texel n has its middle at n + 0.5: half a cell more
    const float at[3] = {m[12] + kAhead * dirX - static_cast<float>(x) + 0.5f * (kWidth + kShadeFineCell),
                         m[14] + kAhead * dirZ - static_cast<float>(z) + 0.5f * (kWidth + kShadeFineCell), m[13] + kAhead * rise - base};
    const int32_t axis[3] = {0, 2, 1};
    for (int32_t r = 0; r < 3; ++r)
    {
        const float right = m[axis[r]], up = m[4 + axis[r]], forward = m[8 + axis[r]], s = r < 2 ? 1.0f / kWidth : soft;
        out[0][r] = right * a * s;
        out[1][r] = up * b * s;
        out[2][r] = (right * c + up * d + forward) * s;
        out[3][r] = at[r] * s;
    }
    float slope, offset;
    Fading(rise, &slope, &offset);
    out[0][3] = out[1][3] = 0.0f;
    out[2][3] = slope;
    out[3][3] = offset;
}
} // namespace fuelgx
