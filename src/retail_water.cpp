// retail_water.cpp - see fuelgx/retail_water.h.
#ifdef __vita__
#include "fuelgx/load_turn.h"
#include "fuelgx/perf_probe.h"
#endif
#include "fuelgx/retail_water.h"

#include <math.h>
#include <string.h>

#include "retail_ground.h"
#include "retail_ground_select.h"

#ifdef __vita__
#include <algorithm>

#include <psp2/gxm.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>

#include "retail_ground_lake.h"
#include "bitmap_adapt.h"
#include "fuelgx/gxm_buffers.h"
#include "fuelgx/gxm_gameshader.h"
#include "fuelgx/gxm_postfx.h"
#include "fuelgx/retail_ground_draw.h"
#include "fuelgx/tunable.h"
#include "gxm_internal.h"
#include "gxm_targets_internal.h"
#include "fuelgx/world_scene.h"
#include "fuelgx/world_terrain.h"
#endif

namespace fuelgx
{

namespace
{
constexpr uint32_t kVerts = kRetailWaterTileCells + 1u;
// Dry corners of the shore cells: the first GenWorld colour halved, without opacity (0x007FBC10).
constexpr uint8_t kDryColor[4] = {15u, 24u, 31u, 0u}; // r, g, b, a
constexpr float kCheapRiverDepth = 0.4f; // m: from here on the cheap river is as thick as it gets
uint8_t ByteFromUnit(float f)
{
    return static_cast<uint8_t>(fminf(fmaxf(f, 0.0f), 1.0f) * 255.0f + 0.5f);
}
} // namespace

void RetailWaterColour(const float water[3], const float ground[3], uint8_t outColor[4])
{
    // The mean of the two packed node colours times 128, cut off (0x007FBC10, 0x007FD280); the opacity is a constant.
    for (int i = 0; i < 3; ++i)
        outColor[i] = static_cast<uint8_t>((ByteFromUnit(water[i]) + ByteFromUnit(ground[i])) * 64u / 255u);
    outColor[3] = 40u;
}

bool RetailWaterGlintPossible(const Vec3f& eye, const Vec3f& sun, const Vec3f& center, float radius, float halfHeight,
                              float cone)
{
    constexpr float kPi = 3.14159265f;
    if (sun.y <= 0.0f)
        return false;
    const float dx = center.x - eye.x, dz = center.z - eye.z;
    const float dist = sqrtf(dx * dx + dz * dz);
    const float above = eye.y - center.y;
    const float sunElevation = asinf(fminf(sun.y, 1.0f));
    // The tile's azimuth nearest to the sun's, and the depressions of its near and far side and between them.
    const float azimuth = atan2f(dx, dz);
    const float half = dist <= radius ? kPi : asinf(radius / dist);
    float turn = atan2f(sun.x, sun.z) - azimuth;
    turn -= 2.0f * kPi * floorf((turn + kPi) / (2.0f * kPi));
    const float a = azimuth + fminf(fmaxf(turn, -half), half);
    const float lo = atan2f(fmaxf(above - halfHeight, 0.3f), dist + radius);
    const float hi = dist <= radius ? 0.5f * kPi : atan2f(fmaxf(above + halfHeight, 0.3f), dist - radius);
    const float steps[4] = {lo, hi, fminf(fmaxf(sunElevation, lo), hi), 0.5f * (lo + hi)};
    for (const float e : steps)
    {
        const Vec3f toEye = {-sinf(a) * cosf(e), sinf(e), -cosf(a) * cosf(e)};
        Vec3f n = {toEye.x + sun.x, toEye.y + sun.y, toEye.z + sun.z}; // the mirroring normal
        const float flat = sqrtf(n.x * n.x + n.z * n.z);
        const float tilt = atan2f(flat, n.y);
        const float used = fminf(tilt, cone);
        n = flat > 1.0e-5f ? Vec3f{n.x / flat * sinf(used), cosf(used), n.z / flat * sinf(used)} : Vec3f{0.0f, 1.0f, 0.0f};
        const float ne = n.x * toEye.x + n.y * toEye.y + n.z * toEye.z;
        const float nl = n.x * sun.x + n.y * sun.y + n.z * sun.z;
        const float el = toEye.x * sun.x + toEye.y * sun.y + toEye.z * sun.z;
        if (2.0f * ne * nl - el > 34.0f / 35.0f - 0.01f) // the shader's glint starts at 34/35
            return true;
    }
    return false;
}

int RetailWaterSurface(retail_ground::GroundField& field, const retail_ground::GroundWorld& world, float x, float z,
                       bool distant, float* outWaterY, uint8_t outColor[4], bool depthAlpha)
{
    retail_ground::GroundSurface surface;
    const float level = retail_ground::VisibleWater(world, field, x, z, distant, &surface);
    if (level == retail_ground::kNoWater)
        return 0;
    *outWaterY = level;
    const float water[3] = {surface.water.r, surface.water.g, surface.water.b};
    const float ground[3] = {surface.near.r, surface.near.g, surface.near.b};
    RetailWaterColour(water, ground, outColor);
    // The cheap river has no depth behind it to read: the depth of the water here takes the place of the opacity.
    if (depthAlpha)
        outColor[3] = static_cast<uint8_t>(
            static_cast<float>(outColor[3]) *
                fminf(fmaxf((surface.waterDepth - surface.waterShore) / kCheapRiverDepth, 0.0f), 1.0f) +
            0.5f);
    return surface.gulchShare > 0.99f ? kRetailRiver : 1;
}

bool RetailPuddleVertex(float groundY, float holes, const float ground[3], float* outY, uint8_t outColor[4])
{
    const float depth = floorf(fminf(fmaxf(holes, 0.0f), 1.0f) * 64.0f) / 64.0f - 0.05f;
    const bool wet = depth > 0.01f;
    *outY = groundY + depth;
    for (int i = 0; i < 3; ++i)
        outColor[i] = static_cast<uint8_t>(ByteFromUnit(ground[i]) / (wet ? 1u : 2u));
    outColor[3] = wet ? 10u : 0u;
    return wet;
}

uint8_t RetailLakeDepthByte(float depth)
{
    return ByteFromUnit((depth + kLakeFoamBelow) / (kLakeFoamBelow + kLakeFoamDeep));
}

bool RetailLakeDepths(RetailGroundHeightFn ground, void* context, std::vector<RetailWaterVertex>* vertices, std::vector<uint16_t>* lake,
                      const std::vector<uint16_t>& river)
{
    const size_t count = vertices->size();
    std::vector<int32_t> now(count, -1); // the vertex of the lake for each old one, -1: not looked at yet
    std::vector<bool> flows(count, false);
    for (const uint16_t i : river)
        flows[i] = true;
    bool shallow = false;
    for (uint16_t& i : *lake)
    {
        const uint16_t old = i;
        if (now[old] < 0)
        {
            RetailWaterVertex v = (*vertices)[old];
            v.a = RetailLakeDepthByte(v.y - ground(context, v.x, v.z));
            shallow = shallow || v.a < 255u;
            now[old] = flows[old] ? static_cast<int32_t>(vertices->size()) : old;
            if (flows[old])
                vertices->push_back(v);
            else
                (*vertices)[old] = v;
        }
        i = static_cast<uint16_t>(now[old]);
    }
    return shallow;
}

void RetailWaterLocalUv(float middleX, float middleZ, std::vector<RetailWaterVertex>* vertices)
{
    const float u0 = roundf(middleX / kRetailWaterUvPeriod) * kRetailWaterUvPeriod;
    const float v0 = roundf(middleZ / kRetailWaterUvPeriod) * kRetailWaterUvPeriod;
    for (RetailWaterVertex& v : *vertices)
    {
        v.u -= u0;
        v.v -= v0;
    }
}

float RetailWaterLocalScroll(float perSecond, float time)
{
    if (!(time > 1.0f))
        return perSecond;
    return static_cast<float>(fmod(static_cast<double>(perSecond) * time, 4.0) / time);
}

uint32_t BuildRetailPuddleTile(RetailPuddleSurfaceFn surface, void* context, float x0, float z0, float spacing,
                               std::vector<RetailWaterVertex>* vertices, std::vector<uint16_t>* indices)
{
    vertices->clear();
    indices->clear();
    float level[kVerts * kVerts];
    int8_t state[kVerts * kVerts];
    uint8_t colors[kVerts * kVerts][4];
    bool any = false;
    for (uint32_t v = 0u; v < kVerts * kVerts; ++v)
    {
        state[v] = static_cast<int8_t>(surface(context, x0 + static_cast<float>(v % kVerts) * spacing,
                                               z0 + static_cast<float>(v / kVerts) * spacing, false, &level[v], colors[v]));
        any = any || state[v] > 0;
    }
    if (!any)
        return 0u;

    int32_t remap[kVerts * kVerts];
    for (int32_t& r : remap)
        r = -1;
    for (uint32_t j = 0u; j < kRetailWaterTileCells; ++j)
    {
        for (uint32_t i = 0u; i < kRetailWaterTileCells; ++i)
        {
            const uint32_t corner[4] = {j * kVerts + i, j * kVerts + i + 1u, (j + 1u) * kVerts + i,
                                        (j + 1u) * kVerts + i + 1u};
            const uint32_t tri[2][3] = {{corner[0], corner[2], corner[1]}, {corner[1], corner[2], corner[3]}};
            for (const auto& t : tri)
            {
                if (!(state[t[0]] > 0 || state[t[1]] > 0 || state[t[2]] > 0))
                    continue;
                for (const uint32_t c : t)
                {
                    const float x = x0 + static_cast<float>(c % kVerts) * spacing;
                    const float z = z0 + static_cast<float>(c / kVerts) * spacing;
                    if (state[c] < 0)
                        state[c] = static_cast<int8_t>(surface(context, x, z, true, &level[c], colors[c]));
                    if (remap[c] < 0)
                    {
                        remap[c] = static_cast<int32_t>(vertices->size());
                        vertices->push_back(
                            {x, level[c], z, colors[c][2], colors[c][1], colors[c][0], colors[c][3], x, z});
                    }
                    indices->push_back(static_cast<uint16_t>(remap[c]));
                }
            }
        }
    }
    return static_cast<uint32_t>(indices->size() / 3u);
}

uint32_t BuildRetailWaterTile(RetailWaterSurfaceFn surface, void* context, float x0, float z0, float spacing,
                              std::vector<RetailWaterVertex>* vertices, std::vector<uint16_t>* indices,
                              uint32_t tileCells, std::vector<uint16_t>* riverIndices)
{
    vertices->clear();
    indices->clear();
    if (riverIndices)
        riverIndices->clear();
    const uint32_t cellsSide = (tileCells == 0u || tileCells > kRetailWaterTileCells) ? kRetailWaterTileCells : tileCells;
    const uint32_t vertsSide = cellsSide + 1u;
    float level[kVerts * kVerts];
    bool wet[kVerts * kVerts];
    bool river[kVerts * kVerts];
    uint8_t colors[kVerts * kVerts][4];
    bool any = false;
    for (uint32_t j = 0u; j < vertsSide; ++j)
    {
        for (uint32_t i = 0u; i < vertsSide; ++i)
        {
            const uint32_t v = j * vertsSide + i;
            const int kind = surface(context, x0 + static_cast<float>(i) * spacing,
                                     z0 + static_cast<float>(j) * spacing, &level[v], colors[v]);
            wet[v] = kind != 0;
            river[v] = kind == kRetailRiver;
            any = any || wet[v];
        }
    }
    if (!any)
        return 0u;

    int32_t remap[kVerts * kVerts];
    for (uint32_t v = 0u; v < vertsSide * vertsSide; ++v)
        remap[v] = -1;
    uint32_t cells = 0u;
    for (uint32_t j = 0u; j < cellsSide; ++j)
    {
        for (uint32_t i = 0u; i < cellsSide; ++i)
        {
            const uint32_t corner[4] = {j * vertsSide + i, j * vertsSide + i + 1u, (j + 1u) * vertsSide + i,
                                        (j + 1u) * vertsSide + i + 1u};
            float cellLevel = 0.0f;
            bool cellWet = false;
            for (const uint32_t c : corner)
            {
                if (wet[c] && (!cellWet || level[c] > cellLevel))
                    cellLevel = level[c];
                cellWet = cellWet || wet[c];
            }
            if (!cellWet)
                continue;
            uint16_t index[4];
            for (int k = 0; k < 4; ++k)
            {
                const uint32_t c = corner[k];
                if (remap[c] < 0)
                {
                    remap[c] = static_cast<int32_t>(vertices->size());
                    const uint8_t* color = wet[c] ? colors[c] : kDryColor;
                    RetailWaterVertex v;
                    v.x = x0 + static_cast<float>(c % vertsSide) * spacing;
                    v.z = z0 + static_cast<float>(c / vertsSide) * spacing;
                    v.y = wet[c] ? level[c] : cellLevel; // a dry corner keeps the level: the shore hides it
                    v.r = color[0];
                    v.g = color[1];
                    v.b = color[2];
                    v.a = color[3];
                    v.u = v.x;
                    v.v = v.z;
                    vertices->push_back(v);
                }
                index[k] = static_cast<uint16_t>(remap[c]);
            }
            const int tri[2][3] = {{0, 2, 1}, {1, 2, 3}};
            for (const auto& t : tri)
            {
                const bool flows = riverIndices && (river[corner[t[0]]] || river[corner[t[1]]] || river[corner[t[2]]]);
                std::vector<uint16_t>& list = flows ? *riverIndices : *indices;
                for (const int k : t)
                    list.push_back(index[k]);
            }
            ++cells;
        }
    }
    return cells;
}

#ifdef __vita__

namespace
{
constexpr uint32_t kKeepFrames = 600u;
constexpr uint32_t kJobs = 4u;
constexpr uint32_t kCommitsPerFrame = 2u;

tune::Tunable gWaterFar("waterfar", 0); // 0 = retail, 1 = all water cheap, > 1 = metres beyond which water uses cheap shader
tune::Tunable gWaterLod("waterlod", 0); // 0 = retail (24x24), 1 = coarser (12x12, fewer tiles), 2 = coarsest (8x8)
// Console diagnosis of the missing lake block (docs/LIGHTING.md), bit 1: no depth test or write; bit 2: gxm_drawgame.cpp.
tune::Tunable gWaterDbg("waterdbg", 0);
// Cheap water: 0 no glint of the sun, 1 the program with it only where a tile can show one, 2 everywhere.
tune::Tunable gWaterGlint("waterglint", 1);
// Texture coordinates counted from the middle of the tile: 1 = yes, 0 = from the middle of the world as in the original.
tune::Tunable gWaterUv("wateruv", 1);
// The bed of a lake with opaque water stays away where no line of sight comes to it (retail_ground_lake.h): 1. 2: checks every block that does
// by another way and says so in the log, 3: the same, but the check is told that every second water tile is missing, so it has to find something. Needs lakelid.
tune::Tunable gLakeBed("lakebed", 0);
// 1: the opaque lake has a lid of large triangles below its waves, seen only through the cracks between tiles of two sizes.
tune::Tunable gLakeLid("lakelid", 0);
// Foam at the shores of the opaque lake (RetailLakeDepths): 0 none, 1 on all tiles with shallow water, > 1 on those nearer than this, in metres.
tune::Tunable gLakeFoam("lakefoam", 0);
// How far the water's waves tilt, in degrees, for that choice.
tune::Tunable gGlintCone("glintcone", 30);

// ground_water.vhl/phl constants of the traced frames (C_WATER1..3, gWater.Settings0..3).
constexpr float kWaterVs[12] = {
    0.0f,   -0.12f,     0.2f,   0.0f, // C_WATER1: scroll, tile scale of the first normal layer
    -0.01f, 0.256745f,  -0.12f, 0.0f, // C_WATER2: the second layer
    0.25f,  0.4f,       1.0f,   0.0f, // C_WATER3: wave number, height, speed
};
constexpr float kWaterPs[16] = {
    0.4f,   0.45f, 0.27f,  20.0f, 0.015f, 0.25f, 100.0f, 0.2f,
    1.0f,   0.31f, 0.69f,  0.0f,  0.65f,  70.0f, 3.0f,   0.0f,
};

using retail_ground::TileKey;
using retail_ground::TileSelection;

uint64_t Packed(const TileKey& key)
{
    return (static_cast<uint64_t>(key.level) << 60) |
           (static_cast<uint64_t>(static_cast<uint32_t>(key.x) & 0x3FFFFFFFu) << 30) |
           static_cast<uint64_t>(static_cast<uint32_t>(key.z) & 0x3FFFFFFFu);
}

struct Tile
{
    VertexBuffer* vb = nullptr;
    IndexBuffer* ib = nullptr;
    IndexBuffer* riverIb = nullptr;
    EngineMesh mesh = {};  // lake and sea, or the puddles
    EngineMesh river = {}; // the same vertices
    Vec3f center = {0.0f, 0.0f, 0.0f};
    float radius = 0.0f;
    float halfHeight = 0.0f;
    uint32_t usedFrame = 0u;
    bool shallow = false; // lake with foam (only looked at with lakefoam)
    retail_ground::LakeCells lake;

