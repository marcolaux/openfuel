// src/world_terrain.cpp
//
// Portable C++17 implementation of FUEL's GenWorld_Z, Binary_Z (Format-6 4x4 dictionary-delta grids),
// Spline_Z / SplineGraph_Z and MaterialAnim_Z and the drivable roads around the player.
// The ground itself is src/retail_ground*.

#ifdef __vita__
#include "fuelgx/perf_probe.h"
#endif
#include "fuelgx/world_terrain.h"
#include "fuelgx/race_weather.h"
#include "fuelgx/card_priority.h"
#include "fuelgx/side_thread.h"
#include "fuelgx/io_meter.h"

#include "fuelgx/world_axes.h"
#include "retail_ground.h"

#ifdef __vita__
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/threadmgr.h>
#include "bitmap_adapt.h"
#include "fuelgx/formats.h"
#include "fuelgx/gxm_buffers.h"
#include "fuelgx/gxm_gameshader.h"
#include "fuelgx/world_streaming.h"
#else
#include <sys/stat.h>
#endif

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <atomic>
#include <functional>
#include <unordered_map>

namespace fuelgx
{

namespace
{

constexpr size_t kDpcHeaderBytes = 0x800u;
constexpr size_t kDpcRecordHeaderBytes = 24u;

uint16_t ReadLe16(const uint8_t* p)
{
    uint16_t v = 0;
    memcpy(&v, p, sizeof(v));
    return v;
}

uint32_t ReadLe32(const uint8_t* p)
{
    uint32_t v = 0;
    memcpy(&v, p, sizeof(v));
    return v;
}

float ReadLeF32(const uint8_t* p)
{
    float v = 0.0f;
    memcpy(&v, p, sizeof(v));
    return v;
}

struct ByteReader
{
    const uint8_t* data = nullptr;
    size_t size = 0;
    size_t pos = 0;

    bool has(size_t n) const { return n <= (size - pos); }

    bool skip(size_t n)
    {
        if (!has(n))
            return false;
        pos += n;
        return true;
    }

    bool skipCounted(size_t elemSize, uint32_t maxCount = (1u << 22))
    {
        uint32_t count = 0;
        if (!u32(&count) || count > maxCount)
            return false;
        if (elemSize > 0u && static_cast<size_t>(count) > (size - pos) / elemSize)
            return false;
        pos += static_cast<size_t>(count) * elemSize;
        return true;
    }

    bool u8(uint8_t* out)
    {
        if (!has(1u))
            return false;
        *out = data[pos++];
        return true;
    }

    bool u16(uint16_t* out)
    {
        if (!has(2u))
            return false;
        *out = ReadLe16(data + pos);
        pos += 2u;
        return true;
    }

    bool u32(uint32_t* out)
    {
        if (!has(4u))
            return false;
        *out = ReadLe32(data + pos);
        pos += 4u;
        return true;
    }

    bool f32(float* out)
    {
        if (!has(4u))
            return false;
        *out = ReadLeF32(data + pos);
        pos += 4u;
        return true;
    }

