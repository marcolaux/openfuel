#include "retail_ground_field.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace fuelgx
{
namespace retail_ground
{
namespace
{

// Base shuffle the world seed is folded into (0x00A01220).
constexpr uint8_t kShuffle[256] = {
    232, 186, 227, 20, 79, 131, 160, 169, 200, 159, 29, 78, 179, 56, 69, 188,
    235, 185, 197, 83, 19, 211, 252, 101, 246, 133, 180, 191, 52, 53, 74, 153,
    173, 116, 86, 4, 77, 241, 37, 92, 149, 2, 9, 38, 24, 213, 6, 249,
    31, 99, 127, 204, 72, 48, 154, 12, 50, 194, 73, 158, 192, 250, 222, 138,
    245, 115, 33, 66, 7, 183, 25, 95, 230, 109, 155, 189, 13, 84, 137, 64,
    206, 236, 172, 35, 164, 41, 27, 54, 135, 226, 129, 208, 220, 1, 15, 42,
    231, 111, 110, 162, 198, 112, 119, 148, 240, 10, 47, 146, 147, 150, 123, 167,
    178, 39, 228, 243, 97, 156, 96, 203, 40, 132, 142, 68, 36, 136, 71, 125,
    144, 145, 28, 105, 57, 60, 165, 215, 23, 121, 65, 94, 80, 21, 126, 247,
    59, 85, 8, 218, 244, 193, 221, 161, 171, 107, 75, 108, 229, 103, 18, 93,
    234, 61, 81, 163, 212, 237, 181, 196, 255, 87, 117, 253, 91, 76, 128, 170,
    82, 225, 14, 143, 55, 205, 30, 175, 199, 11, 26, 176, 217, 130, 242, 70,
    124, 22, 44, 98, 100, 168, 174, 45, 239, 166, 5, 58, 118, 209, 32, 190,
    182, 62, 177, 224, 114, 157, 184, 216, 106, 195, 102, 140, 63, 152, 17, 67,
    89, 120, 210, 214, 207, 219, 248, 251, 223, 34, 122, 90, 254, 202, 46, 134,
    233, 51, 113, 141, 88, 104, 139, 187, 238, 16, 49, 201, 3, 43, 151, 0,
};

// Order of GroundField::Noise. {octaves, cell size, seed (retail: 262897 * constant), base, base + slope, amplitude}
// 0x006485C0, 0x006AD810, 0x007A32D0, 0x007A0B20.
constexpr GroundPlasmaDef kPlasmaDefs[GroundField::kNoiseCount] = {
    {3, 15.0f, 2977045, 0.025f, 0.15f, 0.5f},
    {1, 4.7f, 2714148, 0.025f, 0.15f, 0.5f},
    {2, 6.13931f, 10351776, 0.3f, 0.5f, 0.5f},
    {2, 200.0f, 7143750, 0.3f, 0.3f, 5.0f},
    {1, 10.0f, 9246927, 0.3f, 0.3f, 5.0f},
    {2, 4.0f, 9246927, 0.3f, 0.3f, 5.0f},
    {1, 10.0f, 6611517, 0.3f, 0.3f, 5.0f},
    {4, 50.0f, 7731768, 0.3f, 0.3f, 5.0f},
    {2, 30.0f, 11338678, 0.6f, 0.6f, 0.5f},
    {3, 100.0f, 10760305, 0.6f, 0.6f, 0.5f},
    {4, 3000.0f, 2536428, 0.025f, 0.15f, 0.5f},
    {1, 100.0f, 17706016, 0.3f, 0.3f, 5.0f},
    {1, 100.0f, 17126490, 0.3f, 0.3f, 5.0f},
    {1, 100.0f, 11148796, 0.3f, 0.3f, 5.0f},
    {1, 100.0f, 13799174, 0.3f, 0.3f, 5.0f},
    {3, 500.0f, 11345236, 0.025f, 0.15f, 0.5f},
    {5, 20000.0f, 11747702, 0.025f, 0.15f, 0.5f},
    {6, 20333.0f, 24481908, 0.025f, 0.15f, 0.5f},
    {3, 100.0f, 4725663, 0.025f, 0.15f, 0.5f},
    {2, 0.66f, 13967648, 0.6f, 0.6f, 0.5f},
    {2, 10.0f, 8709708, 0.6f, 0.6f, 0.5f},
    {1, 3.0f, 10812884, 0.6f, 0.6f, 0.5f},
    {5, 5000.0f, 10810649, 0.025f, 0.15f, 0.5f},
    {6, 20000.0f, 25236096, 0.3f, 0.3f, 5.0f},
    {4, 2000.0f, 10369270, 0.3f, 0.3f, 0.5f},
    {5, 500.0f, 20885150, 0.3f, 0.3f, 0.5f},
    {2, 15.0f, 19499682, 0.3f, 0.3f, 0.5f},
    {5, 100.0f, 6688712, 0.3f, 0.3f, 2.0f},
    {5, 50.0f, 7477403, 0.3f, 0.3f, 2.0f},
};

// Binary slots (value range 0..1 unless noted).
constexpr uint32_t kMapSites = 8, kMapCliff = 10, kMapCliffTint = 11, kMapMesa = 12, kMapPlain = 18;

float ReadF32(const uint8_t* p)
{
    float v;
    std::memcpy(&v, p, 4);
    return v;
}

void BuildPermutation(uint32_t seed, uint8_t* out)
{
    bool used[256] = {};
    for (uint32_t i = 0; i < 256u; ++i)
    {
        uint32_t k = kShuffle[(i + seed) & 255u];
        k = kShuffle[(k + i + (seed >> 8)) & 255u];
        k = kShuffle[(k + i + (seed >> 16)) & 255u];
        k = (k + i + (seed >> 24)) & 255u;
        while (used[k])
            k = (k + 1u) & 255u;
        used[k] = true;
        out[i] = kShuffle[k];
    }
}

template <typename Segment>
void InitLine(Segment* s, float x0, float z0, float x1, float z1)
{
    s->x0 = x0;
    s->z0 = z0;
    s->x1 = x1;
    s->z1 = z1;
    const float dx = x1 - x0, dz = z1 - z0;
    s->length = std::sqrt(dx * dx + dz * dz);
    const float inv = s->length > 0.0f ? 1.0f / s->length : 0.0f;
    s->dirX = dx * inv;
    s->dirZ = dz * inv;
    s->perpOffset = s->dirZ * x0 - s->dirX * z0;
    s->alongOffset = (s->dirX * x0 + s->dirZ * z0) * inv;
}

template <typename Segment>
float LineDistance(const Segment& s, float x, float z)
{
    const float t = (s.length > 0.0f ? (s.dirX * x + s.dirZ * z) / s.length : 0.0f) - s.alongOffset;
    if (t > 0.0f && t <= 1.0f)
        return std::fabs(s.dirZ * x - s.dirX * z - s.perpOffset);
    const float dx = x - (t <= 0.0f ? s.x0 : s.x1), dz = z - (t <= 0.0f ? s.z0 : s.z1);
    return std::sqrt(dx * dx + dz * dz);
}

} // namespace

float SnowCover(float height, const Vec3f& n)
{
    float v = Clamp01(height - (2500.0f + n.z * 250.0f));
    v = Clamp01(v - (1.0f - n.y) * 2.0f);
    return SteepS(v);
}

float FlatPlace::Radius() const { return std::sqrt(halfU * halfU + halfV * halfV); }

namespace
{

constexpr float kBoundsStep = 160000.0f / 65520.0f;

// Retail keeps the bounds of everything carved into the ground as 16-bit steps of 2.44 m, rounded outwards
// (0x00659370); overlap tests see these.
bool BoundsOverlap(float minA, float maxA, float minB, float maxB)
{
    const auto step = [](float v) { return FloorToInt((v + 80000.0f) * 0.4095f); };
    return step(minA) <= step(maxB) + 1 && step(minB) <= step(maxA) + 1;
}

} // namespace

bool FlatPlace::BoxOverlaps(float px, float pz, float reach) const
{
    const float ex = std::fabs(ux) * halfU * halfU + std::fabs(vx) * halfV * halfV;
    const float ez = std::fabs(uz) * halfU * halfU + std::fabs(vz) * halfV * halfV;
    return BoundsOverlap(x - ex, x + ex, px - reach, px + reach) &&
           BoundsOverlap(z - ez, z + ez, pz - reach, pz + reach);
}

float FlatPlace::Inside(float px, float pz, float inset) const
{
    const float dx = px - x, dz = pz - z;
    const float a = dx * ux + dz * uz, b = dx * vx + dz * vz;
    if (!round)
    {
        const float da = std::max(0.0f, 1.0f - std::fabs(a)) * halfU;
        const float db = std::max(0.0f, 1.0f - std::fabs(b)) * halfV;
        float d = std::min(da, db);
        // Retail rounds only the two corners on one side.
        if (b < 0.0f)
            d -= std::max(0.0f, 15.0f - std::sqrt(da * da + db * db));
        return d - inset;
    }
    const float r = std::sqrt(a * a + b * b);
    if (r == 0.0f)
        return Radius();
    const float ea = a / r * halfU * halfU, eb = b / r * halfV * halfV;
    const float ex = ux * ea + vx * eb - dx, ez = uz * ea + vz * eb - dz;
    const float d = std::sqrt(ex * ex + ez * ez);
    return (r > 1.0f ? -d : d) - inset;
}

#ifdef __vita__
GroundLock::GroundLock() { sceKernelCreateLwMutex(&m_mutex, "fuelgx_ground", 0, 0, nullptr); }
GroundLock::~GroundLock() { sceKernelDeleteLwMutex(&m_mutex); }
void GroundLock::Lock() { sceKernelLockLwMutex(&m_mutex, 1, nullptr); }
void GroundLock::Unlock() { sceKernelUnlockLwMutex(&m_mutex, 1); }
#else
GroundLock::GroundLock() = default;
GroundLock::~GroundLock() = default;
void GroundLock::Lock() { m_mutex.lock(); }
void GroundLock::Unlock() { m_mutex.unlock(); }
#endif

void GroundWorld::InitLandscape(uint32_t noiseSeed, const uint8_t* records, size_t count,
                                const Format6ElevationGrid* grids, uint32_t gridCount)
{
    for (uint32_t i = 0; i < kGroundMapCount; ++i)
        maps[i] = i < gridCount ? grids[i] : Format6ElevationGrid();
    BuildPermutation(noiseSeed, permutation);
    flats.clear();
    flats.reserve(count);
    for (size_t i = 0; i < count; ++i)
    {
        const uint8_t* r = records + i * kFlatPlaceBytes;
        const auto f = [r](uint32_t o) { return ReadF32(r + o); };
        FlatPlace p = {};
        p.x = f(0x34);
        p.y = f(0x38);
        p.z = f(0x3C);
        // Rows of the placement matrix; the flat extents are half the row lengths.
        const auto axis = [&](uint32_t o, float* ax, float* az, float* half)
        {
            const float len2 = f(o) * f(o) + f(o + 4u) * f(o + 4u) + f(o + 8u) * f(o + 8u);
            const float flat2 = f(o) * f(o) + f(o + 8u) * f(o + 8u);
            const float k = 2.0f / len2 * std::sqrt(len2 / flat2);
            *ax = f(o) * k;
            *az = f(o + 8u) * k;
            *half = 1.0f / std::sqrt(*ax * *ax + *az * *az);
        };
        axis(0x24u, &p.ux, &p.uz, &p.halfU);
        axis(0x04u, &p.vx, &p.vz, &p.halfV);
        const float up = 1.0f / std::sqrt(f(0x14) * f(0x14) + f(0x18) * f(0x18) + f(0x1C) * f(0x1C));
        p.slopeX = f(0x14) * up;
        p.slopeZ = f(0x1C) * up;
        p.mapScale = f(0x44);
        p.mapOffset = f(0x48);
        p.edgeInv = 1.0f / std::max(f(0x4C), 0.1f);
        p.strength = f(0x50);
        p.extra[0] = f(0x54);
        p.extra[1] = f(0x58);
        p.extra[2] = f(0x60);
        p.extra[3] = f(0x5C);
        p.stony = 0.0f;
        p.mapSlot = static_cast<int16_t>(r[0x78] | (r[0x79] << 8));
        p.kind = std::min<uint8_t>(r[0x7C], 6u);
        p.priority = r[0x7D];
        p.flagA4 = r[0x7E];
        p.potholes = r[0x7F] != 0u;
        p.flagA7 = r[0x80];
        p.late = r[0x81] != 0u;
        p.round = r[0x82] != 0u;
        flats.push_back(p);
    }
    BuildLakes();
}

bool GroundWorld::FormsLoaded(float x, float z) const
{
    const int32_t cx = FloorToInt(x / kFormCellMetres), cz = FloorToInt(z / kFormCellMetres);
    return places.Find(cx, cz) != nullptr && corridors.Find(cx, cz) != nullptr;
}

std::shared_ptr<const RoadPath> GroundWorld::FindPath(uint32_t line) const
{
    m_pathLock.Lock();
    const auto it = m_paths.find(line);
    std::shared_ptr<const RoadPath> path = it != m_paths.end() ? it->second.lock() : nullptr;
    m_pathLock.Unlock();
    return path;
}

void GroundWorld::StorePath(uint32_t line, const std::shared_ptr<const RoadPath>& path) const
{
    m_pathLock.Lock();
    if (m_paths.size() >= 1024u)
        for (auto it = m_paths.begin(); it != m_paths.end();)
            it = it->second.expired() ? m_paths.erase(it) : std::next(it);
    m_paths[line] = path;
    m_pathLock.Unlock();
}

GroundField::GroundField(const GroundWorld* world) : m_world(world)
{
    for (uint32_t i = 0; i < kGroundMapCount; ++i)
        m_maps[i].Init(&world->maps[i], i == 0u ? kHeightRange : 1.0f);
    m_plasma.resize(kNoiseCount);
    for (uint32_t i = 0; i < kNoiseCount; ++i)
        m_plasma[i].Init(kPlasmaDefs[i], world->permutation);
    m_cliffCache.resize(static_cast<size_t>(kCliffCacheMask + 1) * (kCliffCacheMask + 1));
}

// Stepped cliffs (0x007A4C20).
float GroundField::CliffExact(float x, float z, const Vec3f& normal, float* mask)
{
    const float map = Map(kMapCliff, x, z);
    float height = 0.0f;
    const float region = Clamp01(Plasma(kCliffMask, x, z) + map);
    if (region > 0.5f)
    {
        const float step = Plasma(kCliffStep, x, z) * Clamp01((region - 0.5f) * 2.0f) + map;
        if (step > 0.5f)
        {
            const float ridge = Clamp01((Plasma(kCliffRidge, x, z) - 0.67f) * 3.0f);
            height = EaseOut4(ridge) * 20.0f * Clamp01((step - 0.5f) * 2.0f);
        }
    }
    const float slope = Clamp01((0.97f - normal.y) * 20.0f);
    const float edge = map * 10.0f + slope * 3.0f;
    if (edge > 0.01f)
    {
        const float k = map * 0.75f + 0.25f;
        height += SmoothS(Clamp01((Plasma(kCliffEdge, x, z) - (1.0f - k)) / k)) * edge;
    }
    *mask = Clamp01(Clamp01(height) * slope + Map(kMapCliffTint, x, z) + map);
    return height;
}

const GroundField::CliffSample& GroundField::CliffLattice(int32_t ix, int32_t iz)
{
    CliffSample& s = m_cliffCache[static_cast<size_t>((iz & kCliffCacheMask) * (kCliffCacheMask + 1) +
                                                      (ix & kCliffCacheMask))];
    if (s.ix != ix || s.iz != iz)
    {
        s.ix = ix;
        s.iz = iz;
        const float x = static_cast<float>(ix) * 2.0f, z = static_cast<float>(iz) * 2.0f;
        Vec3f n;
        MapHeight(x, z, &n);
        s.height = CliffExact(x, z, n, &s.mask);
    }
    return s;
}

// Within 128 m of the camera retail interpolates the cliffs on a 2 m lattice (0x007A69B0). The surface always
// uses the lattice: tiles with a 1 m grid only exist near the camera, coarser ones sample its points.
float GroundField::Cliff(float x, float z, float* mask)
{
    const float u = x * 0.5f, v = z * 0.5f;
    const int32_t ix = FloorToInt(u), iz = FloorToInt(v);
    const float fx = u - static_cast<float>(ix), fz = v - static_cast<float>(iz);
    const CliffSample a = CliffLattice(ix, iz);
    if (fx == 0.0f && fz == 0.0f)
    {
        *mask = a.mask;
        return a.height;
    }
    const CliffSample b = CliffLattice(ix + 1, iz);
    const CliffSample c = CliffLattice(ix, iz + 1);
    const CliffSample d = CliffLattice(ix + 1, iz + 1);
    *mask = Lerp(Lerp(a.mask, b.mask, fx), Lerp(c.mask, d.mask, fx), fz);
    return Lerp(Lerp(a.height, b.height, fx), Lerp(c.height, d.height, fx), fz);
}

// Wind-shaped ridges (0x007A0C80).
float GroundField::Dunes(float x, float z, float offset, float amplitude)
{
    const float swayX = std::sin(x * 0.002f) * 3.0f, swayZ = std::sin(z * 0.002f) * 3.0f;
    const float p = 0.707f * x + 0.707f * z, q = 0.707f * x - 0.707f * z;
    float noise = 0.0f;
    bool haveNoise = false;
    const auto ridge = [&](float qScale, float pScale)
    {
        const float s = (std::sin(q * qScale + swayX) + 1.0f) * 0.5f;
        const float phase = p * pScale + s * 0.75f + swayZ;
        const float twice = std::sin(phase + phase);
        float h = ((1.0f - std::fabs(std::sin(phase))) - twice * 0.33f) * s;
        if (twice > 0.0f)
        {
            if (!haveNoise)
                noise = SmoothS(Plasma(kDune100, x, z)) * 0.15f;
            haveNoise = true;
            h -= noise * twice;
        }
        return h;
    };
    const float small = ridge(0.03517f, 0.01713f) * 15.0f;
    const float large = ridge(0.02273f, 0.00975f) * 25.0f;
    const float ripple = std::sin(z * 0.05f) * std::sin(x * 0.05f) * 2.0f;
    const float cut = Clamp01((Plasma(kDune50, x, z) - 0.9f) * 8.0f) * 0.33f;
    return ((ripple + std::max(large, small)) - cut + 13.0f) * (1.0f / 38.0f) * amplitude + offset;
}

// Level the mesa and dune fields raise the ground to (0x007A2310).
float GroundField::MesaLevel(float x, float z, float mapHeight, float* map)
{
    const float m = Map(kMapMesa, x, z);
    *map = m;
    if (m < 0.1f)
        return mapHeight - 100.0f;
    if (m < 0.2f)
        return SmoothS((m - 0.1f) * 10.0f) * 110.0f - 100.0f + mapHeight;
    if (m < 0.5f)
        return Dunes(x * 4.0f, z * 4.0f, 10.0f, SmoothS((m - 0.2f) * 3.333333f) * 10.0f) + mapHeight;
    if (m < 0.75f)
    {
        const float s = SmoothS((m - 0.5f) * 4.0f);
        return Dunes(x * 4.0f, z * 4.0f, 0.0f, 10.0f - s * 10.0f) +
               Dunes(x * 0.5f, z * 0.5f, 10.0f, s * 50.0f) + mapHeight;
    }
    return Dunes(x * 0.5f, z * 0.5f, 10.0f, (SmoothS((m - 0.75f) * 4.0f) + 1.0f) * 50.0f) + mapHeight;
}

float GroundField::DuneRise(const Vec3f& p)
{
    Vec3f normal;
    float map;
    const float bare = MapHeight(p.x, p.z, &normal), level = MesaLevel(p.x, p.z, bare, &map);
    return map < 0.1f || level + 1.0f < p.y ? 0.0f : level - bare;
}

float GroundField::BaseHeight(float x, float z, bool latticeCliffs, GroundPoint* point)
{
    point->x = x;
    point->z = z;
    point->mapHeight = MapHeight(x, z, &point->mapNormal);
    const float steep = 0.9f - point->mapNormal.y;
    float h = point->mapHeight;
    point->noise15 = Plasma(kHills15, x, z);
    h += (SmoothS(point->noise15) - 0.5f) * (Clamp01(steep * 2.0f) + 0.1f) * 8.0f;
    point->noise4 = Plasma(kHills4, x, z);
    h += (SmoothS(point->noise4) - 0.5f) * (Clamp01(steep * 5.0f) + 0.1f) * 3.0f;
    h += latticeCliffs ? Cliff(x, z, &point->cliff) : CliffExact(x, z, point->mapNormal, &point->cliff);
    point->mesaHeight = MesaLevel(x, z, point->mapHeight, &point->mesaMap);
    h = std::max(h, point->mesaHeight);
    point->flatten = Clamp01(Map(kMapPlain, x, z));
    return Lerp(h, point->mapHeight, point->flatten);
}

float GroundField::BaseHeight(float x, float z)
{
    GroundPoint point;
    return BaseHeight(x, z, false, &point);
}

float GroundField::Potholes(float x, float z)
{
    return EaseOut2(Clamp01((Plasma(kMat10b, x, z) - 1.1f) * 10.0f));
}

// Dry river beds (0x007A00E0).
bool GroundField::CarveGulches(const CorridorCell& cell, float x, float z, GroundPoint* point, float* height,
                               const GulchSegment** nearest)
{
    float nearestDistance = 1e8f;
    float deepest = 0.0f, levelSum = 0.0f, weightSum = 0.0f;
    bool haveNoise = false;
    float wander = 0.0f, bank = 0.0f, region = 0.0f, depth = 0.0f;
    for (const GulchSegment& g : cell.gulches)
    {
        const float d = LineDistance(g, x, z);
        if (d >= g.width)
            continue;
        if (!haveNoise)
        {
            haveNoise = true;
            depth = Plasma(kMat30, x, z);
            wander = Plasma(kMat50, x, z) * 0.66f + Plasma(kMat10a, x, z) * 0.34f;
            bank = Plasma(kMat100f, x, z);
            const float v = Plasma(kMat3000, x, z);
            region = SteepS(SteepS(std::fabs(v) * v));
        }
        const float young = Clamp01((7.0f - g.width) * 0.2f);
        const float wash = Clamp01(Clamp01(region - young + bank - wander) - Clamp01((wander - 0.66f) * 5.0f));
        const float w = 2.0f * wash - 1.0f, aw = std::fabs(w);
        const float steep = ((4.0f - aw) * w * w + (4.0f - aw * 6.0f)) * w * 0.5f + 0.5f;
        const float soft = 1.0f - steep;
        const float half = Clamp01(soft * 0.34f + (wander * 0.75f + 0.25f) * 0.66f) * g.width;
        if (half <= d)
            continue;
        const float t = 1.0f - d / half;
        const float cut = ((region - young) * 1.25f + 1.0f) *
                          (SmoothS(t) * 0.33f * soft + EaseOut4(t) * 0.66f * steep) * half * (depth * 0.25f + 0.75f);
        deepest = std::max(deepest, cut);
        if (nearest != nullptr && d < nearestDistance)
        {
            nearestDistance = d;
            *nearest = &g;
        }
        const float along = (x * g.dirX + z * g.dirZ) / g.length - g.alongOffset;
        levelSum += (Lerp(g.y0, g.y1, along) - 1.5f) * (half - d);
        weightSum += half - d;
    }
    if (deepest <= 0.0f)
        return false;
    *height -= deepest;
    point->gulchDepth = deepest;
    point->gulchLevel = levelSum / weightSum;
    return true;
}

// 0x0079B870.
float GroundField::ApplyFlats(const PlaceCell& cell, bool late, float x, float z, float* height)
{
    float result = 0.0f, sum = 0.0f, weightSum = 0.0f;
    uint8_t priority = 0;
    float inset = -1.0f;
    const auto settle = [&]()
    {
        if (weightSum > 0.01f)
            *height = sum / weightSum;
        sum = weightSum = 0.0f;
    };
    for (const FlatPlace& f : cell.flats)
    {
        if (f.late != late)
            continue;
        if (!f.BoxOverlaps(x, z, 0.0f))
            continue;
        if (inset < 0.0f)
            inset = Roughness(x, z) * 5.0f;
        if (f.priority != priority)
        {
            settle();
            priority = f.priority;
        }
        const float d = f.Inside(x, z, inset);
        if (d <= 0.0f)
            continue;
        result = std::min(d, 1.0f);
        const float e = 2.0f * Clamp01(d * f.edgeInv) - 1.0f;
        const float g = 1.0f - std::fabs(e);
        const float q = 1.0f - std::sqrt(std::sqrt(g)) * g;
        const float w = (0.5f + (e <= 0.0f ? -q : q) * 0.5f) * f.strength;
        float level = f.y - ((z - f.z) * f.slopeZ + (x - f.x) * f.slopeX);
        if (f.mapSlot >= 0)
            level += Map(static_cast<uint32_t>(f.mapSlot), x, z) * f.mapScale + f.mapOffset;
        if (f.potholes)
            level += Potholes(x, z) * 0.1f;
        sum += Lerp(*height, level, w) * w;
        weightSum += w;
    }
    settle();
    return result;
}

// 0x0079CFA0.
bool GroundField::ApplyBumps(const PlaceCell& cell, float x, float z, float* height)
{
    bool hit = false;
    for (const WorkBump& b : cell.bumps)
    {
        const float d = LineDistance(b, x, z);
        if (d >= b.width + 2.0f)
            continue;
        const float reach = d - SmoothS(Roughness(x, z)) * 2.0f;
        if (reach < b.width)
        {
            *height += SmoothS((b.width - reach) / b.width) * b.width * 0.5f;
            hit = true;
        }
    }
    return hit;
}

// Kind of the heap whose centre is nearest (0x0079D190).
uint8_t GroundField::MoundKind(const PlaceCell& cell, float x, float z)
{
    uint8_t kind = 0u;
    float nearest = 1e9f;
    for (const WorkBump& b : cell.bumps)
    {
        if (LineDistance(b, x, z) >= b.width)
            continue;
        const float d = std::hypot(b.x0 - x, b.z0 - z);
        if (d < nearest)
        {
            nearest = d;
            kind = b.kind;
        }
    }
    return kind;
}

// 0x006FCAA0. Returns the share of the point that lies on the road bed.
float GroundField::ApplyRoads(const CorridorCell& cell, float x, float z, float ditchShare, float bankCut, float* height,
                              bool* onRoad)
{
    float levelSum = 0.0f, weightSum = 0.0f, lift = 0.0f, bed = 0.0f, edgeBlend = 0.0f;
    float nearest = 1000.0f, nearestAll = 100.0f, ripple = 1.0f;
    float roughness = -1.0f, potholes = -1.0f;
    const RoadTypeParams* widest = nullptr;
    // The order counts: a road takes its shoulder from the widest one so far.
    for (const uint16_t index : cell.newestFirst)
    {
        const CorridorRoad& entry = cell.roads[index];
        if (!entry.Reaches(x, z))
            continue;
        const RoadPath& path = *entry.path;
        const RoadSegment& s = *entry.segment;
        const RoadTypeParams& t = RoadType(s.type);
        float along, side;
        float d = s.Distance(x, z, &along, &side);
        if (d > t.influence)
            continue;
        const float u = Clamp01(along);
        const float bend =
            std::clamp((u * s.bend1 + (1.0f - u) * s.bend0) * u * (1.0f - u) * s.length, -4.0f, 4.0f);
        const float signedD = (along > 0.0f && along < 1.0f) ? side : (side <= 0.0f ? -d : d);
        if (std::fabs(bend) > 0.0001f)
            d = std::fabs(signedD + bend);
        const float metres = d;
        const float blendU = SmoothS(u);
        const float width = Lerp(s.width0, s.width1, blendU);
        d /= width;
        if (t.roughEdgeStart < d)
        {
            if (roughness < 0.0f)
                roughness = Roughness(x, z);
            d = (d - t.roughEdgeStart) / ((t.roughEdgeMax - t.roughEdgeMin) * roughness + t.roughEdgeMin) +
                t.roughEdgeStart;
        }
        const float outer = t.outerHalf / width;
        const float inside = outer - d;
        if (inside <= 0.0f)
            continue;
        const float weight = SmoothS(Clamp01(inside / t.outerHalf * width)) * outer;
        if (widest == nullptr || widest->outerHalf < t.outerHalf)
            widest = &t;
        nearest = std::min(nearest, d);
        if (potholes < 0.0f)
            potholes = Potholes(x, z);
        float shoulder = 0.0f;
        const float in = (t.roadHalf - 0.5f) - metres;
        if (in > 0.0f)
        {
            const float k = in / t.roadHalf;
            shoulder = (2.0f - k) * k * t.roadHalf * t.shoulderDrop;
        }
        const float over = (t.roadHalf + 1.0f) - metres;
        if (over > 0.0f)
            shoulder += std::min(1.0f, over * 0.5f) * widest->shoulderLift;
        lift = std::max(lift, shoulder);
        float share = 0.0f;
        if (d < t.flatHalf - 1.5f)
            share = 1.0f;
        else if (d <= outer - t.blendWidth * 0.5f)
            share = Clamp01((outer - (t.blendWidth + d)) * 0.6666667f);
        bed = std::max(bed, share);
        const float bank = (bend + side) * Lerp(s.bank0, s.bank1, blendU) * t.bankScale;
        levelSum += (path.ProfileHeight(s, along) + (bank - bankCut * 1.5f) - potholes * t.crown) * weight;
        weightSum += weight;
        edgeBlend = std::max(edgeBlend, SmoothS(Clamp01(inside / t.blendWidth)));
        nearestAll = std::min(nearestAll, d);
        ripple = std::min(ripple, t.ripple);
    }
    if (weightSum <= 1e-7f)
        return 0.0f;
    *onRoad = true;
    float level = levelSum / weightSum;
    const float ditchIn = widest->flatHalf - nearest;
    if (ditchIn > 0.0f)
    {
        float ditch = 0.0f;
        if (ditchIn < widest->ditchWidth)
        {
            const float v = SmoothS(std::fabs(2.0f * ditchIn / widest->ditchWidth - 1.0f));
            ditch = (v * v - 1.0f) * widest->ditchDepth;
        }
        level += std::min(0.0f, Clamp01((level - *height) - 0.5f) + ditch * ditchShare);
    }
    level += lift;
    *height = Lerp(*height, level, edgeBlend);
    return bed;
}

void GroundField::Evaluate(float x, float z, GroundPoint* point)
{
    *point = GroundPoint();
    float h = BaseHeight(x, z, true, point);
    const int32_t cx = FloorToInt(x / kFormCellMetres), cz = FloorToInt(z / kFormCellMetres);
    const PlaceCell& places = Places(cx, cz);
    const CorridorCell& cell = Corridors(cx, cz);
    point->onGulch = !cell.gulches.empty() && CarveGulches(cell, x, z, point, &h);
    const float early = ApplyFlats(places, false, x, z, &h);
    point->onFlat = early > 0.0f;
    point->onRoad = false;
    const float taken = Clamp01((point->onGulch ? 1.0f : 0.0f) + early);
    const float bed =
        cell.roads.empty() ? 0.0f
                           : ApplyRoads(cell, x, z, 1.0f - taken, 1.0f - point->flatten, &h, &point->onRoad);
    point->onFlat |= ApplyFlats(places, true, x, z, &h) > 0.0f;
    point->onBump = !places.bumps.empty() && ApplyBumps(places, x, z, &h);
    h += std::max(0.0f, SnowCover(h, point->mapNormal) * 0.3f - bed);
    point->height = h;
}

void GroundField::EvaluateDistant(float x, float z, GroundPoint* point)
{
    *point = GroundPoint();
    BaseHeight(x, z, true, point);
    point->height = std::max(point->mapHeight, point->mesaHeight);
    point->distant = true;
}

bool GroundField::NearestRoad(float x, float z, float reach, float* distance, uint32_t* type)
{
    const RoadSegment* segment = nullptr;
    std::shared_ptr<const RoadPath> path;
    NearestRoad(x, z, reach, false, &segment, &path);
    if (segment == nullptr)
        return false;
    *distance = LineDistance(*segment, x, z);
    *type = segment->type;
    return *distance <= reach;
}

bool GroundField::HasGulches(float x, float z)
{
    return !Corridors(FloorToInt(x / kFormCellMetres), FloorToInt(z / kFormCellMetres)).gulches.empty();
}

bool GroundField::ExcludesPlants(float x, float z)
{
    const int32_t cx = FloorToInt(x / kFormCellMetres), cz = FloorToInt(z / kFormCellMetres);
    const PlaceCell& places = Places(cx, cz);
    for (const FlatPlace& f : places.flats)
        if (!f.late && f.BoxOverlaps(x, z, 0.0f) && f.Inside(x, z, 0.0f) > 0.0f)
            return true;
    float height = 0.0f;
    if (!places.bumps.empty() && ApplyBumps(places, x, z, &height))
        return true;
    const CorridorCell& cell = Corridors(cx, cz);
    GroundPoint point;
    return !cell.gulches.empty() && CarveGulches(cell, x, z, &point, &height);
}

float GroundField::Height(float x, float z)
{
    GroundPoint point;
    Evaluate(x, z, &point);
    return point.height;
}

namespace
{

// This thread's recent cells, then the shared ones, then `build`.
template <typename Recent, typename Shared, typename Build>
auto& FetchCell(Recent* recent, int32_t mask, Shared& shared, int32_t cx, int32_t cz, const Build& build)
{
    Recent& slot = recent[(cz & mask) * (mask + 1) + (cx & mask)];
    if (slot.cell == nullptr || slot.cx != cx || slot.cz != cz)
    {
        auto cell = shared.Find(cx, cz);
        if (cell == nullptr)
        {
            cell = build();
            shared.Store(cx, cz, cell);
        }
        slot.cx = cx;
        slot.cz = cz;
        slot.cell = std::move(cell);
    }
    return *slot.cell;
}

} // namespace

const CorridorCell& GroundField::Corridors(int32_t cx, int32_t cz)
{
    return FetchCell(m_corridors, kRecentMask, m_world->corridors, cx, cz, [&] { return BuildCorridors(cx, cz); });
}

const PlaceCell& GroundField::Places(int32_t cx, int32_t cz)
{
    return FetchCell(m_places, kRecentMask, m_world->places, cx, cz, [&] { return BuildPlaces(cx, cz); });
}

const SitePoint& GroundField::Site(int32_t px, int32_t pz)
{
    return FetchCell(m_sites, kRecentSites, m_world->sites, px, pz, [&] { return BuildSite(px, pz); });
}

std::shared_ptr<const CorridorCell> GroundField::BuildCorridors(int32_t cx, int32_t cz)
{
    auto cell = std::make_shared<CorridorCell>();
    const float x0 = static_cast<float>(cx) * kFormCellMetres, z0 = static_cast<float>(cz) * kFormCellMetres;
    const float x1 = x0 + kFormCellMetres, z1 = z0 + kFormCellMetres;
    const auto touches = [&](const auto& s, float reach)
    {
        return std::min(s.x0, s.x1) - reach <= x1 && std::max(s.x0, s.x1) + reach >= x0 &&
               std::min(s.z0, s.z1) - reach <= z1 && std::max(s.z0, s.z1) + reach >= z0;
    };

    constexpr float kReach = 60.0f;
    std::vector<uint32_t> lines;
    m_world->roads.Query(x0 - kReach, z0 - kReach, x1 + kReach, z1 + kReach, &lines);
    for (uint32_t line : lines)
    {
        const RoadNetwork::Polyline& p = m_world->roads.Line(line);
        if (p.type == 14u)
        {
            float width = 4.0f, distance = 0.0f;
            for (uint32_t i = 0; i + 1u < p.count; ++i)
            {
                const Vec2f a = m_world->roads.Point(p, i), b = m_world->roads.Point(p, i + 1u);
                GulchSegment g;
                InitLine(&g, a.x, a.y, b.x, b.y);
                g.width = width;
                g.startDistance = distance;
                g.y0 = BaseHeight(a.x, a.y);
                g.y1 = g.y0 < 2000.0f ? BaseHeight(b.x, b.y) : g.y0;
                if (g.y0 >= 2000.0f || g.y1 >= 2000.0f)
                    continue;
                distance += g.length;
                width = std::sqrt(width * width + 10.0f);
                if (touches(g, g.width * 1.4143f)) // the bounds take in the corners of the strip
                    cell->gulches.push_back(g);
            }
            continue;
        }
        const RoadTypeParams& type = RoadType(p.type);
        if (!type.carves)
            continue;
        std::shared_ptr<const RoadPath> path = m_world->FindPath(line);
        if (path == nullptr)
        {
            path = BuildRoadPath(m_world->roads, line, this);
            m_world->StorePath(line, path);
        }
        const uint32_t owner = static_cast<uint32_t>(cell->paths.size());
        const float reach = type.influence + 0.1f; // the distance to a segment is good to some millimetres
        for (const RoadSegment& s : path->segments)
        {
            if (touches(s, type.influence))
                cell->roads.push_back({std::min(s.x0, s.x1) - reach, std::min(s.z0, s.z1) - reach,
                                       std::max(s.x0, s.x1) + reach, std::max(s.z0, s.z1) + reach, path.get(), &s, owner});
        }
        if (!cell->roads.empty() && cell->roads.back().owner == owner)
            cell->paths.push_back(std::move(path));
    }

    // The game loads squares of 500 m around the camera from high to low z, then x. Each brings its lines that are not
    // loaded yet, by the cells of the area lookup, then by number (0x007A9A00, 0x006FA8A0, 0x006D2F90). The list of a point
    // has the newest segment first (0x006FB8C0).
    // (Lines the game loads later, while driving, come before all these; that depends on the way taken.)
    constexpr float kLoadMetres = 500.0f;
    using LoadKey = std::array<int32_t, 4>;
    std::vector<LoadKey> keys(cell->paths.size());
    for (size_t i = 0; i < cell->roads.size(); ++i)
    {
        const CorridorRoad& entry = cell->roads[i];
        if (i > 0u && cell->roads[i - 1u].owner == entry.owner)
            continue;
        float minX, minZ, maxX, maxZ;
        m_world->roads.Bounds(m_world->roads.Line(entry.segment->polyline), &minX, &minZ, &maxX, &maxZ);
        const int32_t x = FloorToInt(maxX / kLoadMetres), z = FloorToInt(maxZ / kLoadMetres);
        int32_t line[4], square[4];
        m_world->roads.RetailCells(minX, minZ, maxX, maxZ, line);
        m_world->roads.RetailCells(static_cast<float>(x) * kLoadMetres, static_cast<float>(z) * kLoadMetres,
                                   static_cast<float>(x + 1) * kLoadMetres, static_cast<float>(z + 1) * kLoadMetres, square);
        keys[entry.owner] = {-z, -x, std::max(line[1], square[1]), std::max(line[0], square[0])};
    }
    cell->newestFirst.resize(cell->roads.size());
    for (size_t i = 0; i < cell->newestFirst.size(); ++i)
        cell->newestFirst[i] = static_cast<uint16_t>(cell->newestFirst.size() - 1u - i);
    std::stable_sort(cell->newestFirst.begin(), cell->newestFirst.end(), [&](uint16_t a, uint16_t b)
                     { return keys[cell->roads[a].owner] > keys[cell->roads[b].owner]; });
    return cell;
}

float GroundField::HeightWithRoads(float x, float z)
{
    GroundPoint point;
    float h = BaseHeight(x, z, false, &point);
    const CorridorCell& cell = Corridors(FloorToInt(x / kFormCellMetres), FloorToInt(z / kFormCellMetres));
    const float bed =
        cell.roads.empty() ? 0.0f : ApplyRoads(cell, x, z, 1.0f, 1.0f - point.flatten, &h, &point.onRoad);
    return h + std::max(0.0f, SnowCover(h, point.mapNormal) * 0.3f - bed);
}

namespace
{

int32_t LatticeKey(float x, float z, float offset)
{
    const float column = StoreDown(static_cast<double>(x) * 12.317513465881348f);
    return FloorToInt(StoreDown(static_cast<double>(z) * 10.193577766418457f + column + offset));
}

} // namespace

// Retail computes with 53 bits and rounds down on every store; the lattice hash is sensitive to both.
float GroundField::Hash(float x, float z, float shift) const
{
    double row = static_cast<double>(z) * 10.193577766418457f;
    if (shift != 0.0f)
        row = StoreDown(row);
    const float key = StoreDown((static_cast<double>(shift) * 931.9282836914062f + x) * 12.317513465881348f + row);
    return StoreDown(static_cast<double>(m_world->permutation[FloorToInt(key) & 0xFF]) * 0.003921569f);
}

// Distance to the shoulder of the nearest road (0x006FB0C0, 0x006FAC40).
float GroundField::NearestRoad(float x, float z, float reach, bool attractingOnly, const RoadSegment** segment,
                               std::shared_ptr<const RoadPath>* path)
{
    float nearest = 10000.0f, clearance = 10000.0f;
    *segment = nullptr;
    const int32_t x0 = FloorToInt((x - reach) / kFormCellMetres), x1 = FloorToInt((x + reach) / kFormCellMetres);
    const int32_t z0 = FloorToInt((z - reach) / kFormCellMetres), z1 = FloorToInt((z + reach) / kFormCellMetres);
    for (int32_t cz = z0; cz <= z1; ++cz)
    {
        for (int32_t cx = x0; cx <= x1; ++cx)
        {
            const CorridorCell& cell = Corridors(cx, cz);
            for (const auto& entry : cell.roads)
            {
                const RoadSegment& s = *entry.segment;
                const RoadTypeParams& type = RoadType(s.type);
                if (attractingOnly && !type.attractsFlats)
                    continue;
                const float d = LineDistance(s, x, z);
                const float free = d - type.outerHalf;
                const float rank = attractingOnly ? d : free;
                if (rank < nearest)
                {
                    nearest = rank;
                    *segment = &s;
                    *path = cell.paths[entry.owner];
                }
                clearance = std::min(clearance, std::max(0.0f, free));
            }
        }
    }
    return clearance;
}

namespace
{
// Whether a square touches the bounds the game keeps of a strip: continued by its half width at both ends, and rounded
// outwards to steps of 2.44 m (0x006F0C40).
template <typename Segment> bool BoundsTouch(const Segment& s, float halfWidth, float x, float z, float reach)
{
    const float side = halfWidth * (std::fabs(s.dirX) + std::fabs(s.dirZ));
    const auto touches = [=](float a, float b, float p)
    {
        const float low = std::floor((std::min(a, b) - side + 80000.0f) / kBoundsStep) * kBoundsStep - 80000.0f;
        const float high = std::floor((std::max(a, b) + side + 80000.0f) / kBoundsStep + 1.0f) * kBoundsStep - 80000.0f;
        return p + reach >= low && p - reach <= high;
    };
    return touches(s.x0, s.x1, x) && touches(s.z0, s.z1, z);
}
} // namespace

// Calls `use` for each road segment whose bounds the square touches; some come several times.
template <typename Use> void GroundField::ForRoadsNear(float x, float z, float reach, const Use& use)
{
    // The cells list a segment by its half width alone; the bounds reach farther by up to 0.42 of it.
    constexpr float kLonger = 25.0f;
    const float r = reach + kLonger;
    const int32_t x0 = FloorToInt((x - r) / kFormCellMetres), x1 = FloorToInt((x + r) / kFormCellMetres);
    const int32_t z0 = FloorToInt((z - r) / kFormCellMetres), z1 = FloorToInt((z + r) / kFormCellMetres);
    for (int32_t cz = z0; cz <= z1; ++cz)
        for (int32_t cx = x0; cx <= x1; ++cx)
            for (const CorridorRoad& entry : Corridors(cx, cz).roads)
            {
                const RoadSegment& s = *entry.segment;
                const RoadTypeParams& type = RoadType(s.type);
                if (BoundsTouch(s, type.influence, x, z, reach))
                    use(s, type);
            }
}

void GroundField::NearestRoadLine(float x, float z, NearRoad* road)
{
    *road = {};
    road->shoulder = 10000.0f;
    float nearest = 10000.0f;
    ForRoadsNear(x, z, 150.0f, [&](const RoadSegment& s, const RoadTypeParams& type) {
        if (!type.guides)
            return;
        const float d = LineDistance(s, x, z);
        road->shoulder = std::min(road->shoulder, std::max(0.0f, d - type.outerHalf));
        if (d >= nearest)
            return;
        nearest = d;
        const float along = std::clamp(s.dirX * (x - s.x0) + s.dirZ * (z - s.z0), 0.0f, s.length);
        road->found = true;
        road->x = s.x0 + s.dirX * along;
        road->z = s.z0 + s.dirZ * along;
        road->dirX = s.dirX;
        road->dirZ = s.dirZ;
        road->type = s.type;
        road->line = s.polyline;
    });
}

float GroundField::ShoulderDistance(float x, float z, uint32_t except)
{
    float nearest = 10000.0f;
    ForRoadsNear(x, z, 0.0f, [&](const RoadSegment& s, const RoadTypeParams& type) {
        if (s.polyline != except)
            nearest = std::min(nearest, std::max(0.0f, LineDistance(s, x, z) - type.outerHalf));
    });
    return nearest;
}

bool GroundField::PlaceAt(float x, float z, FlatPlace* place)
{
    const PlaceCell& cell = Places(FloorToInt(x / kFormCellMetres), FloorToInt(z / kFormCellMetres));
    float nearest = 1e8f, inset = -1.0f;
    for (const FlatPlace& f : cell.flats)
    {
        const float d = std::hypot(f.x - x, f.z - z);
        if (d >= nearest || !f.BoxOverlaps(x, z, 0.0f))
            continue;
        if (inset < 0.0f)
            inset = Roughness(x, z) * 5.0f;
        if (f.Inside(x, z, inset) <= 1.0f / f.edgeInv)
            continue;
        nearest = d;
        *place = f;
    }
    return nearest < 1e8f;
}

bool GroundField::PlaceNear(float x0, float z0, float x1, float z1, FlatPlace* place)
{
    const float mx = (x0 + x1) * 0.5f, mz = (z0 + z1) * 0.5f, reach = (x1 - x0) * 0.5f;
    float nearest = 1e11f;
    for (int32_t cz = FloorToInt(z0 / kFormCellMetres); cz <= FloorToInt(z1 / kFormCellMetres); ++cz)
        for (int32_t cx = FloorToInt(x0 / kFormCellMetres); cx <= FloorToInt(x1 / kFormCellMetres); ++cx)
            for (const FlatPlace& f : Places(cx, cz).flats)
            {
                const float d = std::hypot(f.x - mx, f.z - mz);
                if (d < nearest && f.BoxOverlaps(mx, mz, reach))
                {
                    nearest = d;
                    *place = f;
                }
            }
    return nearest < 1e11f;
}

bool GroundField::OnPlace(float x, float z)
{
    for (const FlatPlace& f : Places(FloorToInt(x / kFormCellMetres), FloorToInt(z / kFormCellMetres)).flats)
        if (!f.late && f.BoxOverlaps(x, z, 0.0f) && f.Inside(x, z, 0.0f) > 0.0f)
            return true;
    return false;
}

bool GroundField::GulchAt(float x, float z, float* lineX, float* lineZ)
{
    const CorridorCell& cell = Corridors(FloorToInt(x / kFormCellMetres), FloorToInt(z / kFormCellMetres));
    GroundPoint point;
    float height = 0.0f;
    const GulchSegment* g = nullptr;
    if (cell.gulches.empty() || !CarveGulches(cell, x, z, &point, &height, &g) || point.gulchDepth <= 0.001f)
        return false;
    const float along = std::clamp(g->dirX * (x - g->x0) + g->dirZ * (z - g->z0), 0.0f, g->length);
    *lineX = g->x0 + g->dirX * along;
    *lineZ = g->z0 + g->dirZ * along;
    return true;
}

// One point of the 100 m lattice on which retail looks for lay-bys and job sites (0x00799910).
float GroundField::SiteSize(float x, float z, float* density, float* pick)
{
    *density = Clamp01(Map(kMapSites, x, z));
    if (Clamp01(Map(kMapPlain, x, z)) > 0.5f)
        return 0.0f;
    const float first = Hash(x, z, 0.0f);
    if ((*density < 0.5f && first > 0.75f) || (*density < 0.1f && first > 0.5f))
        return 0.0f;
    *pick = Hash(x, z, first);
    const float share = *density > 0.75f ? 0.8f : *density > 0.5f ? 0.2f : 0.1f;
    return *pick >= share ? 30.0f : *pick >= share * 0.1f ? 50.0f : 100.0f;
}

bool GroundField::SiteCandidate(float x, float z, FlatPlace* site)
{
    constexpr float kMaxStep = 5.0f, kMinHalf = 10.0f;
    float density, pick2;
    const float size = SiteSize(x, z, &density, &pick2);
    if (size == 0.0f)
        return false;
    // Most points have no large road nearby: do not build the smooth lines for those. They stay close to the raw ones.
    constexpr float kNear = 50.0f + 40.0f;
    std::vector<uint32_t> lines;
    m_world->roads.Query(x - kNear, z - kNear, x + kNear, z + kNear, &lines);
    if (std::none_of(lines.begin(), lines.end(), [&](uint32_t line)
                     { return RoadType(m_world->roads.Line(line).type).attractsFlats; }))
        return false;
    const RoadSegment* road;
    std::shared_ptr<const RoadPath> keep;
    if (NearestRoad(x, z, 50.0f, true, &road, &keep) >= 50.0f || road == nullptr)
        return false;
    const float dx = road->dirX, dz = road->dirZ;
    // To the last bit like the game (0x006F0E30): what stands on a place is drawn from a hash of its centre.
    const Vec2f perLength = road->DirPerLength();
    const double t = static_cast<double>(perLength.x) * x + static_cast<double>(perLength.y) * z - road->alongOffset;
    const double along = std::clamp(t * road->length, 0.0, static_cast<double>(road->length));
    const float nx = StoreDown(road->x0 + dx * along), nz = StoreDown(road->z0 + dz * along);
    // Across the road, from the lattice point towards it.
    const float len2 = StoreDown(static_cast<double>(dx) * dx + static_cast<double>(dz) * dz);
    const double inv = (dx * (nz - z) < dz * (nx - x) ? -1.0 : 1.0) / std::sqrt(static_cast<double>(len2));
    const float ex = StoreDown(-dz * inv), ez = StoreDown(dx * inv);
    const float hardHalf = RoadType(road->type).hardHalf;
    const float ny = HeightWithRoads(nx, nz);

    float edge = 0.0f;
    // Shrinks `half` until the ground there is at most 5 m off the road.
    const auto fit = [&](float px, float pz, float half, float* height)
    {
        *height = HeightWithRoads(px, pz);
        const float d = std::fabs(ny - *height);
        const float s = std::min(1.0f, kMaxStep / (d + 0.0001f));
        edge = std::max(edge, s * d);
        return s * half;
    };
    float ha, hb, unused;
    const float ax = nx - dx * size, az = nz - dz * size;
    const float w1 = fit(ax, az, size, &ha);
    if (w1 <= kMinHalf)
        return false;
    const float bx = nx + dx * w1, bz = nz + dz * w1;
    const float length = fit(bx, bz, w1, &hb);
    if (length <= kMinHalf)
        return false;
    const float w3 = fit(nx - dx * length - ex * size * 2.0f, nz - dz * length - ez * size * 2.0f, size, &unused);
    if (w3 <= kMinHalf)
        return false;
    float width = fit(nx + dx * length - ex * w3 * 2.0f, nz + dz * length - ez * w3 * 2.0f, w3, &unused);
    if (width <= kMinHalf)
        return false;
    if (density < pick2 && width > 19.0f)
        width = 19.0f;
    edge = std::max(5.0f, std::min(edge * 2.0f, std::min(width, length)));
    const float back = width + hardHalf - edge - 2.0f;
    const float cx = StoreDown(nx - static_cast<double>(ex) * back), cz = StoreDown(nz - static_cast<double>(ez) * back);
    const RoadSegment* other;
    std::shared_ptr<const RoadPath> keepOther;
    NearestRoad(cx, cz, back, false, &other, &keepOther);
    if (other != nullptr && LineDistance(*other, cx, cz) <= back * 0.99f)
        return false;

    FlatPlace p = {};
    p.x = cx;
    p.y = ny;
    p.z = cz;
    // The game takes the half sizes back from the scaled axes, which often leaves them a hair short: a 30 m place then
    // misses the 25 m that the houses of AutoMesh.txt ask for inside its 5 m edge.
    const auto axis = [](float x, float z, float half, float* ax, float* az)
    {
        const float inv = StoreDown(1.0 / half);
        *ax = StoreDown(static_cast<double>(x) * inv);
        *az = StoreDown(static_cast<double>(z) * inv);
        const float len2 = StoreDown(static_cast<double>(*ax) * *ax + static_cast<double>(*az) * *az);
        return StoreDown(1.0 / std::sqrt(static_cast<double>(len2)));
    };
    p.halfU = axis(dx, dz, length, &p.ux, &p.uz);
    p.halfV = axis(ex, ez, width, &p.vx, &p.vz);
    p.edgeInv = StoreDown(1.0 / edge);
    p.mapSlot = -1;
    p.priority = 0x80;
    p.strength = 1.0f;
    p.extra[0] = p.extra[1] = 1.0f; // bare earth: what a new place starts with (0x0074CB50)
    p.kind = 1;
    if (width <= 25.0f || (density <= 0.9f && length <= 20.0f))
    {
        // Follows the slope along the road.
        const float tx = bx - ax, ty = hb - ha, tz = bz - az;
        const float mx = -ty * ez, my = tx * ez - tz * ex, mz = ty * ex;
        const float inv = (my < 0.0f ? -1.0f : 1.0f) / std::sqrt(mx * mx + my * my + mz * mz);
        p.slopeX = mx * inv;
        p.slopeZ = mz * inv;
        p.strength = 0.8f;
        p.kind = width <= 25.0f ? 2 : 3;
        p.potholes = true;
    }
    *site = p;
    return true;
}

namespace
{
constexpr int32_t kSiteSide = 5; // lattice points per axis of a 450 m cell, 100 m apart from its corner on
constexpr float kSiteCellMetres = 450.0f;
int32_t SiteCellOf(int32_t p) { return p >= 0 ? p / kSiteSide : (p + 1) / kSiteSide - 1; }
float SiteCoordinate(int32_t p)
{
    const int32_t cell = SiteCellOf(p);
    return static_cast<float>(cell) * kSiteCellMetres + static_cast<float>(p - cell * kSiteSide) * 100.0f;
}
// Farthest the site of a lattice point can reach from that point: distance to the road, to its centre, its half diagonal
// and the rounding of the bounds.
float SiteExtent(float size) { return 50.0f + (size + 27.0f) + 1.4143f * size + 5.0f; }
} // namespace

std::shared_ptr<const SitePoint> GroundField::BuildSite(int32_t px, int32_t pz)
{
    auto point = std::make_shared<SitePoint>();
    FlatPlace site;
    if (!SiteCandidate(SiteCoordinate(px), SiteCoordinate(pz), &site))
        return point;
    const float reach = std::max(site.halfU, site.halfV);
    const bool taken = std::any_of(m_world->flats.begin(), m_world->flats.end(),
                                   [&](const FlatPlace& f) { return f.BoxOverlaps(site.x, site.z, reach); });
    if (!taken && !GulchNear(site.x, site.z, reach))
        point->site.reset(new FlatPlace(site));
    return point;
}

const FlatPlace* GroundField::AcceptedSite(int32_t px, int32_t pz, bool neighbours)
{
    if (Site(px, pz).site == nullptr)
        return nullptr;
    // Overlaps chain, so the answers are kept while one cell of places is built.
    const uint64_t key = (static_cast<uint64_t>(static_cast<uint32_t>(px)) << 32 | static_cast<uint32_t>(pz)) * 2u +
                         (neighbours ? 1u : 0u);
    auto known = m_acceptedSites.find(key);
    if (known == m_acceptedSites.end())
        known = m_acceptedSites.emplace(key, !SiteBlocked(px, pz, neighbours)).first;
    return known->second ? Site(px, pz).site.get() : nullptr;
}

// Retail fills a 450 m cell point by point, x first, and leaves out sites that overlap an accepted one of the cell or
// of the neighbours at +x and +z. `neighbours` is false for those neighbours themselves.
bool GroundField::SiteBlocked(int32_t px, int32_t pz, bool neighbours)
{
    const FlatPlace site = *Site(px, pz).site;
    const float reach = std::max(site.halfU, site.halfV);
    const auto blocks = [&](int32_t qx, int32_t qz, bool deep)
    {
        const float dx = std::fabs(SiteCoordinate(qx) - site.x), dz = std::fabs(SiteCoordinate(qz) - site.z);
        const float distance = std::max(dx, dz) - reach;
        if (distance > SiteExtent(100.0f))
            return false;
        float density, pick;
        const float size = SiteSize(SiteCoordinate(qx), SiteCoordinate(qz), &density, &pick);
        if (size == 0.0f || distance > SiteExtent(size))
            return false;
        const SitePoint& other = Site(qx, qz);
        return other.site != nullptr && other.site->BoxOverlaps(site.x, site.z, reach) &&
               AcceptedSite(qx, qz, deep) != nullptr;
    };
    const int32_t x0 = SiteCellOf(px) * kSiteSide, z0 = SiteCellOf(pz) * kSiteSide;
    for (int32_t k = 0; k < (px - x0) * kSiteSide + pz - z0; ++k)
        if (blocks(x0 + k / kSiteSide, z0 + k % kSiteSide, neighbours))
            return true;
    for (int32_t qz = z0; neighbours && qz < z0 + 2 * kSiteSide; ++qz)
        for (int32_t qx = qz < z0 + kSiteSide ? x0 + kSiteSide : x0 - kSiteSide; qx < x0 + 2 * kSiteSide; ++qx)
            if (blocks(qx, qz, false))
                return true;
    return false;
}

// 0x0079FE80.
bool GroundField::GulchNear(float x, float z, float reach)
{
    const float r = reach + kBoundsStep;
    const int32_t x0 = FloorToInt((x - r) / kFormCellMetres), x1 = FloorToInt((x + r) / kFormCellMetres);
    const int32_t z0 = FloorToInt((z - r) / kFormCellMetres), z1 = FloorToInt((z + r) / kFormCellMetres);
    for (int32_t cz = z0; cz <= z1; ++cz)
        for (int32_t cx = x0; cx <= x1; ++cx)
            for (const GulchSegment& g : Corridors(cx, cz).gulches)
                if (BoundsTouch(g, g.width, x, z, reach))
                    return true;
    return false;
}

std::shared_ptr<const PlaceCell> GroundField::BuildPlaces(int32_t cx, int32_t cz)
{
    const float x0 = static_cast<float>(cx) * kFormCellMetres, z0 = static_cast<float>(cz) * kFormCellMetres;
    const float x1 = x0 + kFormCellMetres, z1 = z0 + kFormCellMetres;
    std::vector<FlatPlace> flats;
    constexpr float kBumpReach = 20.0f; // bumps start inside a site that may lie next to the cell
    const auto collect = [&](const std::vector<FlatPlace>& list)
    {
        for (const FlatPlace& f : list)
        {
            const float r = f.Radius() + kBumpReach;
            if (f.x - r <= x1 && f.x + r >= x0 && f.z - r <= z1 && f.z + r >= z0)
                flats.push_back(f);
        }
    };
    collect(m_world->flats);
    std::vector<FlatPlace> sites;
    m_acceptedSites.clear();
    const float farthest = SiteExtent(100.0f) + kBumpReach;
    const int32_t sx0 = FloorToInt((x0 - farthest) / kSiteCellMetres), sx1 = FloorToInt((x1 + farthest) / kSiteCellMetres);
    const int32_t sz0 = FloorToInt((z0 - farthest) / kSiteCellMetres), sz1 = FloorToInt((z1 + farthest) / kSiteCellMetres);
    for (int32_t n = 0; n < (sx1 - sx0 + 1) * (sz1 - sz0 + 1) * kSiteSide * kSiteSide; ++n)
    {
        // In the order of the retail cells, z outside.
        const int32_t cell = n / (kSiteSide * kSiteSide), k = n % (kSiteSide * kSiteSide);
        const int32_t px = (sx0 + cell % (sx1 - sx0 + 1)) * kSiteSide + k / kSiteSide;
        const int32_t pz = (sz0 + cell / (sx1 - sx0 + 1)) * kSiteSide + k % kSiteSide;
        const float x = SiteCoordinate(px), z = SiteCoordinate(pz);
        float density, pick;
        const float size = SiteSize(x, z, &density, &pick), reach = SiteExtent(size) + kBumpReach;
        if (size == 0.0f || x + reach < x0 || x - reach > x1 || z + reach < z0 || z - reach > z1)
            continue;
        if (const FlatPlace* site = AcceptedSite(px, pz, true))
            sites.push_back(*site);
    }
    collect(sites);
    std::stable_sort(flats.begin(), flats.end(),
                     [](const FlatPlace& a, const FlatPlace& b) { return a.priority < b.priority; });

    // Heaps of earth on job sites (0x0079C980): a jittered 40 m lattice inside 400 m cells.
    std::vector<WorkBump> bumps;
    const bool anySite = std::any_of(flats.begin(), flats.end(), [](const FlatPlace& f) { return f.kind == 3u; });
    constexpr float kBumpCell = 400.0f, kBumpStep = 40.0f;
    if (anySite)
    {
        const int32_t i0 = FloorToInt((x0 - 32.0f) / kBumpStep), i1 = FloorToInt((x1 + kBumpReach) / kBumpStep);
        const int32_t j0 = FloorToInt((z0 - 32.0f) / kBumpStep), j1 = FloorToInt((z1 + kBumpReach) / kBumpStep);
        static_assert(kBumpCell == 10.0f * kBumpStep, "the lattice continues across the retail cells");
        for (int32_t i = i0; i <= i1; ++i)
        {
            for (int32_t j = j0; j <= j1; ++j)
            {
                const float lx = static_cast<float>(i) * kBumpStep, lz = static_cast<float>(j) * kBumpStep;
                const uint8_t h = m_world->permutation[LatticeKey(lx, lz, 37.82f) & 0xFF];
                const float x = static_cast<float>(h & 15u) * 0.8000001f + lx;
                const float z = static_cast<float>(h >> 4) * 0.8000001f + lz;
                const FlatPlace* home = nullptr;
                float nearest = 1e8f;
                const float inset = Roughness(x, z) * 5.0f;
                for (const FlatPlace& f : flats)
                {
                    const float d = std::hypot(f.x - x, f.z - z);
                    if (d < nearest && d <= f.Radius() && f.Inside(x, z, inset) > 1.0f / f.edgeInv)
                    {
                        nearest = d;
                        home = &f;
                    }
                }
                if (home == nullptr || home->kind != 3u || home->Inside(x, z, 0.0f) <= 15.0f)
                    continue;
                const float first = Hash(x, z, 0.0f), pick = Hash(x, z, first);
                float dirX = home->z - z, dirZ = x - home->x;
                const float len = std::sqrt(dirX * dirX + dirZ * dirZ);
                if (len > 0.001f)
                {
                    dirX /= len;
                    dirZ /= len;
                }
                const float half = (home->halfU + home->halfV) * 0.5f;
                WorkBump b;
                b.kind = first <= 0.5f ? 3u : 1u;
                b.width = std::max(5.0f, half * 0.02f + half * 0.05f * pick);
                InitLine(&b, x, z, x + dirX * b.width, z + dirZ * b.width);
                bumps.push_back(b);
            }
        }
    }
    auto cell = std::make_shared<PlaceCell>();
    cell->flats = std::move(flats);
    cell->bumps = std::move(bumps);
    return cell;
}

} // namespace retail_ground
} // namespace fuelgx