    void Destroy(Renderer* r)
    {
        if (r && vb)
            r->DestroyVertexBuffer(vb);
        if (r && ib)
            r->DestroyIndexBuffer(ib);
        if (r && riverIb)
            r->DestroyIndexBuffer(riverIb);
        vb = nullptr;
        ib = nullptr;
        riverIb = nullptr;
    }
};

enum JobState : uint32_t { kIdle, kQueued, kDone };

struct Job
{
    uint32_t state = kIdle; // the main thread fills idle jobs, the worker takes queued ones
    TileKey key;
    bool puddle = false;
    std::vector<RetailWaterVertex> vertices;
    std::vector<uint16_t> indices, riverIndices;
    size_t waterVertices = 0u; // those of a lid come behind them
    bool shallow = false;
    retail_ground::LakeCells lake;
};
} // namespace

struct RetailWater::Impl
{
    std::shared_ptr<const retail_ground::GroundWorld> world;
    std::unique_ptr<retail_ground::GroundField> field; // the worker's
    Job jobs[kJobs];
    SceUID wake = -1;
    SceUID done = -1;
    SceUID thread = -1;
    bool quit = false;

    std::unordered_map<uint64_t, std::unique_ptr<Tile>> tiles;
    std::unordered_map<uint64_t, std::unique_ptr<Tile>> puddles;
    TileSelection selection, puddleSelection;
    alignas(16) uint8_t material[0xC4] = {};
    uint32_t frame = 0u;
    int waterLod = 0;
    bool localUv = true;
    bool depthAlpha = false; // all water is cheap: the vertices carry the depth (RetailWaterSurface)
    bool lakeLid = false;
    bool lakeFoam = false;
    bool chosen = false; // by Choose, for the Enqueue that follows
    retail_ground::LakeSheet sheet;
    std::vector<uint64_t> sheetKeys; // the tiles it is made of