    bool bytes(void* dst, size_t n)
    {
        if (!has(n))
            return false;
        if (n > 0u)
            memcpy(dst, data + pos, n);
        pos += n;
        return true;
    }
};

bool VersionHeaderIsLegacy07(const char* ver)
{
    const size_t n = strlen(ver);
    for (size_t i = 0; i + 3u <= n; ++i)
    {
        if (ver[i] == '.' && ver[i + 1u] == '0' && ver[i + 2u] == '7')
        {
            const char next = ver[i + 3u];
            if (next == '\0' || next == ' ' || next == '\t' || next == '\r' || next == '\n')
                return true;
        }
    }
    return false;
}

float ClampF(float v, float lo, float hi)
{
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

Vec3f NormalizeVec3(const Vec3f& v, const Vec3f& fallback)
{
    const float lenSq = v.x * v.x + v.y * v.y + v.z * v.z;
    if (lenSq <= 1e-12f)
        return fallback;
    const float inv = 1.0f / sqrtf(lenSq);
    return {v.x * inv, v.y * inv, v.z * inv};
}

void ExpandBounds3(Vec3f* bmin, Vec3f* bmax, bool* initialized, const Vec3f& p)
{
    if (!*initialized)
    {
        *bmin = p;
        *bmax = p;
        *initialized = true;
        return;
    }
    if (p.x < bmin->x) bmin->x = p.x;
    if (p.y < bmin->y) bmin->y = p.y;
    if (p.z < bmin->z) bmin->z = p.z;
    if (p.x > bmax->x) bmax->x = p.x;
    if (p.y > bmax->y) bmax->y = p.y;
    if (p.z > bmax->z) bmax->z = p.z;
}

// Cross-platform random-access binary file reader (sceIo* on PS Vita, FILE* on host).
struct WorldFileReader
{
#ifdef __vita__
    SceUID fd = -1;
#else
    FILE* fp = nullptr;
#endif
    size_t fileSize = 0;

    ~WorldFileReader() { Close(); }

    bool Open(const char* path)
    {
        Close();
        if (!path)
            return false;
#ifdef __vita__
        fd = sceIoOpen(path, SCE_O_RDONLY, 0);
        if (fd < 0)
            return false;
        const SceOff end = sceIoLseek(fd, 0, SCE_SEEK_END);
        if (end < static_cast<SceOff>(kDpcHeaderBytes) || sceIoLseek(fd, 0, SCE_SEEK_SET) < 0)
        {
            Close();
            return false;
        }
        fileSize = static_cast<size_t>(end);
        return true;
#else
        fp = fopen(path, "rb");
        if (!fp)
            return false;
        if (fseek(fp, 0, SEEK_END) != 0)
        {
            Close();
            return false;
        }
        const long end = ftell(fp);
        if (end < static_cast<long>(kDpcHeaderBytes) || fseek(fp, 0, SEEK_SET) != 0)
        {
            Close();
            return false;
        }
        fileSize = static_cast<size_t>(end);
        return true;
#endif
    }

    bool ReadAt(size_t offset, void* dst, size_t len)
    {
        if (len == 0u)
            return true;
        if (offset > fileSize || len > (fileSize - offset))
            return false;
#ifdef __vita__
        if (fd < 0)
            return false;
        if (sceIoLseek(fd, static_cast<SceOff>(offset), SCE_SEEK_SET) < 0)
            return false;
        uint8_t* out = static_cast<uint8_t*>(dst);
        size_t done = 0u;
        const uint32_t began = io_meter::Now();
        while (done < len)
        {
            const size_t chunk = card_first::Piece(std::min<size_t>(len - done, 0x400000u));
            const card_priority::Hold hold;
            const int r = sceIoRead(fd, out + done, static_cast<unsigned>(chunk));
            if (r <= 0)
                return false;
            done += static_cast<size_t>(r);
        }
        io_meter::Add(len, began);
        return true;
#else
        if (!fp)
            return false;
        if (fseek(fp, static_cast<long>(offset), SEEK_SET) != 0)
            return false;
        return fread(dst, 1u, len, fp) == len;
#endif
    }

    void Close()
    {
#ifdef __vita__
        if (fd >= 0)
        {
            sceIoClose(fd);
            fd = -1;
        }
#else
        if (fp)
        {
            fclose(fp);
            fp = nullptr;
        }
#endif
        fileSize = 0;
    }
};

int FindGroundSlotByLinkId(const GenWorldInfo& gw, uint32_t linkId)
{
    if (!gw.loaded || linkId == 0u)
        return -1;
    for (size_t i = 0u; i < gw.binaryLinkIds.size() && i < kGroundGridSlotCount; ++i)
        if (gw.binaryLinkIds[i] == linkId)
            return static_cast<int>(i);
    return -1;
}

struct DeferredGwRoadRef
{
    bool valid = false;
    uint32_t linkId = 0;
    size_t bodyOffset = 0;
    uint32_t unpSize = 0;
    uint32_t cmpSize = 0;
    bool unscanned = false; // ScanGwRoadPayload has not seen the body
};

struct RawRoadSeg2D
{
    uint8_t roadType = 0;
    bool flag80 = false;
    std::vector<int32_t> ix;
    std::vector<int32_t> iz;
};

float RoadWidthForType(uint8_t roadType)
{
    // Types 0..6: primary/secondary paved highways; 7..13: wide & narrow off-road dirt trails.
    if (roadType <= 3u)
        return 12.0f;
    if (roadType <= 6u)
        return 10.5f;
    if (roadType <= 10u)
        return 9.0f;
    return 8.0f;
}

bool IsDrivableGwRoadType(uint8_t roadType)
{
    // Types 14..18 in GwRoad_Z encode non-drivable cliff/ridge/watercourse contours.
    return roadType < 14u;
}

// Validates a whole GwRoad_Z body (0x007C41B0); the roads themselves are kept by retail_ground::RoadNetwork.
bool ScanGwRoadPayload(const uint8_t* data, size_t size, WorldTerrain* terrain)
{
    if (!data || !terrain)
        return false;
    ByteReader r{data, size, 0};

    uint32_t roadCount = 0;
    float minX = 0.0f, minZ = 0.0f, maxX = 0.0f, maxZ = 0.0f;
    if (!r.u32(&roadCount) || !r.f32(&minX) || !r.f32(&minZ) || !r.f32(&maxX) || !r.f32(&maxZ))
        return false;
    if (roadCount > 2000000u)
        return false;

    for (uint32_t i = 0; i < roadCount; ++i)
    {
        uint8_t tf = 0;
        uint16_t ptCount = 0;
        if (!r.u8(&tf) || !r.u16(&ptCount))
            return false;
        const size_t ptBytes = static_cast<size_t>(ptCount) * 5u;
        if (!r.has(ptBytes))
            return false;

        r.pos += ptBytes;
    }

    uint32_t subGridCount = 0;
    float gridBounds[4] = {};
    if (!r.u32(&subGridCount) || subGridCount > 65536u)
        return false;
    for (int i = 0; i < 4; ++i)
        if (!r.f32(&gridBounds[i]))
            return false;
    for (uint32_t g = 0; g < subGridCount; ++g)
    {
        // 0x007C44B0: 5 floats (cellSize, x0, z0, x1, z1) + u32 wordCount + wordCount * 4 bytes
        if (!r.skip(20u) || !r.skipCounted(4u))
            return false;
    }

    uint32_t gwLinkId = 0;
    if (!r.u32(&gwLinkId) || r.pos != r.size)
        return false;

    terrain->rawRoadSegmentCount = roadCount;
    terrain->gwRoadBoundsMin = {minX, minZ};
    terrain->gwRoadBoundsMax = {maxX, maxZ};
    terrain->gwRoadGenWorldLinkId = gwLinkId;
    return true;
}

// Height of the bare landscape, without the detail relief: good enough to lay out roads.
float EvalBaseElevation(const WorldTerrain& t, float x, float z)
{
    if (t.continentalGrid.IsValid())
        return t.continentalGrid.SampleWorldMeters(x, z);
    if (!t.localHeights.empty() && t.localWidth >= 2u && t.localHeight >= 2u && t.localStepMeters > 0.0f)
    {
        const float fx = ClampF((x - t.localOriginX) / t.localStepMeters, 0.0f, static_cast<float>(t.localWidth - 1u));
        const float fz = ClampF((z - t.localOriginZ) / t.localStepMeters, 0.0f, static_cast<float>(t.localHeight - 1u));
        const uint32_t x0 = static_cast<uint32_t>(fx);
        const uint32_t z0 = static_cast<uint32_t>(fz);
        const uint32_t x1 = (x0 + 1u < t.localWidth) ? (x0 + 1u) : x0;
        const uint32_t z1 = (z0 + 1u < t.localHeight) ? (z0 + 1u) : z0;
        const float tx = fx - static_cast<float>(x0);
        const float tz = fz - static_cast<float>(z0);
        const float h00 = t.localHeights[static_cast<size_t>(z0) * t.localWidth + x0];
        const float h10 = t.localHeights[static_cast<size_t>(z0) * t.localWidth + x1];
        const float h01 = t.localHeights[static_cast<size_t>(z1) * t.localWidth + x0];
        const float h11 = t.localHeights[static_cast<size_t>(z1) * t.localWidth + x1];
        const float h0 = h00 + (h10 - h00) * tx;
        const float h1 = h01 + (h11 - h01) * tx;
        return h0 + (h1 - h0) * tz;
    }
    return 0.0f;
}

void RecomputeRoadArcLengthsAndBounds(RoadPolyline* road)
{
    road->cumulativeLengths.clear();
    road->totalLengthMeters = 0.0f;
    if (road->points.empty())
        return;

    road->cumulativeLengths.resize(road->points.size(), 0.0f);
    bool hasB = false;
    ExpandBounds3(&road->bboxMin, &road->bboxMax, &hasB, road->points[0]);
    float acc = 0.0f;
    for (size_t i = 1; i < road->points.size(); ++i)
    {
        const Vec3f& a = road->points[i - 1u];
        const Vec3f& b = road->points[i];
        const float dx = b.x - a.x;
        const float dy = b.y - a.y;
        const float dz = b.z - a.z;
        acc += sqrtf(dx * dx + dy * dy + dz * dz);
        road->cumulativeLengths[i] = acc;
        ExpandBounds3(&road->bboxMin, &road->bboxMax, &hasB, b);
    }
    road->totalLengthMeters = acc;
}

// Subdivides long horizontal spans to ~7 m intervals, samples base terrain height, and applies longitudinal
// grade smoothing so road profiles have realistic drivable curvature without sharp grid kinks.
void ResampleAndSmoothRoad(const WorldTerrain& terrain, RoadPolyline* road, float maxStepMeters)
{
    if (!road || road->points.size() < 2u)
        return;
    const float step = (maxStepMeters > 2.0f) ? maxStepMeters : 7.0f;

    std::vector<Vec3f> dense;
    dense.reserve(road->points.size() * 4u);
    dense.push_back(road->points[0]);

    for (size_t i = 1; i < road->points.size(); ++i)
    {
        const Vec3f a = road->points[i - 1u];
        const Vec3f b = road->points[i];
        const float dx = b.x - a.x;
        const float dz = b.z - a.z;
        const float distXZ = sqrtf(dx * dx + dz * dz);
        if (distXZ < 0.25f)
            continue;
        const uint32_t subdiv = (distXZ > step) ? static_cast<uint32_t>(ceilf(distXZ / step)) : 1u;
        for (uint32_t s = 1u; s <= subdiv; ++s)
        {
            const float t = static_cast<float>(s) / static_cast<float>(subdiv);
            const float px = a.x + dx * t;
            const float pz = a.z + dz * t;
            const float py = EvalBaseElevation(terrain, px, pz);
            dense.push_back({px, py, pz});
        }
    }

    if (dense.size() < 2u)
        return;
    dense[0].y = EvalBaseElevation(terrain, dense[0].x, dense[0].z);
    if (road->closedLoop)
        dense.back() = dense.front();

    // Smooth longitudinal elevation profile (4 iterations of [0.25, 0.5, 0.25] binomial filter).
    std::vector<float> tmpY(dense.size(), 0.0f);
    for (int iter = 0; iter < 4; ++iter)
    {
        if (road->closedLoop && dense.size() >= 4u)
        {
            const size_t uniqueCount = dense.size() - 1u;
            for (size_t i = 0; i < uniqueCount; ++i)
            {
                const size_t prev = (i + uniqueCount - 1u) % uniqueCount;
                const size_t next = (i + 1u) % uniqueCount;
                tmpY[i] = 0.25f * dense[prev].y + 0.5f * dense[i].y + 0.25f * dense[next].y;
            }
            for (size_t i = 0; i < uniqueCount; ++i)
                dense[i].y = tmpY[i];
            dense.back().y = dense.front().y;
        }
        else
        {
            tmpY[0] = dense[0].y;
            tmpY[dense.size() - 1u] = dense.back().y;
            for (size_t i = 1; i + 1u < dense.size(); ++i)
                tmpY[i] = 0.25f * dense[i - 1u].y + 0.5f * dense[i].y + 0.25f * dense[i + 1u].y;
            for (size_t i = 0; i < dense.size(); ++i)
                dense[i].y = tmpY[i];
        }
    }

    road->points = static_cast<std::vector<Vec3f>&&>(dense);
    RecomputeRoadArcLengthsAndBounds(road);
}

void BuildRoadSpatialHash(WorldTerrain* terrain)
{
    terrain->roadHashCols = 0;
    terrain->roadHashRows = 0;
    terrain->roadHashCellOffsets.clear();
    terrain->roadHashEntries.clear();
    if (!terrain || terrain->roads.empty())
        return;

    bool hasB = false;
    Vec3f bmin = {0.0f, 0.0f, 0.0f};
    Vec3f bmax = {0.0f, 0.0f, 0.0f};
    float maxHalfW = 8.0f;
    for (size_t ri = 0; ri < terrain->roads.size() && ri < 65535u; ++ri)
    {
        const RoadPolyline& r = terrain->roads[ri];
        if (r.points.size() < 2u)
            continue;
        ExpandBounds3(&bmin, &bmax, &hasB, r.bboxMin);
        ExpandBounds3(&bmin, &bmax, &hasB, r.bboxMax);
        if (0.5f * r.widthMeters > maxHalfW)
            maxHalfW = 0.5f * r.widthMeters;
    }
    if (!hasB)
        return;

    const float pad = maxHalfW + 8.0f;
    const float minX = bmin.x - pad;
    const float minZ = bmin.z - pad;
    const float maxX = bmax.x + pad;
    const float maxZ = bmax.z + pad;

    float cellMeters = 64.0f;
    const float maxSpan = fmaxf(maxX - minX, maxZ - minZ);
    if (maxSpan / cellMeters > 192.0f)
        cellMeters = ceilf(maxSpan / 192.0f);

    const uint32_t cols = static_cast<uint32_t>(ceilf((maxX - minX) / cellMeters)) + 1u;
    const uint32_t rows = static_cast<uint32_t>(ceilf((maxZ - minZ) / cellMeters)) + 1u;
    const size_t totalCells = static_cast<size_t>(cols) * rows;

    terrain->roadHashOriginX = minX;
    terrain->roadHashOriginZ = minZ;
    terrain->roadHashCellMeters = cellMeters;
    terrain->roadHashCols = cols;
    terrain->roadHashRows = rows;
    terrain->roadHashCellOffsets.assign(totalCells + 1u, 0u);

    const float invCell = 1.0f / cellMeters;

    // Pass 1: count segment overlaps per cell.
    for (size_t ri = 0; ri < terrain->roads.size() && ri < 65535u; ++ri)
    {
        const RoadPolyline& r = terrain->roads[ri];
        const float hw = 0.5f * r.widthMeters + 0.5f;
        for (size_t si = 0; si + 1u < r.points.size() && si < 65535u; ++si)
        {
            const Vec3f& a = r.points[si];
            const Vec3f& b = r.points[si + 1u];
            int32_t c0 = static_cast<int32_t>(floorf((fminf(a.x, b.x) - hw - minX) * invCell));
            int32_t c1 = static_cast<int32_t>(floorf((fmaxf(a.x, b.x) + hw - minX) * invCell));
            int32_t r0 = static_cast<int32_t>(floorf((fminf(a.z, b.z) - hw - minZ) * invCell));
            int32_t r1 = static_cast<int32_t>(floorf((fmaxf(a.z, b.z) + hw - minZ) * invCell));
            if (c0 < 0) c0 = 0;
            if (r0 < 0) r0 = 0;
            if (c1 >= static_cast<int32_t>(cols)) c1 = static_cast<int32_t>(cols) - 1;
            if (r1 >= static_cast<int32_t>(rows)) r1 = static_cast<int32_t>(rows) - 1;
            for (int32_t rr = r0; rr <= r1; ++rr)
                for (int32_t cc = c0; cc <= c1; ++cc)
                    ++terrain->roadHashCellOffsets[static_cast<size_t>(rr) * cols + static_cast<size_t>(cc) + 1u];
        }
    }

    // Prefix sum.
    for (size_t i = 1; i <= totalCells; ++i)
        terrain->roadHashCellOffsets[i] += terrain->roadHashCellOffsets[i - 1u];

    terrain->roadHashEntries.resize(terrain->roadHashCellOffsets[totalCells]);
    std::vector<uint32_t> writeCursor = terrain->roadHashCellOffsets;

    // Pass 2: scatter segment refs.
    for (size_t ri = 0; ri < terrain->roads.size() && ri < 65535u; ++ri)
    {
        const RoadPolyline& r = terrain->roads[ri];
        const float hw = 0.5f * r.widthMeters + 0.5f;
        for (size_t si = 0; si + 1u < r.points.size() && si < 65535u; ++si)
        {
            const Vec3f& a = r.points[si];
            const Vec3f& b = r.points[si + 1u];
            int32_t c0 = static_cast<int32_t>(floorf((fminf(a.x, b.x) - hw - minX) * invCell));
            int32_t c1 = static_cast<int32_t>(floorf((fmaxf(a.x, b.x) + hw - minX) * invCell));
            int32_t r0 = static_cast<int32_t>(floorf((fminf(a.z, b.z) - hw - minZ) * invCell));
            int32_t r1 = static_cast<int32_t>(floorf((fmaxf(a.z, b.z) + hw - minZ) * invCell));
            if (c0 < 0) c0 = 0;
            if (r0 < 0) r0 = 0;
            if (c1 >= static_cast<int32_t>(cols)) c1 = static_cast<int32_t>(cols) - 1;
            if (r1 >= static_cast<int32_t>(rows)) r1 = static_cast<int32_t>(rows) - 1;
            const RoadSpatialSegRef ref{static_cast<uint16_t>(ri), static_cast<uint16_t>(si)};
            for (int32_t rr = r0; rr <= r1; ++rr)
            {
                for (int32_t cc = c0; cc <= c1; ++cc)
                {
                    const size_t cellIdx = static_cast<size_t>(rr) * cols + static_cast<size_t>(cc);
                    terrain->roadHashEntries[writeCursor[cellIdx]++] = ref;
                }
            }
        }
    }
}
Vec3f ChoosePlayZoneFocus(const WorldTerrain& terrain, const WorldTerrainBuildOptions* opts)
{
    if (opts && opts->hasExplicitFocus)
    {
        Vec3f c = opts->explicitFocus;
        c.y = EvalBaseElevation(terrain, c.x, c.z);
        return c;
    }

    // 1. If non-zero Spline_Z / SplineGraph_Z world curves exist, center on the longest spline.
    int bestSpline = -1;
    size_t bestSplinePts = 0;
    for (size_t i = 0; i < terrain.splines.size(); ++i)
    {
        const WorldSpline& sp = terrain.splines[i];
        if (sp.points.size() >= 2u &&
            (fabsf(sp.points[0].x) > 1.0f || fabsf(sp.points[0].z) > 1.0f) &&
            sp.points.size() > bestSplinePts)
        {
            bestSplinePts = sp.points.size();
            bestSpline = static_cast<int>(i);
        }
    }
    if (bestSpline >= 0)
    {
        const WorldSpline& sp = terrain.splines[static_cast<size_t>(bestSpline)];
        Vec3f mid = sp.points[sp.points.size() / 2u];
        mid.y = EvalBaseElevation(terrain, mid.x, mid.z);
        return mid;
    }

    // 2. Cluster non-zero Node_Z anchors within 4 km so multi-node race/camp hubs win automatically.
    std::vector<Vec3f> candidates;
    for (size_t i = 0; i < terrain.nodeAnchors.size(); ++i)
    {
        const Vec3f& p = terrain.nodeAnchors[i].worldPos;
        if (fabsf(p.x) > 1.0f || fabsf(p.z) > 1.0f)
            candidates.push_back(p);
    }
    if (candidates.empty())
    {
        for (size_t i = 0; i < terrain.genWorld.locatorPositions.size(); ++i)
        {
            const Vec3f& p = terrain.genWorld.locatorPositions[i];
            if (fabsf(p.x) > 1.0f || fabsf(p.z) > 1.0f)
                candidates.push_back(p);
        }
    }
    if (!candidates.empty())
    {
        const float clusterRadSq = 4000.0f * 4000.0f;
        size_t bestCount = 0;
        Vec3f bestCentroid = candidates[0];
        for (size_t i = 0; i < candidates.size(); ++i)
        {
            size_t cnt = 0;
            double sx = 0.0, sz = 0.0;
            for (size_t j = 0; j < candidates.size(); ++j)
            {
                const float dx = candidates[j].x - candidates[i].x;
                const float dz = candidates[j].z - candidates[i].z;
                if (dx * dx + dz * dz <= clusterRadSq)
                {
                    ++cnt;
                    sx += candidates[j].x;
                    sz += candidates[j].z;
                }
            }
            if (cnt > bestCount)
            {
                bestCount = cnt;
                bestCentroid.x = static_cast<float>(sx / static_cast<double>(cnt));
                bestCentroid.z = static_cast<float>(sz / static_cast<double>(cnt));
                bestCentroid.y = EvalBaseElevation(terrain, bestCentroid.x, bestCentroid.z);
            }
        }
        return bestCentroid;
    }

    Vec3f origin = {0.0f, 0.0f, 0.0f};
    origin.y = EvalBaseElevation(terrain, 0.0f, 0.0f);
    return origin;
}

constexpr float kRoadPointSpacingMeters = 6.8f;

// The drivable roads that touch the square of half size `half` around the focus.
void CollectRoadSegments(const WorldTerrain& terrain, float half, std::vector<RawRoadSeg2D>* out)
{
    if (!terrain.ground)
        return;
    const retail_ground::RoadNetwork& network = terrain.ground->World()->roads;
    const Vec3f& c = terrain.focusCenter;
    std::vector<uint32_t> lines;
    network.Query(c.x - half, c.z - half, c.x + half, c.z + half, &lines);
    for (uint32_t index : lines)
    {
        const retail_ground::RoadNetwork::Polyline& line = network.Line(index);
        if (line.count < 2u || !IsDrivableGwRoadType(static_cast<uint8_t>(line.type)))
            continue;
        RawRoadSeg2D seg;
        seg.roadType = static_cast<uint8_t>(line.type);
        seg.flag80 = line.separate != 0u;
        seg.ix.resize(line.count);
        seg.iz.resize(line.count);
        for (uint32_t k = 0u; k < line.count; ++k)
        {
            const Vec2f p = network.Point(line, k);
            seg.ix[k] = static_cast<int32_t>(floorf(p.x * 4.0f + 0.5f));
            seg.iz[k] = static_cast<int32_t>(floorf(p.y * 4.0f + 0.5f));
        }
        out->push_back(static_cast<RawRoadSeg2D&&>(seg));
    }
}

// Chains raw 2D GwRoad_Z segments sharing exact integer (ix, iz) endpoints and builds sorted 3D RoadPolylines.
void ChainAndBuildActiveRoads(WorldTerrain* terrain, const std::vector<RawRoadSeg2D>& rawSegs,
                              uint32_t maxRoadCount, float half)
{
    terrain->roads.clear();

    // 1. Convert any WorldSpline curves inside the play zone into RoadPolylines first.
    const float maxPlayDist = half - 96.0f;
    for (size_t si = 0; si < terrain->splines.size(); ++si)
    {
        const WorldSpline& sp = terrain->splines[si];
        if (sp.points.size() < 2u)
            continue;
        bool inZone = true;
        for (size_t pi = 0; pi < sp.points.size(); ++pi)
        {
            if (fabsf(sp.points[pi].x - terrain->focusCenter.x) > maxPlayDist ||
                fabsf(sp.points[pi].z - terrain->focusCenter.z) > maxPlayDist)
            {
                inZone = false;
                break;
            }
        }
        if (!inZone)
            continue;

        RoadPolyline rp;
        rp.roadType = 4u;
        rp.widthMeters = 10.0f;
        if (!sp.segments.empty())
        {
            for (size_t gi = 0; gi < sp.segments.size(); ++gi)
            {
                const SplineSegmentRecord& seg = sp.segments[gi];
                if (seg.p0 >= sp.points.size() || seg.p1 >= sp.points.size())
                    continue;
                const Vec3f p0 = sp.points[seg.p0];
                const Vec3f p3 = sp.points[seg.p1];
                const bool hasCtrl = (seg.ctrl0 < sp.points.size() && seg.ctrl1 < sp.points.size());
                const Vec3f p1 = hasCtrl ? sp.points[seg.ctrl0] : p0;
                const Vec3f p2 = hasCtrl ? sp.points[seg.ctrl1] : p3;
                if (rp.points.empty())
                    rp.points.push_back(p0);
                constexpr int kSteps = 8;
                for (int s = 1; s <= kSteps; ++s)
                {
                    const float t = static_cast<float>(s) / static_cast<float>(kSteps);
                    const float u = 1.0f - t;
                    Vec3f pt;
                    if (hasCtrl)
                    {
                        pt.x = u * u * u * p0.x + 3.0f * u * u * t * p1.x + 3.0f * u * t * t * p2.x + t * t * t * p3.x;
                        pt.y = u * u * u * p0.y + 3.0f * u * u * t * p1.y + 3.0f * u * t * t * p2.y + t * t * t * p3.y;
                        pt.z = u * u * u * p0.z + 3.0f * u * u * t * p1.z + 3.0f * u * t * t * p2.z + t * t * t * p3.z;
                    }
                    else
                    {
                        pt.x = p0.x + (p3.x - p0.x) * t;
                        pt.y = p0.y + (p3.y - p0.y) * t;
                        pt.z = p0.z + (p3.z - p0.z) * t;
                    }
                    rp.points.push_back(pt);
                }
            }
        }
        else
        {
            rp.points = sp.points;
        }
        if (rp.points.size() >= 2u)
        {
            ResampleAndSmoothRoad(*terrain, &rp, kRoadPointSpacingMeters);
            if (rp.totalLengthMeters >= 80.0f)
                terrain->roads.push_back(static_cast<RoadPolyline&&>(rp));
        }
    }

    // 2. Chain connected GwRoad_Z segments sharing exact 20-bit integer (ix, iz) endpoints & roadType.
    if (!rawSegs.empty())
    {
        auto packEndpointKey = [](int32_t ix, int32_t iz, uint8_t rt) -> uint64_t {
            const uint64_t ux = static_cast<uint32_t>(ix) & 0xFFFFFFull;
            const uint64_t uz = static_cast<uint32_t>(iz) & 0xFFFFFFull;
            return (static_cast<uint64_t>(rt) << 48) | (ux << 24) | uz;
        };

        uint32_t hashPow2 = 16u;
        while (hashPow2 < static_cast<uint32_t>(rawSegs.size()) * 4u)
            hashPow2 <<= 1;
        const uint32_t hashMask = hashPow2 - 1u;
        auto hashEndpoint = [&](uint64_t key) -> uint32_t {
            key ^= key >> 33;
            key *= 0xff51afd7ed558ccdULL;
            key ^= key >> 33;
            return static_cast<uint32_t>(key) & hashMask;
        };

        struct EndpointNode
        {
            uint64_t key = 0;
            uint32_t segIdx = 0;
            int32_t next = -1;
        };
        std::vector<int32_t> bucketHeads(hashPow2, -1);
        std::vector<EndpointNode> nodes;
        nodes.reserve(rawSegs.size() * 2u);
        // Insert in reverse segment order so head-inserted singly-linked lists iterate in ascending `segIdx`!
        for (size_t rev = rawSegs.size(); rev > 0u; --rev)
        {
            const uint32_t si = static_cast<uint32_t>(rev - 1u);
            const RawRoadSeg2D& s = rawSegs[si];
            if (s.ix.size() < 2u)
                continue;
            const uint64_t kFront = packEndpointKey(s.ix.front(), s.iz.front(), s.roadType);
            const uint64_t kBack  = packEndpointKey(s.ix.back(), s.iz.back(), s.roadType);
            if (kBack != kFront)
            {
                const uint32_t hb = hashEndpoint(kBack);
                const int32_t ni = static_cast<int32_t>(nodes.size());
                nodes.push_back({kBack, si, bucketHeads[hb]});
                bucketHeads[hb] = ni;
            }
            const uint32_t hf = hashEndpoint(kFront);
            const int32_t ni = static_cast<int32_t>(nodes.size());
            nodes.push_back({kFront, si, bucketHeads[hf]});
            bucketHeads[hf] = ni;
        }

        std::vector<uint8_t> used(rawSegs.size(), 0u);
        std::vector<int32_t> chainIx;
        std::vector<int32_t> chainIz;

        for (size_t i = 0; i < rawSegs.size(); ++i)
        {
            if (used[i])
                continue;
            used[i] = 1u;
            const uint8_t rt = rawSegs[i].roadType;
            const bool fl80 = rawSegs[i].flag80;
            chainIx = rawSegs[i].ix;
            chainIz = rawSegs[i].iz;

            // Extend forward from (chainIx.back(), chainIz.back()), picking lowest unused segment index `j`.
            bool extended = true;
            while (extended)
            {
                extended = false;
                const int32_t tx = chainIx.back();
                const int32_t tz = chainIz.back();
                const uint64_t wantKey = packEndpointKey(tx, tz, rt);
                for (int32_t ni = bucketHeads[hashEndpoint(wantKey)]; ni >= 0; ni = nodes[static_cast<size_t>(ni)].next)
                {
                    if (nodes[static_cast<size_t>(ni)].key != wantKey)
                        continue;
                    const size_t j = nodes[static_cast<size_t>(ni)].segIdx;
                    if (used[j])
                        continue;
                    if (rawSegs[j].ix.front() == tx && rawSegs[j].iz.front() == tz)
                    {
                        used[j] = 1u;
                        for (size_t k = 1u; k < rawSegs[j].ix.size(); ++k)
                        {
                            chainIx.push_back(rawSegs[j].ix[k]);
                            chainIz.push_back(rawSegs[j].iz[k]);
                        }
                        extended = true;
                        break;
                    }
                    if (rawSegs[j].ix.back() == tx && rawSegs[j].iz.back() == tz)
                    {
                        used[j] = 1u;
                        for (size_t k = rawSegs[j].ix.size() - 1u; k > 0u; --k)
                        {
                            chainIx.push_back(rawSegs[j].ix[k - 1u]);
                            chainIz.push_back(rawSegs[j].iz[k - 1u]);
                        }
                        extended = true;
                        break;
                    }
                }
            }

            // Extend backward from (chainIx.front(), chainIz.front()), picking lowest unused segment index `j`.
            extended = true;
            while (extended)
            {
                extended = false;
                const int32_t hx = chainIx.front();
                const int32_t hz = chainIz.front();
                const uint64_t wantKey = packEndpointKey(hx, hz, rt);
                for (int32_t ni = bucketHeads[hashEndpoint(wantKey)]; ni >= 0; ni = nodes[static_cast<size_t>(ni)].next)
                {
                    if (nodes[static_cast<size_t>(ni)].key != wantKey)
                        continue;
                    const size_t j = nodes[static_cast<size_t>(ni)].segIdx;
                    if (used[j])
                        continue;
                    if (rawSegs[j].ix.back() == hx && rawSegs[j].iz.back() == hz)
                    {
                        used[j] = 1u;
                        std::vector<int32_t> nx;
                        std::vector<int32_t> nz;
                        nx.reserve(rawSegs[j].ix.size() + chainIx.size() - 1u);
                        nz.reserve(rawSegs[j].iz.size() + chainIz.size() - 1u);
                        for (size_t k = 0; k + 1u < rawSegs[j].ix.size(); ++k)
                        {
                            nx.push_back(rawSegs[j].ix[k]);
                            nz.push_back(rawSegs[j].iz[k]);
                        }
                        nx.insert(nx.end(), chainIx.begin(), chainIx.end());
                        nz.insert(nz.end(), chainIz.begin(), chainIz.end());
                        chainIx.swap(nx);
                        chainIz.swap(nz);
                        extended = true;
                        break;
                    }
                    if (rawSegs[j].ix.front() == hx && rawSegs[j].iz.front() == hz)
                    {
                        used[j] = 1u;
                        std::vector<int32_t> nx;
                        std::vector<int32_t> nz;
                        nx.reserve(rawSegs[j].ix.size() + chainIx.size() - 1u);
                        nz.reserve(rawSegs[j].iz.size() + chainIz.size() - 1u);
                        for (size_t k = rawSegs[j].ix.size(); k > 1u; --k)
                        {
                            nx.push_back(rawSegs[j].ix[k - 1u]);
                            nz.push_back(rawSegs[j].iz[k - 1u]);
                        }
                        nx.insert(nx.end(), chainIx.begin(), chainIx.end());
                        nz.insert(nz.end(), chainIz.begin(), chainIz.end());
                        chainIx.swap(nx);
                        chainIz.swap(nz);
                        extended = true;
                        break;
                    }
                }
            }

            if (chainIx.size() < 2u)
                continue;

            RoadPolyline rp;
            rp.roadType = rt;
            rp.flag80 = fl80;
            rp.closedLoop = (chainIx.size() >= 6u && chainIx.front() == chainIx.back() &&
                             chainIz.front() == chainIz.back());
            rp.widthMeters = RoadWidthForType(rt);
            rp.points.resize(chainIx.size());
            float rawChordLen = 0.0f;
            for (size_t k = 0; k < chainIx.size(); ++k)
            {
                const float wx = static_cast<float>(chainIx[k]) * 0.25f;
                const float wz = static_cast<float>(chainIz[k]) * 0.25f;
                rp.points[k] = {wx, EvalBaseElevation(*terrain, wx, wz), wz};
                if (k > 0u)
                {
                    const float dx = rp.points[k].x - rp.points[k - 1u].x;
                    const float dy = rp.points[k].y - rp.points[k - 1u].y;
                    const float dz = rp.points[k].z - rp.points[k - 1u].z;
                    rawChordLen += sqrtf(dx * dx + dy * dy + dz * dz);
                }
            }
            if (rawChordLen < 89.5f)
                continue;
            rp.totalLengthMeters = rawChordLen;
            terrain->roads.push_back(static_cast<RoadPolyline&&>(rp));
        }

        // Pre-cull distant minor chains before multi-pass ResampleAndSmoothRoad when hundreds of chains exist.
        const size_t splinePrefix = terrain->splines.size();
        const size_t smoothCap = (maxRoadCount > 0u) ? (static_cast<size_t>(maxRoadCount) + 20u) : 0u;
        if (smoothCap > 0u && terrain->roads.size() > splinePrefix + smoothCap)
        {
            const Vec3f focus = terrain->focusCenter;
            struct PreSortKey
            {
                bool likelyLong = false;
                float score = 0.0f;
                size_t idx = 0u;
            };
            std::vector<PreSortKey> pkeys;
            pkeys.reserve(terrain->roads.size());
            for (size_t i = 0u; i < terrain->roads.size(); ++i)
            {
                const RoadPolyline& r = terrain->roads[i];
                float bestSq = 1e30f;
                for (size_t p = 0u; p < r.points.size(); ++p)
                {
                    const float dx = r.points[p].x - focus.x;
                    const float dz = r.points[p].z - focus.z;
                    const float d2 = dx * dx + dz * dz;
                    if (d2 < bestSq)
                        bestSq = d2;
                }
                PreSortKey pk;
                pk.likelyLong = (r.totalLengthMeters >= 760.0f);
                pk.score = sqrtf(bestSq) - fminf(r.totalLengthMeters, 2500.0f) * 0.12f;
                pk.idx = i;
                pkeys.push_back(pk);
            }
            for (size_t i = 1u; i < pkeys.size(); ++i)
            {
                const PreSortKey cur = pkeys[i];
                size_t j = i;
                while (j > 0u &&
                       (cur.likelyLong != pkeys[j - 1u].likelyLong
                            ? (cur.likelyLong > pkeys[j - 1u].likelyLong)
                            : (cur.score < pkeys[j - 1u].score)))
                {
                    pkeys[j] = pkeys[j - 1u];
                    --j;
                }
                pkeys[j] = cur;
            }
            std::vector<RoadPolyline> trimmed;
            trimmed.reserve(smoothCap);
            for (size_t i = 0u; i < smoothCap && i < pkeys.size(); ++i)
                trimmed.push_back(static_cast<RoadPolyline&&>(terrain->roads[pkeys[i].idx]));
            terrain->roads.swap(trimmed);
        }

        size_t writeOut = 0u;
        for (size_t i = 0u; i < terrain->roads.size(); ++i)
        {
            RoadPolyline& rp = terrain->roads[i];
            if (!rp.cumulativeLengths.empty())
            {
                if (writeOut != i)
                    terrain->roads[writeOut] = static_cast<RoadPolyline&&>(rp);
                ++writeOut;
                continue;
            }
            ResampleAndSmoothRoad(*terrain, &rp, kRoadPointSpacingMeters);
            if (rp.totalLengthMeters >= 90.0f)
            {
                if (writeOut != i)
                    terrain->roads[writeOut] = static_cast<RoadPolyline&&>(rp);
                ++writeOut;
            }
        }
        terrain->roads.resize(writeOut);
    }

    if (terrain->roads.empty())
        return;

    // 3. Score and sort roads so `roads[0]` is a long (>= 800 m), smooth drivable road passing close to `focusCenter`.
    const Vec3f focus = terrain->focusCenter;
    auto minDistToFocus = [&](const RoadPolyline& r) -> float {
        float bestSq = 1e30f;
        for (size_t i = 0; i < r.points.size(); ++i)
        {
            const float dx = r.points[i].x - focus.x;
            const float dz = r.points[i].z - focus.z;
            const float d2 = dx * dx + dz * dz;
            if (d2 < bestSq)
                bestSq = d2;
        }
        return sqrtf(bestSq);
    };

    struct RoadSortKey
    {
        bool isLong = false;
        float score = 0.0f;
        size_t index = 0u;
    };
    std::vector<RoadSortKey> keys(terrain->roads.size());
    for (size_t i = 0; i < terrain->roads.size(); ++i)
    {
        const RoadPolyline& r = terrain->roads[i];
        keys[i].isLong = (r.totalLengthMeters >= 800.0f);
        keys[i].score = minDistToFocus(r) - fminf(r.totalLengthMeters, 2500.0f) * 0.12f;
        keys[i].index = i;
    }
    auto keyLess = [](const RoadSortKey& a, const RoadSortKey& b) -> bool {
        if (a.isLong != b.isLong)
            return a.isLong > b.isLong;
        return a.score < b.score;
    };
    for (size_t i = 1u; i < keys.size(); ++i)
    {
        const RoadSortKey cur = keys[i];
        size_t j = i;
        while (j > 0u && keyLess(cur, keys[j - 1u]))
        {
            keys[j] = keys[j - 1u];
            --j;
        }
        keys[j] = cur;
    }

    const size_t keepCount = (maxRoadCount > 0u && keys.size() > maxRoadCount)
                                 ? static_cast<size_t>(maxRoadCount)
                                 : keys.size();
    std::vector<RoadPolyline> sortedRoads;
    sortedRoads.reserve(keepCount);
    for (size_t i = 0; i < keepCount; ++i)
        sortedRoads.push_back(static_cast<RoadPolyline&&>(terrain->roads[keys[i].index]));
    terrain->roads.swap(sortedRoads);

    // Orient `roads[0]` so distance = 0 starts at the end closer to `focusCenter` (driving through the active zone).
    RoadPolyline& r0 = terrain->roads[0];
    if (!r0.closedLoop && r0.points.size() >= 2u)
    {
        const float dStart = (r0.points.front().x - focus.x) * (r0.points.front().x - focus.x) +
                             (r0.points.front().z - focus.z) * (r0.points.front().z - focus.z);
        const float dEnd = (r0.points.back().x - focus.x) * (r0.points.back().x - focus.x) +
                           (r0.points.back().z - focus.z) * (r0.points.back().z - focus.z);
        if (dEnd < dStart)
        {
            for (size_t lo = 0u, hi = r0.points.size() - 1u; lo < hi; ++lo, --hi)
            {
                const Vec3f tmp = r0.points[lo];
                r0.points[lo] = r0.points[hi];
                r0.points[hi] = tmp;
            }
            RecomputeRoadArcLengthsAndBounds(&r0);
        }
    }
}

bool IsWorldRecord(uint32_t classCrc, uint32_t linkId)
{
    return classCrc == kClassCrcGenWorldZ || classCrc == kClassCrcBinaryZ || classCrc == kClassCrcGwRoadZ ||
           classCrc == kClassCrcSplineZ || classCrc == kClassCrcSplineGraphZ || classCrc == kClassCrcNodeZ ||
           classCrc == kClassCrcMaterialAnimZ ||
           (classCrc == kClassCrcUserDefineZ && linkId == kGroundColourScriptId);
}

bool ProcessTerrainRecord(WorldTerrain* out, const uint8_t* rec, size_t availBytes, size_t recFileOffset,
                          bool legacy07, size_t* recordStepOut, std::vector<uint8_t>* unpackScratch,
                          DeferredGwRoadRef* gwRoadRef,
                          std::vector<Format6ElevationGrid>* pendingGrids)
{
    if (availBytes < kDpcRecordHeaderBytes)
    {
        ++out->framingErrors;
        return false;
    }
    const uint32_t dataSize   = ReadLe32(rec + 0x00u);
    const uint32_t headerSize = ReadLe32(rec + 0x04u);
    const uint32_t unpSize    = ReadLe32(rec + 0x08u);
    const uint32_t cmpSize    = ReadLe32(rec + 0x0Cu);
    const uint32_t classCrc   = ReadLe32(rec + 0x10u);
    const uint32_t linkId     = ReadLe32(rec + 0x14u);

    if (dataSize > availBytes - kDpcRecordHeaderBytes || headerSize > dataSize)
    {
        ++out->framingErrors;
        return false;
    }
    const size_t rawBodyBytes = static_cast<size_t>(dataSize - headerSize);
    if (cmpSize != 0u)
    {
        if (cmpSize != rawBodyBytes)
        {
            ++out->framingErrors;
            return false;
        }
    }
    else if (unpSize != rawBodyBytes)
    {
        ++out->framingErrors;
        return false;
    }

    *recordStepOut = kDpcRecordHeaderBytes + static_cast<size_t>(dataSize);

    const uint8_t* hdrPtr = rec + kDpcRecordHeaderBytes;
    const uint8_t* rawBodyPtr = hdrPtr + headerSize;
    const bool hasBody = (unpSize > 0u || cmpSize > 0u);

    if (classCrc == kClassCrcBitmapZ)
        ++out->bitmapCount;
    else if (classCrc == kClassCrcMaterialZ && hasBody)
        ++out->materialCount;

    if (!IsWorldRecord(classCrc, linkId))
        return true;

    const uint8_t* bodyPtr = nullptr;
    if (hasBody)
    {
        if (cmpSize != 0u)
        {
            unpackScratch->resize(unpSize);
            if (!DpcDecodeRS(rawBodyPtr, cmpSize, unpackScratch->data(), unpSize))
            {
                ++out->decompressionErrors;
                return true;
            }
            bodyPtr = unpackScratch->data();
        }
        else
        {
            bodyPtr = rawBodyPtr;
        }
    }

    if (classCrc == kClassCrcGenWorldZ)
    {
        out->genWorld.linkId = linkId;
        if (headerSize > 0u && !out->genWorld.header.valid)
        {
            size_t consumed = 0;
            if (!ParseObjectHeaderPayload(hdrPtr, headerSize, &out->genWorld.header, &consumed, legacy07) ||
                consumed != headerSize)
                ++out->payloadParseErrors;
        }
        if (hasBody && !out->genWorld.loaded)
        {
            if (ParseGenWorldPayload(bodyPtr, unpSize, &out->genWorld))
                out->hasGenWorld = true;
            else
                ++out->payloadParseErrors;
        }
    }
    else if (classCrc == kClassCrcBinaryZ)
    {
        TerrainBinaryGridInfo* info = nullptr;
        for (size_t i = 0; i < out->binaryGrids.size(); ++i)
        {
            if (out->binaryGrids[i].linkId == linkId)
            {
                info = &out->binaryGrids[i];
                break;
            }
        }
        if (!info)
        {
            TerrainBinaryGridInfo fresh;
            fresh.linkId = linkId;
            out->binaryGrids.push_back(fresh);
            info = &out->binaryGrids.back();
        }
        if (headerSize == 4u && !legacy07)
            info->nameCrc = ReadLe32(hdrPtr);
        if (hasBody && info->payloadBytes == 0u)
        {
            Format6ElevationGrid candidateGrid;
            const uint32_t candWidth = (unpSize >= 28u) ? ReadLe32(bodyPtr + 4u) : 0u;
            const float candMaxQ = (unpSize >= 28u) ? ReadLeF32(bodyPtr + 20u) : 0.0f;
            const bool isExplicitContinentalSlot =
                out->genWorld.loaded && !out->genWorld.binaryLinkIds.empty() &&
                out->genWorld.binaryLinkIds[0] == linkId;

            bool wantElevationStream = false;
            if (isExplicitContinentalSlot)
            {
                wantElevationStream = (unpSize >= 28u) && (candWidth >= 256u);
            }
            else if (!out->genWorld.loaded || out->genWorld.binaryLinkIds.empty())
            {
                wantElevationStream =
                    (unpSize >= 28u) &&
                    (candWidth >= 512u) &&
                    (candMaxQ >= 1000.0f) &&
                    (!out->continentalGrid.IsValid() || candWidth > out->continentalGrid.info.width);
            }

            const int groundSlot = FindGroundSlotByLinkId(out->genWorld, linkId);
            const bool wantSecondaryStream =
                !wantElevationStream &&
                (unpSize >= 28u) &&
                ((groundSlot >= 0) ||
                 (!out->genWorld.loaded && pendingGrids != nullptr &&
                  candWidth >= 32u && candWidth <= 1024u && unpSize <= 524288u));

            const bool retainGridStream = wantElevationStream || wantSecondaryStream;
            if (!ParseBinaryGridPayload(bodyPtr, unpSize, info, retainGridStream ? &candidateGrid : nullptr))
            {
                // Non-grid Binary_Z payloads (e.g. raw config blobs) still have valid `u32 payloadBytes + raw` framing.
                if (unpSize >= 4u && ReadLe32(bodyPtr) == unpSize - 4u)
                    info->payloadBytes = unpSize - 4u;
                else
                    ++out->payloadParseErrors;
            }
            else if (retainGridStream && candidateGrid.IsValid())
            {
                candidateGrid.info.linkId = linkId;
                candidateGrid.info.nameCrc = info->nameCrc;
                if (groundSlot >= 0)
                    out->groundGrids[static_cast<size_t>(groundSlot)] = candidateGrid;
                if (wantElevationStream)
                {
                    if (!out->genWorld.loaded && pendingGrids != nullptr &&
                        out->continentalGrid.IsValid() && out->continentalGrid.info.width <= 1024u)
                    {
                        pendingGrids->push_back(static_cast<Format6ElevationGrid&&>(out->continentalGrid));
                    }
                    out->continentalGrid = static_cast<Format6ElevationGrid&&>(candidateGrid);
                }
                else if (groundSlot < 0 && pendingGrids != nullptr)
                {
                    pendingGrids->push_back(static_cast<Format6ElevationGrid&&>(candidateGrid));
                }
            }
        }
        out->binaryGridCount = static_cast<uint32_t>(out->binaryGrids.size());
    }
    else if (classCrc == kClassCrcUserDefineZ)
    {
        if (hasBody)
            out->groundColourScript.assign(reinterpret_cast<const char*>(bodyPtr), unpSize);
    }
    else if (classCrc == kClassCrcGwRoadZ)
    {
        out->gwRoadLinkId = linkId;
        if (hasBody && out->rawRoadSegmentCount == 0u)
        {
            if (!ScanGwRoadPayload(bodyPtr, unpSize, out))
            {
                ++out->payloadParseErrors;
            }
            else if (gwRoadRef)
            {
                gwRoadRef->valid = true;
                gwRoadRef->linkId = linkId;
                gwRoadRef->bodyOffset = recFileOffset + kDpcRecordHeaderBytes + headerSize;
                gwRoadRef->unpSize = unpSize;
                gwRoadRef->cmpSize = cmpSize;
            }
        }
    }
    else if (classCrc == kClassCrcSplineZ || classCrc == kClassCrcSplineGraphZ)
    {
        WorldSpline* sp = nullptr;
        for (size_t i = 0; i < out->splines.size(); ++i)
        {
            if (out->splines[i].linkId == linkId)
            {
                sp = &out->splines[i];
                break;
            }
        }
        if (!sp)
        {
            WorldSpline fresh;
            fresh.linkId = linkId;
            fresh.isGraph = (classCrc == kClassCrcSplineGraphZ);
            out->splines.push_back(fresh);
            sp = &out->splines.back();
        }
        if (headerSize > 0u && !sp->header.valid)
        {
            size_t consumed = 0;
            ParseObjectHeaderPayload(hdrPtr, headerSize, &sp->header, &consumed, legacy07);
        }
        if (hasBody && sp->points.empty() && !legacy07)
        {
            if (!ParseSplinePayload(bodyPtr, unpSize, sp, classCrc == kClassCrcSplineGraphZ))
                ++out->payloadParseErrors;
        }
        out->splineCount = static_cast<uint32_t>(out->splines.size());
    }
    else if (classCrc == kClassCrcNodeZ)
    {
        if (hasBody)
        {
            ++out->nodeCount;
            // Node_Z::Load (0x00771D20): 10 u32 links (40B) + 0x82B local node state + 0x40B world Mat4 (234B prefix).
            if (!legacy07 && unpSize >= 40u + 0x82u + 0x40u)
            {
                const uint8_t* wm = bodyPtr + 40u + 0x82u;
                const Vec3f pos = {ReadLeF32(wm + 48u), ReadLeF32(wm + 52u), ReadLeF32(wm + 56u)};
                if (isfinite(pos.x) && isfinite(pos.y) && isfinite(pos.z) &&
                    (fabsf(pos.x) > 1e-3f || fabsf(pos.y) > 1e-3f || fabsf(pos.z) > 1e-3f))
                {
                    out->nodeAnchors.push_back(WorldNodeAnchor{linkId, pos});
                }
            }
        }
    }
    else if (classCrc == kClassCrcMaterialAnimZ)
    {
        if (hasBody && !legacy07)
        {
            uint32_t matLink = 0;
            if (ParseMaterialAnimPayload(bodyPtr, unpSize, &matLink))
            {
                bool exists = false;
                for (size_t i = 0; i < out->materialAnimLinks.size(); ++i)
                {
                    if (out->materialAnimLinks[i].animLinkId == linkId)
                    {
                        out->materialAnimLinks[i].materialLinkId = matLink;
                        exists = true;
                        break;
                    }
                }
                if (!exists)
                    out->materialAnimLinks.push_back(TerrainMaterialAnimLink{linkId, matLink});
                out->materialAnimCount = static_cast<uint32_t>(out->materialAnimLinks.size());
            }
            else
            {
                ++out->payloadParseErrors;
            }
        }
    }

    return true;
}

// Lays out the drivable roads around the focus.
void BuildRoadsAroundFocus(WorldTerrain* terrain, const WorldTerrainBuildOptions& opts)
{
    const float half = ClampF(opts.playZoneHalfExtentMeters, 512.0f, 4096.0f);
    std::vector<RawRoadSeg2D> segments;
    CollectRoadSegments(*terrain, half, &segments);
    ChainAndBuildActiveRoads(terrain, segments, opts.maxRoadCount, half);
    BuildRoadSpatialHash(terrain);
    SampleTerrainHeight(*terrain, terrain->focusCenter.x, terrain->focusCenter.z, &terrain->focusCenter.y);
}

bool FinalizeLoadedWorldTerrain(WorldTerrain* out, const uint8_t* gwRoadBodyPtr, size_t gwRoadBodySize,
                                const WorldTerrainBuildOptions* opts,
                                std::vector<uint8_t>* ownedGwRoadBuf = nullptr,
                                std::vector<Format6ElevationGrid>* pendingGrids = nullptr,
                                const std::function<bool()>* loadRoads = nullptr) // fills ownedGwRoadBuf
{
    WorldTerrainBuildOptions effOpts;
    if (opts)
        effOpts = *opts;

    // Bind the Binary_Z grids that arrived prior to GenWorld_Z in the DPC stream.
    if (pendingGrids)
    {
        for (const Format6ElevationGrid& grid : *pendingGrids)
        {
            const int slot = FindGroundSlotByLinkId(out->genWorld, grid.info.linkId);
            if (slot >= 0)
                out->groundGrids[static_cast<size_t>(slot)] = grid;
        }
        std::vector<Format6ElevationGrid>().swap(*pendingGrids);
    }
    if (!out->continentalGrid.IsValid())
        out->continentalGrid = out->groundGrids[0];

    if (!out->continentalGrid.IsValid())
    {
        if (ownedGwRoadBuf)
            std::vector<uint8_t>().swap(*ownedGwRoadBuf);
        out->hasTerrain = false;
        if (effOpts.fallbackToProcedural)
        {
            const Vec3f focus = effOpts.hasExplicitFocus ? effOpts.explicitFocus : Vec3f{0.0f, 0.0f, 0.0f};
            return BuildProceduralTerrain(focus, effOpts.playZoneHalfExtentMeters, 0x4655454Cu, out);
        }
        return false;
    }

    out->hasTerrain = true;
    out->isProcedural = false;

    out->groundGrids[0] = out->continentalGrid;
    auto ground = std::make_shared<retail_ground::GroundWorld>();
    // The landscape (maps, flats, lakes) only computes and the roads are mostly read: the two run side by side and
    // share nothing.
    const uint32_t began = io_meter::Now();
    SideThread landscape(
        "fuelgx_landscape",
        [&]
        {
            ground->InitLandscape(out->genWorld.noiseSeed, out->genWorld.flatPlaceRecords.data(),
                                  out->genWorld.flatPlaceRecords.size() / retail_ground::GroundWorld::kFlatPlaceBytes,
                                  out->groundGrids, kGroundGridSlotCount);
            out->landscapeMicros = io_meter::Now() - began;
        });
    if (loadRoads)
    {
        if (!(*loadRoads)())
            return false;
        gwRoadBodyPtr = ownedGwRoadBuf->empty() ? nullptr : ownedGwRoadBuf->data();
        gwRoadBodySize = ownedGwRoadBuf->size();
    }
    if (gwRoadBodyPtr && gwRoadBodySize > 0u && !ground->InitRoads(gwRoadBodyPtr, gwRoadBodySize))
        ++out->payloadParseErrors;
    out->roadsMicros = io_meter::Now() - began;
    if (ownedGwRoadBuf)
        std::vector<uint8_t>().swap(*ownedGwRoadBuf);
    landscape.Join();
    std::vector<uint8_t>().swap(out->genWorld.flatPlaceRecords);
    if (!out->groundColourScript.empty() &&
        !ground->InitColours(out->groundColourScript.data(), out->groundColourScript.size()))
        ++out->payloadParseErrors;
    std::string().swap(out->groundColourScript);
    out->ground = std::make_shared<retail_ground::Ground>(ground);

    float minY = 1e30f;
    float maxY = -1e30f;
    for (uint32_t sz = 0; sz < out->continentalGrid.info.height; sz += 64u)
    {
        for (uint32_t sx = 0; sx < out->continentalGrid.info.width; sx += 64u)
        {
            const float h = static_cast<float>(out->continentalGrid.SampleRawTexel(sx, sz)) *
                            (kFuelContinentVerticalMeters / out->continentalGrid.info.maxQuantValue);
            if (h < minY) minY = h;
            if (h > maxY) maxY = h;
        }
    }
    out->worldMin = {-0.5f * kFuelContinentSpanMeters, minY, -0.5f * kFuelContinentSpanMeters};
    out->worldMax = {+0.5f * kFuelContinentSpanMeters, maxY, +0.5f * kFuelContinentSpanMeters};

    out->focusCenter = ChoosePlayZoneFocus(*out, &effOpts);
    BuildRoadsAroundFocus(out, effOpts);
    return true;
}

uint32_t HashGrid2D(int32_t x, int32_t z, uint32_t seed)
{
    uint32_t h = seed ^ (static_cast<uint32_t>(x) * 0x9E3779B1u) ^ (static_cast<uint32_t>(z) * 0x85EBCA77u);
    h ^= h >> 16;
    h *= 0x7FEB352Du;
    h ^= h >> 15;
    h *= 0x846CA68Bu;
    h ^= h >> 16;
    return h;
}

float ValueNoise2D(float x, float z, uint32_t seed)
{
    const float fx = floorf(x);
    const float fz = floorf(z);
    const int32_t ix = static_cast<int32_t>(fx);
    const int32_t iz = static_cast<int32_t>(fz);
    const float tx = x - fx;
    const float tz = z - fz;
    const float ux = tx * tx * (3.0f - 2.0f * tx);
    const float uz = tz * tz * (3.0f - 2.0f * tz);

    auto toSignedUnit = [](uint32_t h) -> float {
        return static_cast<float>(h & 0xFFFFFFu) * (2.0f / 16777215.0f) - 1.0f;
    };
    const float v00 = toSignedUnit(HashGrid2D(ix, iz, seed));
    const float v10 = toSignedUnit(HashGrid2D(ix + 1, iz, seed));
    const float v01 = toSignedUnit(HashGrid2D(ix, iz + 1, seed));
    const float v11 = toSignedUnit(HashGrid2D(ix + 1, iz + 1, seed));
    const float a = v00 + (v10 - v00) * ux;
    const float b = v01 + (v11 - v01) * ux;
    return a + (b - a) * uz;
}

float EvalProceduralDesertHeight(float lx, float lz, float halfExtent, uint32_t seed)
{
    // Multi-octave desert basin + terraced sandstone mesas + central canyon wash.
    const float s1 = 1.0f / 420.0f;
    float fbm = 0.0f;
    float amp = 1.0f;
    float freq = s1;
    for (int o = 0; o < 4; ++o)
    {
        fbm += amp * ValueNoise2D(lx * freq, lz * freq, seed + static_cast<uint32_t>(o) * 1013u);
        freq *= 2.07f;
        amp *= 0.48f;
    }

    // Flat-topped mesa terrace shaping on outer hills.
    const float radial = sqrtf(lx * lx + lz * lz) / fmaxf(halfExtent, 256.0f);
    const float rimRise = ClampF((radial - 0.58f) * 2.4f, 0.0f, 1.0f);
    float mesa = ClampF(fbm * 0.6f + 0.5f, 0.0f, 1.0f);
    mesa = floorf(mesa * 4.0f) * 0.25f + 0.25f * powf((mesa * 4.0f) - floorf(mesa * 4.0f), 2.2f);

    // Winding dry canyon wash curving gently across the basin.
    const float washCenterX = 0.22f * halfExtent * sinf(lz / fmaxf(halfExtent * 0.42f, 120.0f));
    const float washDist = fabsf(lx - washCenterX) / 95.0f;
    const float canyonDip = -14.0f * expf(-washDist * washDist);

    return 48.0f + fbm * 24.0f + rimRise * mesa * 68.0f + canyonDip;
}

// O(1) 3x3 spatial-hash road corridor clearance query: returns true when an active road segment lies within
// `maxExtraMarginMeters` outside any road's half-width, writing `distToCenterline - roadHalfWidth` (<= 0 on road).
bool QueryRoadCorridorClearance(const WorldTerrain& t, float x, float z, float maxExtraMarginMeters,
                                float* outEdgeClearanceMeters, uint8_t* outNearestRoadType = nullptr,
                                Vec2f* outRoadTangentXZ = nullptr, Vec2f* outNearestCenterXZ = nullptr,
                                float* outNearestHalfWidth = nullptr)
{
    if (t.roads.empty() || t.roadHashCols == 0u || t.roadHashRows == 0u || !(t.roadHashCellMeters > 0.0f))
        return false;

    const float invCell = 1.0f / t.roadHashCellMeters;
    const float reach = fmaxf(maxExtraMarginMeters, 0.0f);
    int32_t c0 = static_cast<int32_t>(floorf((x - reach - t.roadHashOriginX) * invCell));
    int32_t c1 = static_cast<int32_t>(floorf((x + reach - t.roadHashOriginX) * invCell));
    int32_t r0 = static_cast<int32_t>(floorf((z - reach - t.roadHashOriginZ) * invCell));
    int32_t r1 = static_cast<int32_t>(floorf((z + reach - t.roadHashOriginZ) * invCell));
    if (c1 < 0 || r1 < 0 ||
        c0 >= static_cast<int32_t>(t.roadHashCols) ||
        r0 >= static_cast<int32_t>(t.roadHashRows))
    {
        return false;
    }
    if (c0 < 0) c0 = 0;
    if (r0 < 0) r0 = 0;
    if (c1 >= static_cast<int32_t>(t.roadHashCols)) c1 = static_cast<int32_t>(t.roadHashCols) - 1;
    if (r1 >= static_cast<int32_t>(t.roadHashRows)) r1 = static_cast<int32_t>(t.roadHashRows) - 1;

    float bestClearance = maxExtraMarginMeters + 1.0f;
    uint8_t bestType = 0u;
    Vec2f bestTan = {0.0f, 1.0f};
    Vec2f bestCenter = {x, z};
    float bestHalfW = 4.5f;
    bool found = false;

    for (int32_t rr = r0; rr <= r1; ++rr)
    {
        for (int32_t cc = c0; cc <= c1; ++cc)
        {
            const size_t cellIdx = static_cast<size_t>(rr) * t.roadHashCols + static_cast<size_t>(cc);
            const uint32_t beg = t.roadHashCellOffsets[cellIdx];
            const uint32_t end = t.roadHashCellOffsets[cellIdx + 1u];
            for (uint32_t ei = beg; ei < end; ++ei)
            {
                const RoadSpatialSegRef ref = t.roadHashEntries[ei];
                const RoadPolyline& road = t.roads[ref.roadIndex];
                const Vec3f& a = road.points[ref.segIndex];
                const Vec3f& b = road.points[ref.segIndex + 1u];
                const float abx = b.x - a.x;
                const float abz = b.z - a.z;
                const float abLenSq = abx * abx + abz * abz;
                float s = 0.0f;
                if (abLenSq > 1e-6f)
                    s = ClampF(((x - a.x) * abx + (z - a.z) * abz) / abLenSq, 0.0f, 1.0f);
                const float px = a.x + abx * s;
                const float pz = a.z + abz * s;
                const float dx = x - px;
                const float dz = z - pz;
                const float halfW = 0.5f * road.widthMeters;
                const float maxDist = halfW + maxExtraMarginMeters;
                const float distSq = dx * dx + dz * dz;
                if (distSq <= maxDist * maxDist)
                {
                    const float clearance = sqrtf(distSq) - halfW;
                    if (!found || clearance < bestClearance)
                    {
                        found = true;
                        bestClearance = clearance;
                        bestType = road.roadType;
                        bestCenter = {px, pz};
                        bestHalfW = halfW;
                        if (abLenSq > 1e-6f)
                        {
                            const float invL = 1.0f / sqrtf(abLenSq);
                            bestTan = {abx * invL, abz * invL};
                        }
                    }
                }
            }
        }
    }

    if (found)
    {
        if (outEdgeClearanceMeters)
            *outEdgeClearanceMeters = bestClearance;
        if (outNearestRoadType)
            *outNearestRoadType = bestType;
        if (outRoadTangentXZ)
            *outRoadTangentXZ = bestTan;
        if (outNearestCenterXZ)
            *outNearestCenterXZ = bestCenter;
        if (outNearestHalfWidth)
            *outNearestHalfWidth = bestHalfW;
    }
    return found;
}

} // namespace

// ---------------------------------------------------------------------------------------------------------
// Format-6 grid sampling & MaterialAnim resolution
// ---------------------------------------------------------------------------------------------------------

uint32_t Format6ElevationGrid::SampleRawTexel(uint32_t ix, uint32_t iz) const
{
    if (!IsValid())
        return 0u;
    if (ix >= info.width)
        ix = info.width - 1u;
    if (iz >= info.height)
        iz = info.height - 1u;

    const uint32_t bx = ix >> 2;
    const uint32_t bz = iz >> 2;
    const uint32_t lx = ix & 3u;
    const uint32_t lz = iz & 3u;
    const uint32_t k = (lz << 2) | lx;

    const uint8_t* bytes = stream->data();
    const size_t entryOff = static_cast<size_t>(blockTableOffset) +
                            (static_cast<size_t>(bz) * blockCols + bx) * 4u;
    const uint32_t entry = ReadLe32(bytes + entryOff);
    const uint32_t baseVal = entry & 0xFFFu;
    const uint32_t dictIdx = entry >> 12;

    uint32_t delta = 0u;
    if (dictIdx < info.count4BitBlocks)
    {
        const uint8_t packed = bytes[static_cast<size_t>(dict4Offset) + static_cast<size_t>(dictIdx) * 8u + (k >> 1)];
        delta = (k & 1u) ? (packed & 0x0Fu) : (packed >> 4);
    }
    else
    {
        const uint32_t idx8 = dictIdx - info.count4BitBlocks;
        if (idx8 < dict8BlockCount)
            delta = bytes[static_cast<size_t>(dict8Offset) + static_cast<size_t>(idx8) * 16u + k];
    }
    return baseVal + delta;
}

float Format6ElevationGrid::SampleWorldMeters(float worldX, float worldZ) const
{
    if (!IsValid())
        return 0.0f;
    const float w = static_cast<float>(info.width);
    const float h = static_cast<float>(info.height);
    const float gx = ClampF(worldX * (w / kFuelContinentSpanMeters) + 0.5f * w, 0.0f, w - 1.0f);
    const float gz = ClampF(worldZ * (h / kFuelContinentSpanMeters) + 0.5f * h, 0.0f, h - 1.0f);

    const uint32_t x0 = static_cast<uint32_t>(gx);
    const uint32_t z0 = static_cast<uint32_t>(gz);
    const uint32_t x1 = (x0 + 1u < info.width) ? (x0 + 1u) : x0;
    const uint32_t z1 = (z0 + 1u < info.height) ? (z0 + 1u) : z0;
    const float tx = gx - static_cast<float>(x0);
    const float tz = gz - static_cast<float>(z0);

    const float s00 = static_cast<float>(SampleRawTexel(x0, z0));
    const float s10 = static_cast<float>(SampleRawTexel(x1, z0));
    const float s01 = static_cast<float>(SampleRawTexel(x0, z1));
    const float s11 = static_cast<float>(SampleRawTexel(x1, z1));

    const float s0 = s00 + (s10 - s00) * tx;
    const float s1 = s01 + (s11 - s01) * tx;
    const float raw = s0 + (s1 - s0) * tz;
    return raw * (kFuelContinentVerticalMeters / info.maxQuantValue);
}

uint32_t WorldTerrain::ResolveMaterialLinkId(uint32_t linkId) const
{
    if (!linkId)
        return 0u;
    for (size_t i = 0; i < materialAnimLinks.size(); ++i)
    {
        if (materialAnimLinks[i].animLinkId == linkId && materialAnimLinks[i].materialLinkId != 0u)
            return materialAnimLinks[i].materialLinkId;
    }
    return linkId;
}

const Format6ElevationGrid* WorldTerrain::GetBiomeGridBySlot(uint32_t genWorldBinarySlot) const
{
    if (genWorldBinarySlot >= kGroundGridSlotCount || !groundGrids[genWorldBinarySlot].IsValid())
        return nullptr;
    return &groundGrids[genWorldBinarySlot];
}

// ---------------------------------------------------------------------------------------------------------
// Direct binary payload parsers
// ---------------------------------------------------------------------------------------------------------

void DecodeGwRoadPackedVertex(const uint8_t packed5[5], int32_t* outIx, int32_t* outIz,
                              float* outWorldX, float* outWorldZ)
{
    const uint32_t rawX = ((static_cast<uint32_t>(packed5[0]) << 12) |
                           (static_cast<uint32_t>(packed5[1]) << 4) |
                           (static_cast<uint32_t>(packed5[2]) >> 4)) & 0xFFFFFu;
    const uint32_t rawZ = (((static_cast<uint32_t>(packed5[2]) & 0x0Fu) << 16) |
                           (static_cast<uint32_t>(packed5[3]) << 8) |
                           static_cast<uint32_t>(packed5[4])) & 0xFFFFFu;

    const int32_t ix = (rawX & 0x80000u) ? static_cast<int32_t>(rawX | 0xFFF00000u) : static_cast<int32_t>(rawX);
    const int32_t iz = (rawZ & 0x80000u) ? static_cast<int32_t>(rawZ | 0xFFF00000u) : static_cast<int32_t>(rawZ);

    if (outIx) *outIx = ix;
    if (outIz) *outIz = iz;
    if (outWorldX) *outWorldX = static_cast<float>(ix) * 0.25f;
    if (outWorldZ) *outWorldZ = static_cast<float>(iz) * 0.25f;
}

bool ParseBinaryGridPayload(const uint8_t* data, size_t size, TerrainBinaryGridInfo* infoOut,
                            Format6ElevationGrid* gridOut)
{
    if (!data || !infoOut || size < 28u)
        return false;
    ByteReader r{data, size, 0};

    uint32_t payloadBytes = 0;
    if (!r.u32(&payloadBytes) || static_cast<size_t>(payloadBytes) != size - 4u || payloadBytes < 28u)
        return false;

    uint32_t width = 0, height = 0, tag = 0, count4 = 0, dictWords = 0;
    float hint = 0.0f, maxQuant = 0.0f;
    if (!r.u32(&width) || !r.u32(&height) || !r.f32(&hint) || !r.u32(&tag) ||
        !r.f32(&maxQuant) || !r.u32(&count4) || !r.u32(&dictWords))
        return false;

    if (width < 4u || height < 4u || (width & 3u) != 0u || (height & 3u) != 0u ||
        width > 65536u || height > 65536u || !(maxQuant > 0.0f))
        return false;

    const uint64_t streamBytes = static_cast<uint64_t>(payloadBytes - 20u);
    const uint64_t blockCols = width >> 2;
    const uint64_t blockRows = height >> 2;
    const uint64_t blockTableOffset = 4ull + static_cast<uint64_t>(dictWords) * 4ull;
    const uint64_t blockTableBytes = blockCols * blockRows * 4ull;
    const uint64_t dict4Offset = 8ull;
    const uint64_t dict4Bytes = static_cast<uint64_t>(count4) * 8ull;

    if (dict4Offset + dict4Bytes > blockTableOffset)
        return false;
    const uint64_t dict8Bytes = blockTableOffset - (dict4Offset + dict4Bytes);
    if ((dict8Bytes & 15ull) != 0ull)
        return false;
    if (blockTableOffset + blockTableBytes != streamBytes)
        return false;

    infoOut->payloadBytes = payloadBytes;
    infoOut->width = width;
    infoOut->height = height;
    infoOut->bytesPerSampleHint = hint;
    infoOut->formatTag = tag;
    infoOut->maxQuantValue = maxQuant;
    infoOut->count4BitBlocks = count4;
    infoOut->dictWords = dictWords;
    infoOut->validFormat6 = true;

    if (gridOut)
    {
        gridOut->info = *infoOut;
        gridOut->blockCols = static_cast<uint32_t>(blockCols);
        gridOut->blockRows = static_cast<uint32_t>(blockRows);
        gridOut->dict4Offset = static_cast<uint32_t>(dict4Offset);
        gridOut->dict8Offset = static_cast<uint32_t>(dict4Offset + dict4Bytes);
        gridOut->dict8BlockCount = static_cast<uint32_t>(dict8Bytes >> 4);
        gridOut->blockTableOffset = static_cast<uint32_t>(blockTableOffset);
        const std::shared_ptr<BigBytes> stream = std::make_shared<BigBytes>();
        stream->resize(static_cast<size_t>(streamBytes));
        memcpy(stream->data(), data + 24u, stream->size());
        if (stream->size() >= kBigBlockBytes)
            LogBigBlock("height grid", stream->data(), stream->size());
        gridOut->stream = stream;
    }
    return true;
}

bool ParseGenWorldPayload(const uint8_t* data, size_t size, GenWorldInfo* out)
{
    if (!data || !out)
        return false;
    ByteReader r{data, size, 0};

    if (!r.u32(&out->subRootNodeLinkId) || !r.u32(&out->configBinaryLinkId) || !r.u32(&out->gwRoadLinkId))
        return false;

    uint32_t binCount = 0;
    if (!r.u32(&binCount) || binCount > 64u || !r.has(static_cast<size_t>(binCount) * 4u))
        return false;
    out->binaryLinkIds.resize(binCount);
    for (uint32_t i = 0; i < binCount; ++i)
        r.u32(&out->binaryLinkIds[i]);

    uint32_t bmCount = 0;
    if (!r.u32(&bmCount) || bmCount > 256u || !r.has(static_cast<size_t>(bmCount) * 4u))
        return false;
    out->sharedBitmapLinkIds.resize(bmCount);
    for (uint32_t i = 0; i < bmCount; ++i)
        r.u32(&out->sharedBitmapLinkIds[i]);

    uint32_t matCount = 0;
    if (!r.u32(&matCount) || matCount > 4096u || !r.has(static_cast<size_t>(matCount) * 4u))
        return false;
    out->materialLinkIds.resize(matCount);
    for (uint32_t i = 0; i < matCount; ++i)
        r.u32(&out->materialLinkIds[i]);

    if (!r.u32(&out->noiseSeed))
        return false;

    uint32_t lodGroupCount = 0;
    if (!r.u32(&lodGroupCount) || lodGroupCount > 1024u)
        return false;
    for (uint32_t i = 0; i < lodGroupCount; ++i)
    {
        uint32_t nameLength = 0;
        if (!r.u32(&nameLength) || nameLength > 1024u || !r.has(nameLength))
            return false;
        const char* name = reinterpret_cast<const char*>(r.data + r.pos);
        uint32_t trimmed = nameLength;
        while (trimmed > 0u && name[trimmed - 1u] == '\0')
            --trimmed;
        r.pos += nameLength;
        uint32_t nodeCount = 0;
        if (!r.skip(4u) || !r.u32(&nodeCount) || nodeCount > 65536u || !r.has(static_cast<size_t>(nodeCount) * 4u))
            return false;
        std::vector<uint32_t>* nodes = nullptr;
        if (trimmed == 5u && memcmp(name, "TREES", 5u) == 0)
            nodes = &out->treeNodeLinkIds;
        else if (trimmed == 6u && memcmp(name, "BUSHES", 6u) == 0)
            nodes = &out->bushNodeLinkIds;
        if (nodes)
        {
            nodes->resize(nodeCount);
            r.bytes(nodes->data(), static_cast<size_t>(nodeCount) * 4u);
        }
        else
            r.pos += static_cast<size_t>(nodeCount) * 4u;
    }

    uint32_t flatCount = 0;
    if (!r.u32(&flatCount) || flatCount > 65536u ||
        !r.has(static_cast<size_t>(flatCount) * retail_ground::GroundWorld::kFlatPlaceBytes))
        return false;
    out->flatPlaceRecords.resize(static_cast<size_t>(flatCount) * retail_ground::GroundWorld::kFlatPlaceBytes);
    if (flatCount > 0u && !r.bytes(out->flatPlaceRecords.data(), out->flatPlaceRecords.size()))
        return false;

    uint32_t locatorCount = 0;
    if (!r.u32(&locatorCount) || locatorCount > 65536u || !r.has(static_cast<size_t>(locatorCount) * 64u))
        return false;
    out->locatorPositions.resize(locatorCount);
    out->clearingBoxes.resize(locatorCount);
    for (uint32_t i = 0; i < locatorCount; ++i)
    {
        float m[16] = {};
        if (!r.bytes(m, sizeof(m)))
            return false;
        out->locatorPositions[i] = {m[3], m[7], m[11]};
        memcpy(out->clearingBoxes[i].data(), m, sizeof(m));
    }

    if (!r.skipCounted(48u, 65536u))
        return false;

    uint32_t regVertCount = 0;
    if (!r.u32(&regVertCount) || regVertCount > 65536u || !r.has(static_cast<size_t>(regVertCount) * 8u))
        return false;
    out->regionVertices.resize(regVertCount);
    for (uint32_t i = 0; i < regVertCount; ++i)
    {
        r.f32(&out->regionVertices[i].x);
        r.f32(&out->regionVertices[i].y);
    }

    uint32_t regEdgeCount = 0;
    if (!r.u32(&regEdgeCount) || regEdgeCount > 65536u || !r.has(static_cast<size_t>(regEdgeCount) * 8u))
        return false;
    out->regionEdges.resize(regEdgeCount);
    for (uint32_t i = 0; i < regEdgeCount; ++i)
    {
        r.u32(&out->regionEdges[i][0]);
        r.u32(&out->regionEdges[i][1]);
    }

    uint32_t regCount = 0;
    if (!r.u32(&regCount) || regCount > 4096u)
        return false;
    out->regions.resize(regCount);
    for (GenWorldRegion& region : out->regions)
    {
        uint32_t n = 0;
        if (!r.bytes(region.header, sizeof(region.header)) || !r.u32(&n) || n > 65536u ||
            !r.has(static_cast<size_t>(n) * 4u))
            return false;
        region.edges.resize(n);
        for (uint32_t& edge : region.edges)
            r.u32(&edge);
    }

    if (r.pos != r.size)
        return false;
    out->loaded = true;
    return true;
}

bool ParseMaterialAnimPayload(const uint8_t* data, size_t size, uint32_t* outMaterialLinkId)
{
    if (!data || !outMaterialLinkId)
        return false;
    ByteReader r{data, size, 0};

    // MaterialAnim_Z::Load (0x00800570): texture track + 8 flagged keyframer tracks + 2 unflagged tracks + linkId + tail
    if (!r.skipCounted(8u, 65536u))
        return false;
    static constexpr size_t kTrackStrides[8] = {12u, 12u, 8u, 16u, 16u, 8u, 20u, 20u};
    for (int t = 0; t < 8; ++t)
    {
        uint16_t flag = 0;
        if (!r.u16(&flag) || !r.skipCounted(kTrackStrides[t], 65536u))
            return false;
    }
    if (!r.skipCounted(8u, 65536u) || !r.skipCounted(8u, 65536u))
        return false;

    uint32_t matLinkId = 0;
    if (!r.u32(&matLinkId) || !r.skip(5u) || r.pos != r.size)
        return false;
    *outMaterialLinkId = matLinkId;
    return true;
}

bool ParseSplinePayload(const uint8_t* data, size_t size, WorldSpline* out, bool allowTrailingGraph)
{
    if (!data || !out)
        return false;
    ByteReader r{data, size, 0};

    uint32_t ptCount = 0;
    if (!r.u32(&ptCount) || ptCount > 262144u || !r.has(static_cast<size_t>(ptCount) * 12u))
        return false;
    out->points.resize(ptCount);
    for (uint32_t i = 0; i < ptCount; ++i)
    {
        r.f32(&out->points[i].x);
        r.f32(&out->points[i].y);
        r.f32(&out->points[i].z);
    }

    uint32_t segCount = 0;
    if (!r.u32(&segCount) || segCount > 262144u || !r.has(static_cast<size_t>(segCount) * 0xF0u))
        return false;
    out->segments.resize(segCount);
    for (uint32_t s = 0; s < segCount; ++s)
    {
        const uint8_t* sb = r.data + r.pos;
        SplineSegmentRecord& sr = out->segments[s];
        sr.p0 = ReadLe16(sb + 0x00u);
        sr.p1 = ReadLe16(sb + 0x02u);
        sr.ctrl0 = ReadLe16(sb + 0x04u);
        sr.ctrl1 = ReadLe16(sb + 0x06u);
        sr.flags = ReadLe32(sb + 0x08u);
        sr.declaredLength = ReadLeF32(sb + 0x0Cu);
        for (uint32_t k = 0; k < 9u; ++k)
        {
            // Pieces of start, end and length
            const uint8_t* at = (k < 8u) ? sb + 0x10u + k * 0x1Cu : sb + 0xE0u;
            sr.samples[k] = {ReadLeF32(at), ReadLeF32(at + 4u), ReadLeF32(at + 8u)};
        }
        r.pos += 0xF0u;
    }

    if (!r.skip(16u) || !r.f32(&out->declaredTotalLength))
        return false;
    if (!allowTrailingGraph && r.pos != r.size)
        return false;
    return true;
}

// ---------------------------------------------------------------------------------------------------------
// Streamed BigFile .DPC world loaders & procedural desert fallback
// ---------------------------------------------------------------------------------------------------------

bool LoadWorldTerrainFromMemory(const uint8_t* data, size_t size, WorldTerrain* out,
                                const WorldTerrainBuildOptions* opts)
{
    if (!data || !out || size < kDpcHeaderBytes)
        return false;
    *out = WorldTerrain();

    char ver[256] = {};
    memcpy(ver, data, 255u);
    ver[255] = '\0';
    const bool legacy07 = VersionHeaderIsLegacy07(ver);

    const uint32_t blockCount = ReadLe32(data + 0x104u);
    if (blockCount == 0u || blockCount > 64u || 0x120u + static_cast<size_t>(blockCount) * 0x18u > 0x720u)
    {
        ++out->framingErrors;
        return false;
    }
    out->blockCount = blockCount;

    std::vector<uint8_t> unpackScratch;
    std::vector<Format6ElevationGrid> pendingGrids;
    DeferredGwRoadRef gwRoadRef;

    size_t blockFileOff = kDpcHeaderBytes;
    for (uint32_t bi = 0; bi < blockCount; ++bi)
    {
        const size_t descOff = 0x120u + static_cast<size_t>(bi) * 0x18u;
        const uint32_t objCount = ReadLe32(data + descOff + 0x00u);
        const uint32_t blockBytes = ReadLe32(data + descOff + 0x04u);
        if (blockFileOff > size || blockBytes > (size - blockFileOff))
        {
            ++out->framingErrors;
            return false;
        }

        size_t pos = 0u;
        for (uint32_t oi = 0; oi < objCount; ++oi)
        {
            size_t step = 0u;
            if (!ProcessTerrainRecord(out, data + blockFileOff + pos, static_cast<size_t>(blockBytes) - pos,
                                      blockFileOff + pos, legacy07, &step, &unpackScratch,
                                      &gwRoadRef, &pendingGrids))
                return false;
            pos += step;
            ++out->totalObjects;
        }
        if (pos > static_cast<size_t>(blockBytes))
        {
            ++out->framingErrors;
            return false;
        }
        blockFileOff += (static_cast<size_t>(blockBytes) + 0x7FFu) & ~static_cast<size_t>(0x7FFu);
    }

    const uint32_t streamIndexSectors = ReadLe32(data + 0x720u);
    const uint32_t streamStartSector = ReadLe32(data + 0x724u);
    if (streamIndexSectors > 0u && streamStartSector > 0u)
    {
        size_t streamOff = static_cast<size_t>(streamStartSector + streamIndexSectors) * 0x800u;
        while (streamOff + kDpcRecordHeaderBytes <= size)
        {
            size_t step = 0u;
            if (!ProcessTerrainRecord(out, data + streamOff, size - streamOff, streamOff, legacy07,
                                      &step, &unpackScratch, 
                                      &gwRoadRef, &pendingGrids))
                return false;
            const size_t alignedStep = (step + 0x7FFu) & ~static_cast<size_t>(0x7FFu);
            if (alignedStep == 0u)
                break;
            streamOff += alignedStep;
            ++out->streamedObjects;
        }
    }

    const uint8_t* gwRoadPtr = nullptr;
    size_t gwRoadSize = 0u;
    if (gwRoadRef.valid)
    {
        if (gwRoadRef.cmpSize != 0u)
        {
            unpackScratch.resize(gwRoadRef.unpSize);
            if (DpcDecodeRS(data + gwRoadRef.bodyOffset, gwRoadRef.cmpSize, unpackScratch.data(), gwRoadRef.unpSize))
            {
                gwRoadPtr = unpackScratch.data();
                gwRoadSize = gwRoadRef.unpSize;
            }
        }
        else
        {
            gwRoadPtr = data + gwRoadRef.bodyOffset;
            gwRoadSize = gwRoadRef.unpSize;
        }
    }

    if (out->framingErrors != 0u || out->decompressionErrors != 0u)
        return false;
    return FinalizeLoadedWorldTerrain(out, gwRoadPtr, gwRoadSize, opts,
                                      nullptr, &pendingGrids);
}

bool LoadWorldTerrainFromFile(const char* path, WorldTerrain* out, const WorldTerrainBuildOptions* opts)
{
    if (!path || !out)
        return false;
    WorldFileReader file;
    if (!file.Open(path))
        return false;

    uint8_t hdr[kDpcHeaderBytes];
    if (!file.ReadAt(0u, hdr, kDpcHeaderBytes))
        return false;

    *out = WorldTerrain();
    char ver[256] = {};
    memcpy(ver, hdr, 255u);
    ver[255] = '\0';
    const bool legacy07 = VersionHeaderIsLegacy07(ver);

    const uint32_t blockCount = ReadLe32(hdr + 0x104u);
    if (blockCount == 0u || blockCount > 64u || 0x120u + static_cast<size_t>(blockCount) * 0x18u > 0x720u)
    {
        ++out->framingErrors;
        return false;
    }
    out->blockCount = blockCount;

    std::vector<uint8_t> blockBuf;
    std::vector<uint8_t> unpackScratch;
    std::vector<Format6ElevationGrid> pendingGrids;
    DeferredGwRoadRef gwRoadRef;

    size_t blockFileOff = kDpcHeaderBytes;
    for (uint32_t bi = 0; bi < blockCount; ++bi)
    {
        const size_t descOff = 0x120u + static_cast<size_t>(bi) * 0x18u;
        const uint32_t objCount = ReadLe32(hdr + descOff + 0x00u);
        const uint32_t blockBytes = ReadLe32(hdr + descOff + 0x04u);
        if (blockFileOff > file.fileSize || blockBytes > (file.fileSize - blockFileOff))
        {
            ++out->framingErrors;
            return false;
        }

        // The big blocks are mostly pictures: take them record by record and leave what the terrain does not need.
        if (blockBytes > 2u * 1024u * 1024u && objCount <= 128u)
        {
            size_t pos = 0u;
            for (uint32_t oi = 0; oi < objCount; ++oi)
            {
                uint8_t recHdr[kDpcRecordHeaderBytes];
                if (pos + kDpcRecordHeaderBytes > blockBytes ||
                    !file.ReadAt(blockFileOff + pos, recHdr, kDpcRecordHeaderBytes))
                {
                    ++out->framingErrors;
                    return false;
                }
                const uint32_t dataSize = ReadLe32(recHdr + 0x00u), headerSize = ReadLe32(recHdr + 0x04u);
                const uint32_t unpSize = ReadLe32(recHdr + 0x08u), cmpSize = ReadLe32(recHdr + 0x0Cu);
                const uint32_t classCrc = ReadLe32(recHdr + 0x10u), linkId = ReadLe32(recHdr + 0x14u);
                if (dataSize > blockBytes - pos - kDpcRecordHeaderBytes || headerSize > dataSize ||
                    (cmpSize != 0u ? cmpSize : unpSize) != dataSize - headerSize)
                {
                    ++out->framingErrors;
                    return false;
                }
                const size_t total = kDpcRecordHeaderBytes + static_cast<size_t>(dataSize);
                if (classCrc == kClassCrcBitmapZ)
                    ++out->bitmapCount;
                else if (classCrc == kClassCrcMaterialZ && (unpSize > 0u || cmpSize > 0u))
                    ++out->materialCount;
                else if (classCrc == kClassCrcGwRoadZ && (unpSize > 0u || cmpSize > 0u))
                {
                    // Read once, at the end
                    out->gwRoadLinkId = linkId;
                    if (!gwRoadRef.valid)
                    {
                        gwRoadRef.valid = true;
                        gwRoadRef.unscanned = true;
                        gwRoadRef.linkId = linkId;
                        gwRoadRef.bodyOffset = blockFileOff + pos + kDpcRecordHeaderBytes + headerSize;
                        gwRoadRef.unpSize = unpSize;
                        gwRoadRef.cmpSize = cmpSize;
                    }
                }
                else if (IsWorldRecord(classCrc, linkId))
                {
                    blockBuf.resize(total);
                    memcpy(blockBuf.data(), recHdr, kDpcRecordHeaderBytes);
                    size_t step = 0u;
                    if (dataSize > 0u && !file.ReadAt(blockFileOff + pos + kDpcRecordHeaderBytes,
                                                      blockBuf.data() + kDpcRecordHeaderBytes, dataSize))
                    {
                        ++out->framingErrors;
                        return false;
                    }
                    if (!ProcessTerrainRecord(out, blockBuf.data(), total, blockFileOff + pos, legacy07, &step,
                                              &unpackScratch, &gwRoadRef, &pendingGrids))
                        return false;
                    std::vector<uint8_t>().swap(blockBuf);
                    std::vector<uint8_t>().swap(unpackScratch);
                }
                pos += total;
                ++out->totalObjects;
            }
            blockFileOff += (static_cast<size_t>(blockBytes) + 0x7FFu) & ~static_cast<size_t>(0x7FFu);
            continue;
        }

        // Stream exactly one BigFile block into RAM at a time, then release capacity before larger allocations.
        {
            std::vector<uint8_t> fresh(blockBytes);
            blockBuf.swap(fresh);
        }
        if (blockBytes > 0u && !file.ReadAt(blockFileOff, blockBuf.data(), blockBytes))
        {
            ++out->framingErrors;
            return false;
        }

        size_t pos = 0u;
        for (uint32_t oi = 0; oi < objCount; ++oi)
        {
            size_t step = 0u;
            if (!ProcessTerrainRecord(out, blockBuf.data() + pos, static_cast<size_t>(blockBytes) - pos,
                                      blockFileOff + pos, legacy07, &step, &unpackScratch,
                                      &gwRoadRef, &pendingGrids))
                return false;
            pos += step;
            ++out->totalObjects;
        }
        if (pos > static_cast<size_t>(blockBytes))
        {
            ++out->framingErrors;
            return false;
        }
        std::vector<uint8_t>().swap(blockBuf);
        std::vector<uint8_t>().swap(unpackScratch);
        blockFileOff += (static_cast<size_t>(blockBytes) + 0x7FFu) & ~static_cast<size_t>(0x7FFu);
    }

    // The part behind the stream index holds pictures and meshes, loaded by their link id when needed. No record the
    // terrain reads lies there in any retail archive, so it is not walked.

    if (out->framingErrors != 0u || out->decompressionErrors != 0u)
        return false;

    // Seek back solely to the GwRoad_Z body once Node_Z / GenWorld_Z focus coordinates are known, then free it.
    std::vector<uint8_t> gwRoadBuf;
    const bool wantRoads = gwRoadRef.valid && out->continentalGrid.IsValid();
    const std::function<bool()> loadRoads = [&]
    {
        if (wantRoads)
        {
            const size_t readBytes = (gwRoadRef.cmpSize != 0u) ? gwRoadRef.cmpSize : gwRoadRef.unpSize;
            blockBuf.resize(readBytes);
            if (file.ReadAt(gwRoadRef.bodyOffset, blockBuf.data(), readBytes))
            {
                if (gwRoadRef.cmpSize != 0u)
                {
                    gwRoadBuf.resize(gwRoadRef.unpSize);
                    if (!DpcDecodeRS(blockBuf.data(), gwRoadRef.cmpSize, gwRoadBuf.data(), gwRoadRef.unpSize))
                    {
                        ++out->decompressionErrors;
                        gwRoadBuf.clear();
                    }
                    std::vector<uint8_t>().swap(blockBuf);
                }
                else
                {
                    gwRoadBuf.swap(blockBuf);
                }
            }
        }
        file.Close();

        if (gwRoadRef.unscanned && !gwRoadBuf.empty() &&
            !ScanGwRoadPayload(gwRoadBuf.data(), gwRoadBuf.size(), out))
        {
            ++out->payloadParseErrors;
            gwRoadBuf.clear();
        }
        return out->decompressionErrors == 0u;
    };

    return FinalizeLoadedWorldTerrain(out, nullptr, 0u, opts, &gwRoadBuf, &pendingGrids, &loadRoads);
}

bool BuildProceduralTerrain(const Vec3f& center, float halfExtentMeters, uint32_t seed, WorldTerrain* out)
{
    if (!out)
        return false;
    *out = WorldTerrain();

    const float halfExt = ClampF(halfExtentMeters, 256.0f, 4096.0f);
    const float step = 8.0f;
    const uint32_t halfCells = static_cast<uint32_t>(floorf(halfExt / step + 0.5f));
    const float actualHalf = static_cast<float>(halfCells) * step;

    out->hasTerrain = true;
    out->isProcedural = true;
    out->localStepMeters = step;
    out->localWidth = halfCells * 2u + 1u;
    out->localHeight = halfCells * 2u + 1u;
    out->localOriginX = center.x - actualHalf;
    out->localOriginZ = center.z - actualHalf;

    out->localHeights.resize(static_cast<size_t>(out->localWidth) * out->localHeight);
    float minY = 1e30f;
    float maxY = -1e30f;
    for (uint32_t iz = 0; iz < out->localHeight; ++iz)
    {
        const float lz = static_cast<float>(iz) * step - actualHalf;
        const size_t row = static_cast<size_t>(iz) * out->localWidth;
        for (uint32_t ix = 0; ix < out->localWidth; ++ix)
        {
            const float lx = static_cast<float>(ix) * step - actualHalf;
            const float h = center.y + EvalProceduralDesertHeight(lx, lz, actualHalf, seed ? seed : 1u);
            out->localHeights[row + ix] = h;
            if (h < minY) minY = h;
            if (h > maxY) maxY = h;
        }
    }
    out->worldMin = {out->localOriginX, minY, out->localOriginZ};
    out->worldMax = {out->localOriginX + actualHalf * 2.0f, maxY, out->localOriginZ + actualHalf * 2.0f};
    out->focusCenter = {center.x, EvalBaseElevation(*out, center.x, center.z), center.z};

    // A smooth closed winding road loop inside 56% of halfExtent.
    RoadPolyline loop;
    loop.roadType = 4u;
    loop.closedLoop = true;
    loop.widthMeters = 10.5f;
    const float baseRad = actualHalf * 0.54f;
    const float phase1 = static_cast<float>((seed * 2654435761u) & 0xFFFFu) * (6.2831853f / 65536.0f);
    const float phase2 = static_cast<float>(((seed ^ 0xA5A55A5Au) * 2246822519u) & 0xFFFFu) * (6.2831853f / 65536.0f);
    constexpr uint32_t kLoopKnots = 160u;
    loop.points.resize(kLoopKnots + 1u);
    for (uint32_t i = 0; i <= kLoopKnots; ++i)
    {
        const uint32_t k = (i == kLoopKnots) ? 0u : i;
        const float theta = static_cast<float>(k) * (6.283185307f / static_cast<float>(kLoopKnots));
        const float mod = 1.0f + 0.16f * cosf(2.0f * theta + phase1) + 0.08f * sinf(3.0f * theta + phase2);
        const float rx = center.x + baseRad * mod * cosf(theta);
        const float rz = center.z + baseRad * 0.88f * mod * sinf(theta);
        loop.points[i] = {rx, EvalBaseElevation(*out, rx, rz), rz};
    }
    ResampleAndSmoothRoad(*out, &loop, kRoadPointSpacingMeters);
    out->roads.push_back(static_cast<RoadPolyline&&>(loop));
    out->rawRoadSegmentCount = 1u;
    BuildRoadSpatialHash(out);
    return true;
}

// ---------------------------------------------------------------------------------------------------------
// Runtime queries
// ---------------------------------------------------------------------------------------------------------

bool SampleTerrainHeight(const WorldTerrain& t, float x, float z, float* outY,
                         Vec3f* outNormal, bool* outOnRoad)
{
    if (!t.hasTerrain || !outY || !isfinite(x) || !isfinite(z))
        return false;

    if (t.ground)
    {
        *outY = outNormal ? t.ground->HeightNormal(x, z, outNormal) : t.ground->Height(x, z);
        if (outOnRoad)
            *outOnRoad = t.ground->OnRoad(x, z);
        return true;
    }

    *outY = EvalBaseElevation(t, x, z);
    if (outNormal)
    {
        const float eps = 2.0f;
        const float dhdx = (EvalBaseElevation(t, x + eps, z) - EvalBaseElevation(t, x - eps, z)) / (2.0f * eps);
        const float dhdz = (EvalBaseElevation(t, x, z + eps) - EvalBaseElevation(t, x, z - eps)) / (2.0f * eps);
        *outNormal = NormalizeVec3({-dhdx, 1.0f, -dhdz}, {0.0f, 1.0f, 0.0f});
    }
    if (outOnRoad)
        *outOnRoad = QueryRoadCorridorClearance(t, x, z, 0.0f, nullptr);
    return true;
}

bool SampleMarkerHeight(const WorldTerrain& t, float x, float z, float* outY)
{
    if (!t.ground)
        return SampleTerrainHeight(t, x, z, outY);
    if (!t.hasTerrain || !outY || !isfinite(x) || !isfinite(z))
        return false;
    *outY = t.ground->MarkerHeight(x, z);
    return true;
}

Vec3f SampleMarkerNormal(const WorldTerrain& t, float x, float z)
{
    constexpr float kStep = 1.0f;
    float west = 0.0f, east = 0.0f, south = 0.0f, north = 0.0f;
    if (!SampleMarkerHeight(t, x - kStep, z, &west) || !SampleMarkerHeight(t, x + kStep, z, &east) ||
        !SampleMarkerHeight(t, x, z - kStep, &south) || !SampleMarkerHeight(t, x, z + kStep, &north))
        return {0.0f, 1.0f, 0.0f};
    return NormalizeVec3({west - east, 2.0f * kStep, south - north}, {0.0f, 1.0f, 0.0f});
}

bool SampleMapHeight(const WorldTerrain& t, float x, float z, float* outY)
{
    if (!t.ground)
        return SampleTerrainHeight(t, x, z, outY);
    if (!t.hasTerrain || !outY || !isfinite(x) || !isfinite(z))
        return false;
    *outY = t.ground->MapHeight(x, z);
    return true;
}

bool SampleWeatherMaps(const WorldTerrain& t, float x, float z, WeatherMapSample* out, bool raw)
{
    // Places of the maps in the object: 0x006B4BB0, 0x005B9E50, 0x005BA530, 0x005BAC10
    constexpr uint32_t kWind = 21u, kFog = 22u, kFalling = 23u, kCloud = 24u;
    if (!t.ground || !out || !isfinite(x) || !isfinite(z))
        return false;
    for (uint32_t slot = kWind; slot <= kCloud; ++slot)
        if (!t.groundGrids[slot].IsValid())
            return false;
    out->wind = t.ground->Map(kWind, x, z);
    out->fog = t.ground->Map(kFog, x, z);
    out->falling = t.ground->Map(kFalling, x, z);
    out->cloud = t.ground->Map(kCloud, x, z);
    if (!raw)
        for (float* amount : {&out->fog, &out->falling, &out->cloud})
            *amount = WeatherMapAmount(*amount);
    return true;
}

float SampleHumidity(const WorldTerrain& t, float x, float z)
{
    constexpr uint32_t kHumidity = 2u; // the ground takes its grass from it too
    return t.ground && t.groundGrids[kHumidity].IsValid() && isfinite(x) && isfinite(z) ? t.ground->Map(kHumidity, x, z) : 1.0f;
}

bool SampleTerrainWater(const WorldTerrain& t, float x, float z, float* outWaterY, bool distant)
{
    return t.ground && outWaterY && isfinite(x) && isfinite(z) && t.ground->Water(x, z, distant, outWaterY);
}

bool SampleMarkerWater(const WorldTerrain& t, float x, float z, float* outWaterY, bool* outLoaded)
{
    const bool loaded = t.ground && isfinite(x) && isfinite(z) && t.ground->World()->FormsLoaded(x, z);
    if (outLoaded)
        *outLoaded = loaded;
    return SampleTerrainWater(t, x, z, outWaterY, !loaded);
}

const char* GetTerrainSurfaceSpName(uint32_t spIndex)
{
    static constexpr const char* kSpNames[kTerrainSurfaceSpCount] = {
        "SP_TARMAC",
        "SP_FLATDIRTROAD",
        "SP_ROUGHDIRTROAD",
        "SP_FLATEARTH",
        "SP_ROUGHEARTH",
        "SP_FLATROCK",
        "SP_ROUGHROCK",
        "SP_SMALLSTONES",
        "SP_BIGSTONES",
        "SP_FLATSAND",
        "SP_ROUGHSAND",
        "SP_FLATGRASS",
        "SP_ROUGHGRASS",
        "SP_FLATICE",
        "SP_ROUGHICE",
        "SP_FLATHARDSNOW",
        "SP_ROUGHHARDSNOW",
        "SP_SOFTSNOW",
    };
    return (spIndex < kTerrainSurfaceSpCount) ? kSpNames[spIndex] : "SP_UNKNOWN";
}

void SampleDriveSurface(const WorldTerrain& terrain, const Vec3f& position, float outSurfaceWeights[18],
                        float* outWaterDepthMeters, Vec3f* outColour)
{
    if (terrain.ground && isfinite(position.x) && isfinite(position.z))
    {
        retail_ground::GroundColour colour;
        terrain.ground->DriveSurface(position.x, position.y, position.z, outSurfaceWeights, outWaterDepthMeters, &colour);
        if (outColour)
            *outColour = {colour.r, colour.g, colour.b};
        return;
    }
    float y = 0.0f;
    bool onRoad = false;
    SampleTerrainHeight(terrain, position.x, position.z, &y, nullptr, &onRoad);
    std::fill(outSurfaceWeights, outSurfaceWeights + kTerrainSurfaceSpCount, 0.0f);
    outSurfaceWeights[onRoad ? kTerrainSpTarmac : kTerrainSpFlatEarth] = 1.0f;
    *outWaterDepthMeters = 0.0f;
}

float SampleDriveNoise(const WorldTerrain& terrain, float worldX, float worldZ)
{
    return terrain.ground ? terrain.ground->MicroNoise(worldX, worldZ) : 0.0f;
}

uint32_t TerrainGroundId(const WorldTerrain& terrain)
{
    return terrain.ground ? terrain.ground->Id() : 0u;
}

void SampleTerrainSurfaceBlend17(const WorldTerrain& terrain, float worldX, float worldZ,
                                 float outSurfaceWeights[18], float* outWaterDepthMeters, float* outTerrainY,
                                 bool* outOnRoad)
{
    float weights[kTerrainSurfaceSpCount] = {};
    float y = 0.0f, depth = 0.0f;
    bool onRoad = false;
    SampleTerrainHeight(terrain, worldX, worldZ, &y, nullptr, &onRoad);
    SampleDriveSurface(terrain, {worldX, y, worldZ}, weights, &depth);
    if (outSurfaceWeights)
        memcpy(outSurfaceWeights, weights, sizeof(weights));
    if (outWaterDepthMeters)
        *outWaterDepthMeters = depth;
    if (outTerrainY)
        *outTerrainY = y;
    if (outOnRoad)
        *outOnRoad = onRoad;
}

bool NearestRoadPoint(const WorldTerrain& t, float x, float z, float reach, Vec2f* point, Vec2f* direction)
{
    return QueryRoadCorridorClearance(t, x, z, reach, nullptr, nullptr, direction, point) &&
           hypotf(point->x - x, point->y - z) < reach;
}

bool SampleRoadCenterline(const WorldTerrain& t, uint32_t roadIndex, float distanceAlongMeters,
                          Vec3f* outPos, Vec3f* outTangent)
{
    if (!outPos || roadIndex >= t.roads.size() || !isfinite(distanceAlongMeters))
        return false;
    const RoadPolyline& road = t.roads[roadIndex];
    if (road.points.size() < 2u || road.cumulativeLengths.size() != road.points.size() ||
        !(road.totalLengthMeters > 1e-4f))
        return false;

    float d = distanceAlongMeters;
    if (road.closedLoop)
    {
        d = fmodf(d, road.totalLengthMeters);
        if (d < 0.0f)
            d += road.totalLengthMeters;
    }
    else
    {
        d = ClampF(d, 0.0f, road.totalLengthMeters);
    }

    // Binary search cumulativeLengths for the segment containing `d`.
    size_t lo = 0u;
    size_t hi = road.cumulativeLengths.size() - 1u;
    while (lo + 1u < hi)
    {
        const size_t mid = lo + ((hi - lo) >> 1);
        if (road.cumulativeLengths[mid] <= d)
            lo = mid;
        else
            hi = mid;
    }

    const Vec3f& a = road.points[lo];
    const Vec3f& b = road.points[lo + 1u];
    const float segStart = road.cumulativeLengths[lo];
    const float segLen = road.cumulativeLengths[lo + 1u] - segStart;
    const float alpha = (segLen > 1e-5f) ? ClampF((d - segStart) / segLen, 0.0f, 1.0f) : 0.0f;

    outPos->x = a.x + (b.x - a.x) * alpha;
    outPos->y = a.y + (b.y - a.y) * alpha;
    outPos->z = a.z + (b.z - a.z) * alpha;
    SampleMarkerHeight(t, outPos->x, outPos->z, &outPos->y);

    if (outTangent)
    {
        auto vertexTangent = [&](size_t idx) -> Vec3f {
            const size_t nPts = road.points.size();
            size_t prev = (idx > 0u) ? (idx - 1u) : (road.closedLoop && nPts >= 3u ? (nPts - 2u) : 0u);
            size_t next = (idx + 1u < nPts) ? (idx + 1u) : (road.closedLoop && nPts >= 3u ? 1u : (nPts - 1u));
            return NormalizeVec3({road.points[next].x - road.points[prev].x,
                                  road.points[next].y - road.points[prev].y,
                                  road.points[next].z - road.points[prev].z},
                                 {0.0f, 0.0f, 1.0f});
        };
        const Vec3f ta = vertexTangent(lo);
        const Vec3f tb = vertexTangent(lo + 1u);
        *outTangent = NormalizeVec3({ta.x + (tb.x - ta.x) * alpha,
                                     ta.y + (tb.y - ta.y) * alpha,
                                     ta.z + (tb.z - ta.z) * alpha},
                                    {0.0f, 0.0f, 1.0f});
    }
    return true;
}

bool GetRoadSpawnPose(const WorldTerrain& t, uint32_t roadIndex, float distanceAlongMeters,
                      Vec3f* outPos, float* outYawRad, Vec3f* outForward)
{
    if (!t.hasTerrain || !outPos || !outYawRad)
        return false;

    if (!t.roads.empty())
    {
        const uint32_t idx = (roadIndex < t.roads.size()) ? roadIndex : 0u;
        Vec3f pos = {0.0f, 0.0f, 0.0f};
        Vec3f tan = {0.0f, 0.0f, 1.0f};
        if (!SampleRoadCenterline(t, idx, distanceAlongMeters, &pos, &tan))
            return false;
        SampleTerrainHeight(t, pos.x, pos.z, &pos.y); // the exact ground, not the one for distant markers

        const Vec3f horizFwd = NormalizeVec3({tan.x, 0.0f, tan.z}, {0.0f, 0.0f, 1.0f});
        *outPos = pos;
        *outYawRad = atan2f(horizFwd.x, horizFwd.z);
        if (outForward)
            *outForward = tan;
        return true;
    }

    // Fallback when an archive has terrain without roads: pick the flattest scenic spot near focusCenter.
    float bestNy = -1.0f;
    Vec3f bestPos = t.focusCenter;
    for (int dz = -2; dz <= 2; ++dz)
    {
        for (int dx = -2; dx <= 2; ++dx)
        {
            const float px = t.focusCenter.x + static_cast<float>(dx) * 32.0f;
            const float pz = t.focusCenter.z + static_cast<float>(dz) * 32.0f;
            float py = 0.0f;
            Vec3f n = {0.0f, 1.0f, 0.0f};
            if (SampleTerrainHeight(t, px, pz, &py, &n, nullptr) && n.y > bestNy)
            {
                bestNy = n.y;
                bestPos = {px, py, pz};
            }
        }
    }
    *outPos = bestPos;
    *outYawRad = 0.0f;
    if (outForward)
        *outForward = {0.0f, 0.0f, 1.0f};
    return true;
}

bool HasRetainedRoadNetwork(const WorldTerrain& terrain)
{
    return terrain.ground && !terrain.ground->World()->roads.Empty();
}

bool RecenterWorldTerrain(WorldTerrain* terrain, const Vec3f& newFocusXZ, const WorldTerrainBuildOptions* opts)
{
    if (!terrain || !terrain->hasTerrain || !terrain->ground ||
        !isfinite(newFocusXZ.x) || !isfinite(newFocusXZ.z))
        return false;
    const float half = 0.5f * kFuelContinentSpanMeters;
    terrain->focusCenter.x = ClampF(newFocusXZ.x, -half, half);
    terrain->focusCenter.z = ClampF(newFocusXZ.z, -half, half);
    BuildRoadsAroundFocus(terrain, opts ? *opts : WorldTerrainBuildOptions());
    return true;
}

std::shared_ptr<WorldTerrain> CopyForRecenter(const WorldTerrain& t)
{
    if (!t.ground)
        return nullptr;
    auto copy = std::make_shared<WorldTerrain>();
    copy->hasTerrain = t.hasTerrain;
    copy->genWorld.noiseSeed = t.genWorld.noiseSeed;
    copy->continentalGrid = t.continentalGrid; // shares the stream
    copy->ground = std::make_shared<retail_ground::Ground>(t.ground->World()); // own caches, no waiting for a lock
    copy->splines = t.splines;
    copy->worldMin = t.worldMin;
    copy->worldMax = t.worldMax;
    return copy;
}

void AdoptRecentered(WorldTerrain* terrain, WorldTerrain* copy)
{
    terrain->focusCenter = copy->focusCenter;
    terrain->roads.swap(copy->roads);
    terrain->roadHashOriginX = copy->roadHashOriginX;
    terrain->roadHashOriginZ = copy->roadHashOriginZ;
    terrain->roadHashCellMeters = copy->roadHashCellMeters;
    terrain->roadHashCols = copy->roadHashCols;
    terrain->roadHashRows = copy->roadHashRows;
    terrain->roadHashCellOffsets.swap(copy->roadHashCellOffsets);
    terrain->roadHashEntries.swap(copy->roadHashEntries);
}

bool FindNearestDrivableRoadPose(const WorldTerrain& terrain, const Vec3f& targetPos, float maxSearchRadiusMeters,
                                 Vec3f* outPos, float* outYawRad, uint32_t* outRoadIndex,
                                 float* outDistanceAlong)
{
    if (!terrain.hasTerrain || terrain.roads.empty() || !outPos || !outYawRad ||
        !isfinite(targetPos.x) || !isfinite(targetPos.z) ||
        !isfinite(maxSearchRadiusMeters) || maxSearchRadiusMeters < 0.0f)
        return false;

    float bestDistSq = maxSearchRadiusMeters * maxSearchRadiusMeters;
    bool found = false;
    uint32_t bestRoadIdx = 0u;
    float bestArcDist = 0.0f;

    for (size_t ri = 0; ri < terrain.roads.size(); ++ri)
    {
        const RoadPolyline& r = terrain.roads[ri];
        if (r.points.size() < 2u || r.cumulativeLengths.size() != r.points.size() ||
            !(r.totalLengthMeters > 1e-4f))
            continue;

        const float dxBox = (targetPos.x < r.bboxMin.x) ? (r.bboxMin.x - targetPos.x)
                          : ((targetPos.x > r.bboxMax.x) ? (targetPos.x - r.bboxMax.x) : 0.0f);
        const float dzBox = (targetPos.z < r.bboxMin.z) ? (r.bboxMin.z - targetPos.z)
                          : ((targetPos.z > r.bboxMax.z) ? (targetPos.z - r.bboxMax.z) : 0.0f);
        const float boxDistSq = dxBox * dxBox + dzBox * dzBox;
        if (found ? (boxDistSq >= bestDistSq) : (boxDistSq > bestDistSq))
            continue;

        for (size_t si = 0; si + 1u < r.points.size(); ++si)
        {
            const Vec3f& a = r.points[si];
            const Vec3f& b = r.points[si + 1u];
            const float abx = b.x - a.x;
            const float abz = b.z - a.z;
            const float abLenSq = abx * abx + abz * abz;
            float t = 0.0f;
            if (abLenSq > 1e-6f)
                t = ClampF(((targetPos.x - a.x) * abx + (targetPos.z - a.z) * abz) / abLenSq, 0.0f, 1.0f);

            const float cx = a.x + abx * t;
            const float cz = a.z + abz * t;
            const float dx = targetPos.x - cx;
            const float dz = targetPos.z - cz;
            const float dSq = dx * dx + dz * dz;
            if (found ? (dSq < bestDistSq) : (dSq <= bestDistSq))
            {
                found = true;
                bestDistSq = dSq;
                bestRoadIdx = static_cast<uint32_t>(ri);
                const float segStart = r.cumulativeLengths[si];
                const float segEnd = r.cumulativeLengths[si + 1u];
                bestArcDist = segStart + (segEnd - segStart) * t;
            }
        }
    }

    if (!found)
        return false;

    Vec3f pos = {0.0f, 0.0f, 0.0f};
    Vec3f tan = {0.0f, 0.0f, 1.0f};
    if (!SampleRoadCenterline(terrain, bestRoadIdx, bestArcDist, &pos, &tan))
        return false;
    // Something will stand here: the exact ground, not the one for distant markers.
    SampleTerrainHeight(terrain, pos.x, pos.z, &pos.y);

    const Vec3f fwd = NormalizeVec3({tan.x, 0.0f, tan.z}, {0.0f, 0.0f, 1.0f});
    *outPos = pos;
    *outYawRad = atan2f(fwd.x, fwd.z);
    if (outRoadIndex)
        *outRoadIndex = bestRoadIdx;
    if (outDistanceAlong)
        *outDistanceAlong = bestArcDist;
    return true;
}

bool SnapPoseToTerrainOrRoad(const WorldTerrain& terrain, const Vec3f& targetPos, float maxRoadSearchRadiusMeters,
                             Vec3f* outPos, float* outYawRad, bool* outSnappedToRoad)
{
    if (outSnappedToRoad)
        *outSnappedToRoad = false;
    if (!terrain.hasTerrain || !outPos || !outYawRad ||
        !isfinite(targetPos.x) || !isfinite(targetPos.z))
        return false;

    if (maxRoadSearchRadiusMeters >= 0.0f &&
        FindNearestDrivableRoadPose(terrain, targetPos, maxRoadSearchRadiusMeters, outPos, outYawRad))
    {
        if (outSnappedToRoad)
            *outSnappedToRoad = true;
        return true;
    }

    float bestNy = -1.0f;
    float fallbackY = 0.0f;
    if (!SampleTerrainHeight(terrain, targetPos.x, targetPos.z, &fallbackY, nullptr, nullptr))
        return false;

    Vec3f bestPos = {targetPos.x, fallbackY, targetPos.z};
    for (int dz = -2; dz <= 2; ++dz)
    {
        for (int dx = -2; dx <= 2; ++dx)
        {
            const float px = targetPos.x + static_cast<float>(dx) * 16.0f;
            const float pz = targetPos.z + static_cast<float>(dz) * 16.0f;
            float py = 0.0f;
            Vec3f n = {0.0f, 1.0f, 0.0f};
            if (SampleTerrainHeight(terrain, px, pz, &py, &n, nullptr) && n.y > bestNy)
            {
                bestNy = n.y;
                bestPos = {px, py, pz};
            }
        }
    }

    *outPos = bestPos;
    *outYawRad = 0.0f;
    return true;
}

// ---------------------------------------------------------------------------------------------------------
// PS Vita: the road layout beside the game
// ---------------------------------------------------------------------------------------------------------
#ifdef __vita__

namespace
{

} // namespace

// Moves the road layout to a new focus beside the game. One thread for the whole session: starting one takes 50 ms in Vita3K.
struct TerrainRecenterJob
{
    enum State : uint32_t { kIdle, kRunning, kDone };
    std::shared_ptr<WorldTerrain> copy;
    WorldTerrainBuildOptions opts;
    Vec3f focus = {0.0f, 0.0f, 0.0f};
    std::atomic<uint32_t> state{kIdle};
    std::atomic<bool> quit{false};
    SceUID wake = -1;
    SceUID thread = -1;