    static int WorkerMain(SceSize, void* arg)
    {
        Impl& s = **static_cast<Impl**>(arg);
        while (sceKernelWaitSema(s.wake, 1, nullptr) >= 0 && !__atomic_load_n(&s.quit, __ATOMIC_ACQUIRE))
        {
            for (Job& job : s.jobs)
            {
                if (__atomic_load_n(&job.state, __ATOMIC_ACQUIRE) != kQueued)
                    continue;
                s.Build(&job);
                __atomic_store_n(&job.state, static_cast<uint32_t>(kDone), __ATOMIC_RELEASE);
                sceKernelSignalSema(s.done, 1);
                break;
            }
        }
        return 0;
    }

    // A puddle point: potholes lie on roads and on some levelled places only, and the ground is dear to evaluate.
    static int PuddlePoint(void* context, float x, float z, bool force, float* y, uint8_t color[4])
    {
        Impl& s = *static_cast<Impl*>(context);
        retail_ground::GroundField& field = *s.field;
        float distance;
        uint32_t type;
        retail_ground::FlatPlace place;
        if (!force && !field.NearestRoad(x, z, 16.0f, &distance, &type) && !(field.PlaceAt(x, z, &place) && place.potholes))
            return -1;
        retail_ground::GroundPoint point;
        retail_ground::GroundSurface surface;
        field.Evaluate(x, z, &point);
        field.Surface(point, Vec3f{0.0f, 1.0f, 0.0f}, 1.0f, &surface);
        if (force || surface.holes > 0.06f) // the holes close on slopes: now with the real normal
        {
            const float dx = field.Height(x - 1.0f, z) - field.Height(x + 1.0f, z);
            const float dz = field.Height(x, z - 1.0f) - field.Height(x, z + 1.0f);
            const float inv = 1.0f / sqrtf(dx * dx + dz * dz + 4.0f);
            field.Surface(point, Vec3f{dx * inv, 2.0f * inv, dz * inv}, 1.0f, &surface);
        }
        const float ground[3] = {surface.near.r, surface.near.g, surface.near.b};
        const bool wet = RetailPuddleVertex(point.height, surface.holes, ground, y, color);
        return wet && retail_ground::WaterLevel(point, surface) == retail_ground::kNoWater ? 1 : 0;
    }

    void Build(Job* job)
    {
        const float size = job->key.Size();
        const float west = static_cast<float>(job->key.x) * size, north = static_cast<float>(job->key.z) * size;
        if (job->puddle)
        {
            job->riverIndices.clear();
            job->shallow = false;
            BuildRetailPuddleTile(&PuddlePoint, this, west, north, size / static_cast<float>(kRetailWaterTileCells),
                                  &job->vertices, &job->indices);
            job->waterVertices = job->vertices.size();
            if (localUv)
                RetailWaterLocalUv(west + 0.5f * size, north + 0.5f * size, &job->vertices);
            return;
        }
        struct Source
        {
            Impl* s;
            bool distant;
        } source = {this, job->key.level == kRetailWaterLevels - 1u};
        const RetailWaterSurfaceFn surface = [](void* context, float x, float z, float* y, uint8_t color[4]) {
            const Source& c = *static_cast<const Source*>(context);
            return RetailWaterSurface(*c.s->field, *c.s->world, x, z, c.distant, y, color, c.s->depthAlpha);
        };
        const uint32_t cells = WaterLodParams(waterLod).tileCells;
        BuildRetailWaterTile(surface, &source, west, north, size / static_cast<float>(cells), &job->vertices,
                             &job->indices, cells, size < kRetailWaterDetailSize ? &job->riverIndices : nullptr);
        if (size >= kRetailWaterDetailSize)
            job->riverIndices.clear();
        const RetailGroundHeightFn height = [](void* context, float x, float z) {
            const Source& c = *static_cast<const Source*>(context);
            retail_ground::GroundPoint point;
            if (c.distant)
                c.s->field->EvaluateDistant(x, z, &point);
            else
                c.s->field->Evaluate(x, z, &point);
            return point.height;
        };
        job->shallow = lakeFoam && RetailLakeDepths(height, &source, &job->vertices, &job->indices, job->riverIndices);
        job->waterVertices = job->vertices.size();
        job->lake.Set(west, north, size, static_cast<int32_t>(cells), job->vertices, job->indices);
        if (lakeLid)
            retail_ground::AddLakeLid(job->lake, &job->vertices, &job->indices);
        if (lakeFoam) // none in the cracks
            for (size_t v = job->waterVertices; v < job->vertices.size(); ++v)
                job->vertices[v].a = 255u;
        if (localUv)
            RetailWaterLocalUv(west + 0.5f * size, north + 0.5f * size, &job->vertices);
    }