    ~TerrainRecenterJob()
    {
        quit.store(true, std::memory_order_release);
        if (thread >= 0)
        {
            sceKernelSignalSema(wake, 1);
            sceKernelWaitThreadEnd(thread, nullptr, nullptr);
            sceKernelDeleteThread(thread);
        }
        if (wake >= 0)
            sceKernelDeleteSema(wake);
    }
    bool StartThread()
    {
        wake = sceKernelCreateSema("fuelgx_roads_wake", 0, 0, 2, nullptr);
        if (wake < 0)
            return false;
        const SceUID id = sceKernelCreateThread("fuelgx_roads", Main, sceKernelGetThreadCurrentPriority() + 6,
                                                128 * 1024, 0, 0, nullptr);
        fuelgx::perf::PlaceWorker(id, "roads");
        if (id < 0)
            return false;
        TerrainRecenterJob* self = this;
        if (sceKernelStartThread(id, sizeof(self), &self) < 0)
        {
            sceKernelDeleteThread(id);
            return false;
        }
        thread = id;
        return true;
    }
    // Only when idle.
    bool Queue(const WorldTerrain& terrain, const Vec3f& newFocus, const WorldTerrainBuildOptions* options)
    {
        if (thread < 0)
            return false;
        copy = CopyForRecenter(terrain);
        if (!copy)
            return false;
        opts = options ? *options : WorldTerrainBuildOptions();
        focus = newFocus;
        state.store(kRunning, std::memory_order_release);
        if (sceKernelSignalSema(wake, 1) >= 0)
            return true;
        Clear();
        return false;
    }
    void Clear()
    {
        copy.reset();
        state.store(kIdle, std::memory_order_release);
    }
    static int Main(SceSize, void* args)
    {
        TerrainRecenterJob* job = *static_cast<TerrainRecenterJob**>(args);
        while (sceKernelWaitSema(job->wake, 1, nullptr) >= 0 && !job->quit.load(std::memory_order_acquire))
        {
            RecenterWorldTerrain(job->copy.get(), job->focus, &job->opts);
            job->state.store(kDone, std::memory_order_release);
        }
        return 0;
    }
};

bool UpdateContinentalTerrain(WorldTerrain* terrain, std::shared_ptr<TerrainRecenterJob>* worker, const Vec3f& focusPos,
                              float recenterThresholdMeters, const WorldTerrainBuildOptions* opts, bool background,
                              bool* outRecentered)
{
    if (outRecentered)
        *outRecentered = false;
    if (!terrain || !worker || !terrain->hasTerrain || !isfinite(focusPos.x) || !isfinite(focusPos.z))
        return false;
    const auto away = [&](const Vec3f& from) {
        const float dx = focusPos.x - from.x, dz = focusPos.z - from.z;
        return sqrtf(dx * dx + dz * dz);
    };
    if (!terrain->ground)
        return true;
    if (background && !*worker)
    {
        *worker = std::make_shared<TerrainRecenterJob>();
        (*worker)->StartThread();
    }
    if (away(terrain->focusCenter) < recenterThresholdMeters)
        return true;
    // The layout reaches 2 km; what is asked for beyond that cannot wait.
    background = background && away(terrain->focusCenter) < recenterThresholdMeters + 700.0f;
    TerrainRecenterJob* job = worker->get();
    const uint32_t state = job ? job->state.load(std::memory_order_acquire) : TerrainRecenterJob::kIdle;
    bool adopted = false;
    if (background && state == TerrainRecenterJob::kRunning)
        return true;
    if (state == TerrainRecenterJob::kDone)
    {
        adopted = away(job->focus) < recenterThresholdMeters; // the player may have moved elsewhere
        if (adopted)
            AdoptRecentered(terrain, job->copy.get());
        job->Clear();
    }
    if (!adopted)
    {
        if (background && job && job->Queue(*terrain, focusPos, opts))
            return true;
        // A job still running for an old place is found out of date when it is done.
        if (!RecenterWorldTerrain(terrain, focusPos, opts))
            return false;
    }
    if (outRecentered)
        *outRecentered = true;
    return true;
}

#endif // __vita__

} // namespace fuelgx