    bool Start(const std::shared_ptr<const retail_ground::GroundWorld>& w)
    {
        world = w;
        field.reset(new retail_ground::GroundField(world.get()));
        wake = sceKernelCreateSema("fuelgx_water_wake", 0, 0, kJobs + 1, nullptr);
        done = sceKernelCreateSema("fuelgx_water_done", 0, 0, kJobs + 1, nullptr);
        if (wake < 0 || done < 0)
            return false;
        // Below the game and the audio, like the ground workers.
        thread = sceKernelCreateThread("fuelgx_water", WorkerMain, fuelgx::load_turn::LoadPriority(sceKernelGetThreadCurrentPriority()) + 7, 256 * 1024,
                                       0, 0, nullptr);
        fuelgx::perf::PlaceWorker(thread, "water");
        Impl* self = this;
        return thread >= 0 && sceKernelStartThread(thread, sizeof(self), &self) >= 0;
    }

    void Stop(Renderer* r)
    {
        __atomic_store_n(&quit, true, __ATOMIC_RELEASE);
        if (thread >= 0)
        {
            sceKernelSignalSema(wake, 1);
            sceKernelWaitThreadEnd(thread, nullptr, nullptr);
            sceKernelDeleteThread(thread);
        }
        if (wake >= 0)
            sceKernelDeleteSema(wake);
        if (done >= 0)
            sceKernelDeleteSema(done);
        thread = wake = done = -1;
        DestroyTiles(r);
    }

    void DestroyTiles(Renderer* r)
    {
        for (auto* map : {&tiles, &puddles})
        {
            for (auto& kv : *map)
                kv.second->Destroy(r);
            map->clear();
        }
    }

    void DrainWorkers()
    {
        for (;;)
        {
            bool busy = false;
            for (Job& job : jobs)
            {
                const uint32_t st = __atomic_load_n(&job.state, __ATOMIC_ACQUIRE);
                if (st == kDone)
                    __atomic_store_n(&job.state, static_cast<uint32_t>(kIdle), __ATOMIC_RELEASE);
                else if (st != kIdle)
                    busy = true;
            }
            if (!busy)
                break;
            sceKernelWaitSema(done, 1, nullptr);
        }
        while (sceKernelPollSema(done, 1) >= 0)
        {
        }
    }

    // Indices and mesh of one kind of water over the vertices of a tile.
    static bool MakeMesh(Renderer* r, Tile& tile, const std::vector<uint16_t>& indices, uint32_t vertexCount,
                         uint16_t shaderId, IndexBuffer** ib, EngineMesh* mesh)
    {
        *ib = r->CreateIndexBuffer(static_cast<uint32_t>(indices.size()), BufferPoolManaged | BufferWriteOnly);
        void* idst = *ib ? gxm::LockIndexBuffer(*ib, 0u, 0u, 0u) : nullptr;
        if (!idst)
            return false;
        memcpy(idst, indices.data(), indices.size() * sizeof(uint16_t));
        gxm::UnlockIndexBuffer(*ib);
        mesh->stream0 = tile.vb;
        mesh->indices = *ib;
        mesh->primType = PrimitiveTriangleList;
        mesh->shaderId = shaderId;
        mesh->numVertices = static_cast<uint16_t>(vertexCount);
        mesh->primCount = static_cast<uint32_t>(indices.size() / 3u);
        mesh->stride = static_cast<uint16_t>(sizeof(RetailWaterVertex));
        return true;
    }

    // A built job becomes a tile; one without water stays as an empty tile.
    void Commit(Renderer* r, Job* job)
    {
        std::unique_ptr<Tile> tile(new Tile());
        tile->usedFrame = frame;
        if (!job->puddle)
            tile->lake = job->lake;
        tile->shallow = job->shallow;
        const std::vector<RetailWaterVertex>& vertices = job->vertices;
        if (!job->indices.empty() || !job->riverIndices.empty())
        {
            const uint32_t vbBytes = static_cast<uint32_t>(vertices.size() * sizeof(RetailWaterVertex));
            const uint32_t count = static_cast<uint32_t>(vertices.size());
            tile->vb = r->CreateVertexBuffer(vbBytes, BufferPoolManaged | BufferWriteOnly);
            void* vdst = tile->vb ? gxm::LockVertexBuffer(tile->vb, 0u, 0u, 0u) : nullptr;
            bool ok = vdst != nullptr;
            if (vdst)
            {
                memcpy(vdst, vertices.data(), vbBytes);
                gxm::UnlockVertexBuffer(tile->vb);
            }
            if (ok && !job->indices.empty())
                ok = MakeMesh(r, *tile, job->indices, count, job->puddle ? kRetailPuddleShaderId : kRetailWaterShaderId,
                              &tile->ib, &tile->mesh);
            if (ok && !job->riverIndices.empty())
                ok = MakeMesh(r, *tile, job->riverIndices, count, kRetailRiverShaderId, &tile->riverIb, &tile->river);
            if (!ok)
            {
                tile->Destroy(r);
            }
            else
            {
                float lo = vertices[0].y, hi = lo;
                for (size_t v = 0u; v < job->waterVertices; ++v)
                {
                    lo = fminf(lo, vertices[v].y);
                    hi = fmaxf(hi, vertices[v].y);
                }
                const float size = job->key.Size();
                tile->center = {(static_cast<float>(job->key.x) + 0.5f) * size, 0.5f * (lo + hi),
                                (static_cast<float>(job->key.z) + 0.5f) * size};
                tile->halfHeight = 0.5f * (hi - lo);
                tile->radius = sqrtf(0.5f * size * size + 0.25f * (hi - lo) * (hi - lo)) + 1.0f;
            }
        }
        std::unique_ptr<Tile>& slot = (job->puddle ? puddles : tiles)[Packed(job->key)];
        if (slot)
            slot->Destroy(r);
        slot = std::move(tile);
    }

    void Draw(Renderer* r, const WorldCullView& view, Tile& tile, const EngineMesh& mesh, uint8_t variant,
              RetailWater* water)
    {
        if (mesh.primCount == 0u || !SphereInView(view, tile.center, tile.radius))
            return;
        const int waterFar = std::max(gWaterFar.get(), 0);
        // With directbb the 3D goes straight to the display: there is no scene to copy and the full shader would read
        // black behind the water.
        const bool cheap = postfx::DirectBackBufferEnabled() || waterFar == 1 ||
                           (waterFar > 1 && NearestViewDepth(view, tile.center, tile.radius) > static_cast<float>(waterFar));
        r->SetMaterial(reinterpret_cast<const EngineMaterial*>(material));
        QueueItem& cur = CurrentQueueItem();
        // Kind 0x15: the scene so far is copied (sRenderTarget) before the first of these items.
        // Cheap distant water does not sample sRenderTarget, so kind 1 skips the copy when all water is cheap.
        cur.setKind(cheap ? 1u : 0x15u);
        cur.setSort(1u, 2u, 0u);
        cur.setVariant(cheap ? 6u : variant);
        cur.setFeatureMaskOr(1u); // bCompression#bCubemap
        cur.setFeatureMaskAnd(1u);
        const uint32_t depth = (gWaterDbg.get() & 1) ? 0u : static_cast<uint32_t>(flag::kDepthTest | flag::kDepthWrite);
        // The cheap puddle and river cannot mix with a scene copy: they blend over the ground and leave the depth alone.
        const bool sunk = cheap && water->seeThrough_ && mesh.shaderId == kRetailWaterShaderId;
        const bool blend = (cheap && mesh.shaderId != kRetailWaterShaderId) || sunk;
        cur.setRenderFlags(static_cast<uint16_t>(
            (blend ? (depth & static_cast<uint32_t>(flag::kDepthTest)) | flag::kBlend : depth) | flag::kAlphaTestOff |
            flag::kColorRGB | flag::kColorAlpha));
        cur.setDepthKey(fmaxf(Distance(tile.center, view.eye), 0.5f));
        cur.setTargetDescriptor(0u);
        const int glintMode = gWaterGlint.get();
        const bool glint = cheap && !sunk &&
                           (glintMode >= 2 || (glintMode == 1 && RetailWaterGlintPossible(
                                                     view.eye, water->light_, tile.center, tile.radius, tile.halfHeight,
                                                     static_cast<float>(gGlintCone.get()) * 0.01745329f)));
        // Water: 3 = cheap, 1 = cheap with the glint, 2 = cheap, see-through and with it
        const int foamMode = gLakeFoam.get();
        const bool foam = cheap && !sunk && tile.shallow && mesh.shaderId == kRetailWaterShaderId &&
                          (foamMode == 1 || (foamMode > 1 && NearestViewDepth(view, tile.center, tile.radius) < static_cast<float>(foamMode)));
        SetShaderTier(static_cast<uint8_t>((sunk ? 2u : cheap ? (glint ? 1u : 3u) : 0u) | (foam ? kShaderTierFoam : 0u)));
        const bool ok = r->EnqueueDrawItem(&mesh, 0u) >= 0;
        SetShaderTier(0u);
        if (ok)
        {
            ++water->tilesDrawn_;
            water->trianglesDrawn_ += mesh.primCount;
        }
    }

    // The settings the tiles are built with. True when they have changed: all tiles are gone then.
    bool TakeSettings(Renderer* r)
    {
        const int wantedLod = std::min(std::max(gWaterLod.get(), 0), 2);
        // The workers read these while they build: they change only after DrainWorkers, with all tiles thrown away.
        const bool wantDepth = postfx::DirectBackBufferEnabled() || gWaterFar.get() == 1;
        const bool wantLocalUv = gWaterUv.get() != 0;
        const bool wantLid = wantDepth && gLakeLid.get() > 0;
        const bool wantFoam = wantDepth && gLakeFoam.get() > 0;
        if (wantedLod == waterLod && wantDepth == depthAlpha && wantLocalUv == localUv && wantLid == lakeLid && wantFoam == lakeFoam)
            return false;
        DrainWorkers();
        {
            const load_turn::Hold turn("GPU finish");
            sceGxmFinish(gxm::g_tt.ctx);
        }
        DestroyTiles(r);
        waterLod = wantedLod;
        depthAlpha = wantDepth;
        localUv = wantLocalUv;
        lakeLid = wantLid;
        lakeFoam = wantFoam;
        return true;
    }

    // The tiles a camera at (x, z) needs, and which of them are missing.
    void Select(float x, float z)
    {
        const RetailWaterLodParams wp = WaterLodParams(waterLod);
        const float waterDrawDist = std::min(wp.maxDistance, RetailFarViewDistance());
        selection.Run(
            x, z, waterDrawDist,
            [this](const TileKey& key) {
                const auto it = tiles.find(Packed(key));
                if (it == tiles.end())
                    return false;
                it->second->usedFrame = frame;
                return true;
            },
            kRetailWaterLevels - 1u, wp.coarseSplit, wp.minLevel);
        // Puddles: only where their shader has not faded them out. The cells stay as fine as retail's near the camera
        // (coarser ones miss the small puddles); the coarsest water setting draws them half as far.
        puddleSelection.Run(
            x, z, waterLod >= 2 ? 0.5f * kRetailPuddleDistance : kRetailPuddleDistance,
            [this](const TileKey& key) {
                const auto it = puddles.find(Packed(key));
                if (it == puddles.end())
                    return false;
                it->second->usedFrame = frame;
                return true;
            },
            2u);
    }

    void MakeSheet()
    {
        bool same = sheetKeys.size() == selection.drawn.size();
        for (size_t i = 0; same && i < sheetKeys.size(); ++i)
            same = sheetKeys[i] == Packed(selection.drawn[i]);
        if (same)
            return;
        sheetKeys.clear();
        sheet.tiles.clear();
        for (const TileKey& key : selection.drawn)
        {
            sheetKeys.push_back(Packed(key));
            const Tile& tile = *tiles[Packed(key)];
            // Without a mesh there is no lake: a dry tile, or one that found no memory.
            sheet.tiles.push_back(tile.mesh.primCount != 0u ? tile.lake : retail_ground::LakeCells());
            retail_ground::LakeCells& at = sheet.tiles.back();
            at.size = key.Size();
            at.x0 = static_cast<float>(key.x) * at.size;
            at.z0 = static_cast<float>(key.z) * at.size;
            at.cells = static_cast<int32_t>(WaterLodParams(waterLod).tileCells);
        }
        ++sheet.serial;
        sheet.serial += sheet.serial == 0u;
    }

    // Takes finished tiles and chooses those of the picture.
    void BeginPicture(Renderer* r, const Vec3f& eye)
    {
        ++frame;
        if (TakeSettings(r))
        {
            sheetKeys.clear();
            BuildAll(r, eye.x, eye.z); // a setting was changed: the next picture has every tile
        }
        else
        {
            uint32_t commits = 0u;
            for (Job& job : jobs)
            {
                if (commits == kCommitsPerFrame || __atomic_load_n(&job.state, __ATOMIC_ACQUIRE) != kDone)
                    continue;
                Commit(r, &job);
                __atomic_store_n(&job.state, static_cast<uint32_t>(kIdle), __ATOMIC_RELEASE);
                ++commits;
            }
        }
        Select(eye.x, eye.z);
    }

    // Waits until no tile around (x, z) is missing.
    void BuildAll(Renderer* r, float x, float z)
    {
        const uint64_t began = sceKernelGetProcessTimeWide();
        const size_t before = tiles.size() + puddles.size();
        for (;;)
        {
            for (Job& job : jobs)
            {
                if (__atomic_load_n(&job.state, __ATOMIC_ACQUIRE) != kDone)
                    continue;
                Commit(r, &job);
                __atomic_store_n(&job.state, static_cast<uint32_t>(kIdle), __ATOMIC_RELEASE);
            }
            Select(x, z);
            if (selection.missing.empty() && puddleSelection.missing.empty())
                break;
            Dispatch();
            sceKernelWaitSema(done, 1, nullptr);
        }
        while (sceKernelPollSema(done, 1) >= 0)
        {
        }
        sceClibPrintf("[fuelgx] WATER: %u tiles built in %u ms\n", static_cast<unsigned>(tiles.size() + puddles.size() - before),
                      static_cast<unsigned>((sceKernelGetProcessTimeWide() - began) / 1000u));
    }

    // The missing tiles of both selections, nearest first.
    void Dispatch()
    {
        struct Wanted
        {
            TileKey key;
            float distance;
            bool puddle;
        };
        std::vector<Wanted> wanted;
        for (const TileSelection::Request& q : selection.missing)
            wanted.push_back({q.key, q.distance, false});
        for (const TileSelection::Request& q : puddleSelection.missing)
            wanted.push_back({q.key, q.distance, true});
        std::sort(wanted.begin(), wanted.end(), [](const Wanted& a, const Wanted& b) { return a.distance < b.distance; });
        size_t next = 0;
        for (Job& job : jobs)
        {
            if (__atomic_load_n(&job.state, __ATOMIC_ACQUIRE) != kIdle)
                continue;
            const auto underway = [this](const Wanted& w) {
                for (const Job& j : jobs)
                    if (__atomic_load_n(&j.state, __ATOMIC_ACQUIRE) != kIdle && j.key == w.key && j.puddle == w.puddle)
                        return true;
                return false;
            };
            while (next < wanted.size() && underway(wanted[next]))
                ++next;
            if (next == wanted.size())
                return;
            job.key = wanted[next].key;
            job.puddle = wanted[next++].puddle;
            __atomic_store_n(&job.state, static_cast<uint32_t>(kQueued), __ATOMIC_RELEASE);
            sceKernelSignalSema(wake, 1);
        }
    }
};

RetailWater::RetailWater() = default;
RetailWater::~RetailWater() = default; // Release() stops the worker and frees the buffers while the renderer is alive

void RetailWater::Release(Renderer* r)
{
    if (!impl_)
        return;
    impl_->Stop(r);
    impl_.reset();
}

bool RetailWater::Begin(Renderer* r, const std::shared_ptr<const retail_ground::GroundWorld>& world)
{
    if (impl_ && impl_->world != world)
        Release(r);
    if (!impl_)
    {
        impl_.reset(new Impl());
        if (!impl_->Start(world))
            Release(r);
    }
    return impl_ != nullptr;
}

void RetailWater::Prepare(Renderer* r, const std::shared_ptr<const retail_ground::GroundWorld>& world, float x, float z)
{
    if (!r || !world || !world->Ready() || !Begin(r, world))
        return;
    ++impl_->frame;
    impl_->TakeSettings(r);
    impl_->BuildAll(r, x, z);
}

const retail_ground::LakeSheet* RetailWater::Choose(Renderer* r, const WorldTerrain& terrain, const WorldCullView& view, uint32_t foam,
                                                    uint32_t normal)
{
    if (!r || gLakeBed.get() <= 0 || !terrain.ground || !terrain.ground->World()->Ready() || foam == 0u || normal == 0u || !Begin(r, terrain.ground->World()))
        return nullptr;
    Impl& s = *impl_;
    s.BeginPicture(r, view.eye);
    s.chosen = true;
    if (!s.depthAlpha || !s.lakeLid || seeThrough_ || (gWaterDbg.get() & 1) != 0) // depthAlpha: every lake is drawn opaque
        return nullptr;
    s.MakeSheet();
    s.sheet.mode = gLakeBed.get();
    return &s.sheet;
}

uint32_t RetailWater::Enqueue(Renderer* r, const WorldTerrain& terrain, const WorldCullView& view, float timeSeconds,
                              uint32_t foam, uint32_t normal, uint8_t variant)
{
    tilesDrawn_ = 0u;
    trianglesDrawn_ = 0u;
    if (!r || !terrain.ground || !terrain.ground->World()->Ready() || foam == 0u || normal == 0u)
        return 0u;
    if (!Begin(r, terrain.ground->World()))
        return 0u;
    Impl& s = *impl_;
    if (!s.chosen)
        s.BeginPicture(r, view.eye);
    s.chosen = false;

    const float one = 1.0f;
    const uint16_t bits = 1u;
    memset(s.material, 0, sizeof(s.material));
    for (const uint32_t off : {0x0Cu, 0x10u, 0x14u, 0x18u, 0x2Cu, 0x40u})
        memcpy(s.material + off, &one, 4u);
    memcpy(s.material + 0x44u, &bits, 2u);
    memcpy(s.material + bitmap::kMatOffTextureHandle0, &foam, 4u);              // sDiffuse
    memcpy(s.material + bitmap::kMatOffTextureHandle0 + 5u * 4u, &normal, 4u); // sNormalLocal

    QueueItem& cur = CurrentQueueItem();
    const uint8_t savedKind = cur.kind();
    const uint8_t savedSortA = cur.sortA();
    const uint8_t savedSortB = cur.sortB();
    const uint8_t savedSortC = cur.sortC();
    const uint8_t savedVariant = cur.variant();
    const uint16_t savedFlags = cur.renderFlags();
    const uint16_t savedMaskOr = cur.featureMaskOr();
    const uint16_t savedMaskAnd = cur.featureMaskAnd();
    const float savedDepthKey = cur.depthKey();

    Mat4 identity = {};
    identity.m[0] = identity.m[5] = identity.m[10] = identity.m[15] = 1.0f;
    r->SetObjectMatrix(identity);
    const float time = isfinite(timeSeconds) ? timeSeconds : 0.0f;
    if (uint8_t* constants = static_cast<uint8_t*>(r->AcquireStateBlock(7u))) // C_ATIME
    {
        memcpy(constants + 0x18u, &time, 4u);
    }
    r->ReleaseOverlappingStateBlocks(10u);
    if (uint8_t* water = static_cast<uint8_t*>(r->AcquireStateBlock(10u)))
    {
        float vs[12];
        memcpy(vs, kWaterVs, sizeof(vs));
        if (s.localUv)
            for (const int k : {0, 1, 4, 5})
                vs[k] = RetailWaterLocalScroll(vs[k], time);
        memcpy(water + 0x20u, vs, sizeof(vs));
        memcpy(water + 0x50u, kWaterPs, sizeof(kWaterPs));
    }

    for (const TileKey& key : s.selection.drawn)
    {
        Tile& tile = *s.tiles[Packed(key)];
        s.Draw(r, view, tile, tile.mesh, variant, this);
        s.Draw(r, view, tile, tile.river, variant, this);
    }
    for (const TileKey& key : s.puddleSelection.drawn) // after the lakes, as in the traced frames
    {
        Tile& tile = *s.puddles[Packed(key)];
        s.Draw(r, view, tile, tile.mesh, variant, this);
    }
    s.Dispatch();

    cur.setKind(savedKind);
    cur.setSort(savedSortA, savedSortB, savedSortC);
    cur.setVariant(savedVariant);
    cur.setRenderFlags(savedFlags);
    cur.setFeatureMaskOr(savedMaskOr);
    cur.setFeatureMaskAnd(savedMaskAnd);
    cur.setDepthKey(savedDepthKey);

    for (auto* map : {&s.tiles, &s.puddles})
    {
        for (auto it = map->begin(); it != map->end();)
        {
            if (s.frame - it->second->usedFrame > kKeepFrames)
            {
                it->second->Destroy(r);
                it = map->erase(it);
            }
            else
            {
                ++it;
            }
        }
    }
    return tilesDrawn_;
}

#endif // __vita__

} // namespace fuelgx
