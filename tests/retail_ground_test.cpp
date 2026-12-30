// Host tests of src/retail_ground*: the field on synthetic grids, roads and flat places (no retail data).
#include "fuelgx/mesh_order.h"
#include "retail_ground.h"
#include "retail_ground_horizon.h"
#include "retail_ground_pool.h"
#include "retail_ground_select.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <tuple>
#include <vector>

namespace
{

using namespace fuelgx;
using namespace fuelgx::retail_ground;

int g_failures = 0;

#define CHECK(cond, ...)                                 \
    do                                                   \
    {                                                    \
        if (!(cond))                                     \
        {                                                \
            fprintf(stderr, "FAIL line %d: ", __LINE__); \
            fprintf(stderr, __VA_ARGS__);                \
            fprintf(stderr, "\n");                       \
            ++g_failures;                                \
        }                                                \
    } while (0)

void Put32(std::vector<uint8_t>* v, uint32_t u)
{
    for (int i = 0; i < 4; ++i)
        v->push_back(static_cast<uint8_t>(u >> (8 * i)));
}
void PutF(std::vector<uint8_t>* v, float f)
{
    uint32_t u;
    memcpy(&u, &f, 4);
    Put32(v, u);
}

// A Format-6 grid whose 4x4 blocks are constant; value(bx, bz) gives the raw level.
template <typename F>
Format6ElevationGrid MakeGrid(uint32_t blocks, float maxQuant, F value)
{
    std::vector<uint8_t> p;
    Put32(&p, 20u + 8u + 8u + 4u * blocks * blocks);
    Put32(&p, blocks * 4u);
    Put32(&p, blocks * 4u);
    PutF(&p, 2.0f);
    Put32(&p, 0xFFFFFFFFu);
    PutF(&p, maxQuant);
    Put32(&p, 1u); // 4-bit dictionary blocks
    Put32(&p, 3u);
    p.insert(p.end(), 8u, 0u);
    for (uint32_t z = 0; z < blocks; ++z)
        for (uint32_t x = 0; x < blocks; ++x)
            Put32(&p, value(x, z));
    TerrainBinaryGridInfo info;
    Format6ElevationGrid grid;
    CHECK(ParseBinaryGridPayload(p.data(), p.size(), &info, &grid) && grid.IsValid(), "synthetic grid");
    return grid;
}

// Road network payload with one straight road of the given type along +X at z = roadZ.
std::vector<uint8_t> MakeRoad(uint8_t type, int32_t x0, int32_t x1, int32_t roadZ, int32_t step)
{
    std::vector<uint8_t> p;
    Put32(&p, 1u);
    p.resize(20u, 0u);
    const uint32_t count = static_cast<uint32_t>((x1 - x0) / step + 1);
    p.push_back(type);
    p.push_back(static_cast<uint8_t>(count));
    p.push_back(static_cast<uint8_t>(count >> 8));
    for (uint32_t i = 0; i < count; ++i)
    {
        const uint32_t x = static_cast<uint32_t>((x0 + static_cast<int32_t>(i) * step) * 4) & 0xFFFFFu;
        const uint32_t z = static_cast<uint32_t>(roadZ * 4) & 0xFFFFFu;
        const uint64_t v = (static_cast<uint64_t>(x) << 20) | z;
        for (int b = 4; b >= 0; --b)
            p.push_back(static_cast<uint8_t>(v >> (8 * b)));
    }
    return p;
}

void SetF(std::vector<uint8_t>* r, uint32_t o, float f) { memcpy(r->data() + o, &f, 4); }

std::vector<uint8_t> MakeFlat(float x, float y, float z, float halfU, float halfV)
{
    std::vector<uint8_t> r(GroundWorld::kFlatPlaceBytes, 0u);
    SetF(&r, 0x04, 0.0f);
    SetF(&r, 0x0C, 2.0f * halfV);
    SetF(&r, 0x18, 1.0f);
    SetF(&r, 0x24, 2.0f * halfU);
    SetF(&r, 0x34, x);
    SetF(&r, 0x38, y);
    SetF(&r, 0x3C, z);
    SetF(&r, 0x4C, 10.0f); // edge width
    SetF(&r, 0x50, 1.0f);
    r[0x78] = r[0x79] = 0xFFu; // no map
    r[0x7D] = 128u;
    return r;
}

} // namespace

// Drives with a vertex buffer that is full all the time, tiles that take several frames, and turns. No visible place may
// ever be without a tile, and no vertices that the GPU may still read may be overwritten.
struct DriveSetting
{
    const char* name;
    float farDistance;
    uint32_t minLevel, split;
    float cubeSplit;
    uint32_t capacity;
    bool allArrive; // false: the buffer is too small for the tiles that belong here, coarser ones have to do
};
void TestDrive(const DriveSetting& c)
{
    constexpr uint32_t kGpuFrames = 3u, kJobCount = 8u, kBuilt = 2u; // a job of two is done every other frame
    // Vertices per level as measured along the roads of the game, with their spread.
    const auto vertexCount = [](const TileKey& k)
    {
        constexpr uint32_t kLow[kTileLevels] = {625, 1258, 625, 625, 1250, 625, 625, 625, 625, 625, 625};
        constexpr uint32_t kSpread[kTileLevels] = {510, 774, 107, 132, 142, 1, 1, 1, 1, 1, 1};
        // The lower corners of the hanging edges (GroundTile::edges): up to 16 for each part
        constexpr uint32_t kEdges[kTileLevels] = {64, 67, 32, 32, 32, 16, 16, 16, 16, 16, 16};
        const uint32_t h = (static_cast<uint32_t>(k.x) * 73856093u) ^ (static_cast<uint32_t>(k.z) * 19349663u);
        return kLow[k.level] + (h >> 7) % kSpread[k.level] + kEdges[k.level];
    };
    struct Job
    {
        TileKey key;
        uint32_t state = 0u; // 0 = idle, 1 = being built, 2 = done
        uint32_t order = 0u;
    };
    struct Read
    {
        uint32_t first, count, frame;
    };
    TileStore<StoredTile> store;
    store.lookup = 2; // both ways of finding a tile
    store.ranges.Reset(c.capacity, kGpuFrames);
    Job jobs[kJobCount];
    std::vector<Read> reads; // vertices in frames the GPU may still draw
    uint32_t waits = 0u, refused = 0u, holes = 0u, open = 0u, overwritten = 0u, unready = 0u, peak = 0u, dispatched = 0u;

    const auto dispatch = [&]()
    {
        size_t next = 0u;
        for (Job& job : jobs)
        {
            if (job.state != 0u)
                continue;
            const auto underway = [&](const TileKey& key)
            { return std::any_of(jobs, jobs + kJobCount, [&](const Job& j) { return j.state != 0u && j.key == key; }); };
            while (next < store.wanted.size() && underway(store.wanted[next].key))
                ++next;
            if (next == store.wanted.size())
                return;
            job = {store.wanted[next++].key, 1u, ++dispatched};
        }
    };
    const auto commit = [&](Job* job, bool idle)
    {
        const TileUse use = store.UseOf(job->key);
        uint32_t first = 0u;
        const uint32_t count = vertexCount(job->key);
        const auto room = store.Place(job->key, count, use, idle, &first);
        if (room == TileStore<StoredTile>::Room::Later)
        {
            ++waits;
            return;
        }
        job->state = 0u;
        if (room == TileStore<StoredTile>::Room::No)
        {
            ++refused;
            return;
        }
        for (const Read& r : reads)
            overwritten += !idle && first < r.first + r.count && r.first < first + count ? 1u : 0u;
        std::unique_ptr<StoredTile> t(new StoredTile());
        t->key = job->key;
        t->firstVertex = first;
        t->vertexCount = count;
        store.Add(std::move(t), use);
    };

    float x = -51235.0f, z = -30272.0f, heading = 0.4f;
    for (uint32_t frame = 1u; frame <= 5400u; ++frame) // three minutes, about 10 km
    {
        const bool stands = frame > 5100u;
        const float speed = stands ? 0.0f : frame % 900u < 60u ? 100.0f : 55.0f; // the fastest vehicle, with bursts
        heading += frame % 1100u < 40u ? 0.08f : 0.004f * std::sin(static_cast<float>(frame) * 0.02f);
        const float vx = std::cos(heading) * speed, vz = std::sin(heading) * speed;
        x += vx / 30.0f;
        z += vz / 30.0f;
        ++store.frame;
        reads.erase(std::remove_if(reads.begin(), reads.end(), [&](const Read& r) { return store.frame - r.frame > kGpuFrames; }),
                    reads.end());
        store.Evict(60u, false);
        if (frame == 1u) // the picture is still black
        {
            for (store.Select(x, z, vx, vz, c.farDistance, c.minLevel, c.split); !store.now.missing.empty();
                 store.Select(x, z, vx, vz, c.farDistance, c.minLevel, c.split))
            {
                dispatch();
                for (Job& job : jobs)
                    if (job.state != 0u)
                        commit(&job, true);
                CHECK(refused == 0u, "%s: the first view has no room", c.name);
                if (refused != 0u)
                    return;
            }
        }
        for (Job& job : jobs)
            if (job.state == 2u)
                commit(&job, false);
        for (uint32_t n = frame % 2u != 0u ? kBuilt : 0u; n > 0u; --n) // the oldest ones are done next
        {
            Job* oldest = nullptr;
            for (Job& job : jobs)
                if (job.state == 1u && (oldest == nullptr || job.order < oldest->order))
                    oldest = &job;
            if (oldest != nullptr)
                oldest->state = 2u;
        }
        store.Select(x, z, vx, vz, c.farDistance, c.minLevel, c.split);
        dispatch();
        peak = std::max(peak, store.Vertices());
        holes += store.now.complete ? 0u : 1u;
        for (const TileKey& key : store.now.drawn)
        {
            const StoredTile* t = store.Find(key);
            unready += t == nullptr ? 1u : 0u;
            if (t != nullptr)
                reads.push_back({t->firstVertex, t->vertexCount, store.frame});
        }
        // The same without trust in the selection: points of the view distance, denser near the viewer.
        for (uint32_t n = 0u; n < 200u; ++n)
        {
            const float f = static_cast<float>(n) / 199.0f, r = f * f * f * c.farDistance;
            const float a = 2.39996f * static_cast<float>(n + frame);
            const float px = x + std::cos(a) * r, pz = z + std::sin(a) * r;
            uint32_t covers = 0u;
            for (const TileKey& k : store.now.drawn)
            {
                const float size = k.Size(), x0 = static_cast<float>(k.x) * size, z0 = static_cast<float>(k.z) * size;
                covers += px >= x0 && px < x0 + size && pz >= z0 && pz < z0 + size ? 1u : 0u;
            }
            open += covers == 1u || (covers == 0u && r > c.farDistance * 0.999f) ? 0u : 1u;
        }
        if (c.cubeSplit > 0.0f)
            store.SelectCube(x, z, c.farDistance, c.cubeSplit);
        else
            store.SkipCube(true);
        dispatch();
    }
    printf("  %s: %u vertices of %u, %u waits, %u refused, %zu missing at the end\n", c.name, peak, c.capacity, waits, refused,
           store.now.missing.size());
    CHECK(holes == 0u, "%s: %u frames with holes", c.name, holes);
    CHECK(open == 0u, "%s: %u points without exactly one tile", c.name, open);
    CHECK(unready == 0u, "%s: %u drawn tiles do not exist", c.name, unready);
    CHECK(overwritten == 0u, "%s: %u tiles over vertices in use", c.name, overwritten);
    CHECK(store.foundWrong == 0u, "%s: %u tiles found wrong", c.name, store.foundWrong);
    CHECK(!c.allArrive || store.now.missing.empty(), "%s: %zu tiles never came", c.name, store.now.missing.size());
}
void TestTileStore()
{
    constexpr uint32_t kBuffer = 6u * 65535u; // that of the renderer
    const DriveSetting settings[] = {
        {"original", 50200.0f, 0u, 100u, 0.125f, kBuffer, true},
        {"original, small buffer", 50200.0f, 0u, 100u, 0.125f, kBuffer * 85u / 100u, false},
        {"balanced", 50200.0f, 1u, 60u, 0.125f, kBuffer, true},
        {"balanced, small buffer", 50200.0f, 1u, 60u, 0.125f, kBuffer * 48u / 100u, false},
        {"performance", 8000.0f, 1u, 50u, 0.0f, kBuffer, true},
        {"performance, small buffer", 8000.0f, 1u, 50u, 0.0f, kBuffer * 36u / 100u, false},
        {"performance 70", 8000.0f, 1u, 70u, 0.0f, kBuffer, true},
        {"performance 70, small buffer", 8000.0f, 1u, 70u, 0.0f, kBuffer * 40u / 100u, false},
    };
    for (const DriveSetting& c : settings)
        TestDrive(c);
}

int main()
{
    // Uniform cubic B-spline: reproduces constants, and linear data away from the block steps.
    {
        const Format6ElevationGrid flat = MakeGrid(16u, 4095.0f, [](uint32_t, uint32_t) { return 819u; });
        GroundMap map;
        map.Init(&flat, 10000.0f);
        Vec3f n;
        const float h = map.EvalNormal(1234.5f, -4321.0f, &n);
        CHECK(std::fabs(h - 2000.0f) < 0.01f, "constant spline: %f", h);
        CHECK(std::fabs(n.y - 1.0f) < 1e-6f, "constant spline normal: %f", n.y);
        const Format6ElevationGrid ramp = MakeGrid(16u, 4095.0f, [](uint32_t x, uint32_t) { return 100u * x; });
        map.Init(&ramp, 4095.0f);
        float last = map.Eval(-60000.0f, 0.0f);
        for (float x = -59000.0f; x < 60000.0f; x += 1000.0f)
        {
            const float v = map.Eval(x, 0.0f);
            CHECK(v >= last - 1e-3f, "spline of a rising ramp falls at %f", x);
            last = v;
        }
        map.EvalNormal(0.0f, 0.0f, &n);
        CHECK(n.x < 0.0f && std::fabs(n.z) < 1e-6f, "normal leans away from the rise");
        // Beyond the border in z, unlike in x, the game loses the slope along x (0x0069CC00).
        for (const float z : {-71500.0f, 71500.0f})
        {
            map.EvalNormal(300.0f, z, &n);
            CHECK(n.x == 0.0f, "slope %f beyond the border at z = %f", n.x, z);
        }
    }

    Format6ElevationGrid grids[kGroundMapCount];
    grids[0] = MakeGrid(16u, 4095.0f, [](uint32_t x, uint32_t z) { return 200u + 4u * x + 7u * (z & 1u); });
    for (uint32_t i = 1; i < kGroundMapCount; ++i)
        grids[i] = MakeGrid(4u, 63.0f, [](uint32_t, uint32_t) { return 0u; });

    const std::vector<uint8_t> place = MakeFlat(-3000.0f, 700.0f, 2500.0f, 60.0f, 40.0f);
    auto world = std::make_shared<GroundWorld>();
    world->InitLandscape(1234u, place.data(), 1u, grids, kGroundMapCount);
    const std::vector<uint8_t> road = MakeRoad(11u, 0, 2000, 512, 40);
    CHECK(world->InitRoads(road.data(), road.size()), "synthetic road network");
    CHECK(world->Ready(), "world ready");
    bool seen[256] = {};
    for (uint8_t v : world->permutation)
        seen[v] = true;
    for (bool s : seen)
        CHECK(s, "not a permutation");

    // Two roads side by side: a road takes its shoulder from the widest one looked at before it. That order depends on where
    // they lie, as the game loads the ground square by square, and not on their numbers.
    {
        float heights[2][2];
        for (int swap = 0; swap < 2; ++swap)
        {
            std::vector<uint8_t> both = MakeRoad(swap ? 11u : 8u, 0, 960, swap ? 505 : 495, 40);
            const std::vector<uint8_t> second = MakeRoad(swap ? 8u : 11u, 0, 960, swap ? 495 : 505, 40);
            both[0] = 2u;
            both.insert(both.end(), second.begin() + 20, second.end());
            auto two = std::make_shared<GroundWorld>();
            two->InitLandscape(1234u, place.data(), 1u, grids, kGroundMapCount);
            CHECK(two->InitRoads(both.data(), both.size()) && two->roads.LineCount() == 2u, "two roads");
            GroundField f(two.get());
            heights[swap][0] = f.Height(480.0f, 487.5f);
            heights[swap][1] = f.Height(480.0f, 502.5f);
        }
        for (int k = 0; k < 2; ++k)
            CHECK(std::fabs(heights[0][k] - heights[1][k]) < 1e-3f, "the numbers of the roads count: %f and %f",
                  heights[0][k], heights[1][k]);
    }

    auto field = std::make_unique<GroundField>(world.get());
    // The authored flat place is level at its own height.
    for (float d : {-20.0f, 0.0f, 20.0f})
    {
        GroundPoint p;
        field->Evaluate(-3000.0f + d, 2500.0f + 0.5f * d, &p);
        CHECK(p.onFlat && std::fabs(p.height - 700.0f) < 0.5f, "flat place: %f", p.height);
    }
    // The road is found where it runs and only there.
    GroundPoint on, off;
    field->Evaluate(1000.0f, 512.0f, &on);
    field->Evaluate(1000.0f, 812.0f, &off);
    CHECK(on.onRoad && !off.onRoad, "road hit %d / %d", on.onRoad, off.onRoad);

    // A pure function of the position: another instance visiting in another order gives the same bits.
    auto other = std::make_unique<GroundField>(world.get());
    std::vector<float> first;
    for (int i = 0; i < 4000; ++i)
        first.push_back(field->Height(static_cast<float>((i * 37) % 1900), 400.0f + static_cast<float>((i * 53) % 230)));
    for (int i = 3999; i >= 0; --i)
    {
        const float h = other->Height(static_cast<float>((i * 37) % 1900), 400.0f + static_cast<float>((i * 53) % 230));
        CHECK(h == first[static_cast<size_t>(i)], "height depends on the visiting order at %d", i);
    }

    Ground ground(world);
    // Points 128 m apart share their places in the cache: asked for in turn, each keeps its own height
    for (int round = 0; round < 3; ++round)
        for (int i = 0; i < 4; ++i)
        {
            const float x = -3020.0f + 128.0f * static_cast<float>(i % 3), z = 690.0f + 128.0f * static_cast<float>(i / 3);
            const float kept = ground.Height(x, z), made = Ground(world).Height(x, z);
            CHECK(kept == made, "height at %f %f: %f kept, %f made", x, z, kept, made);
        }
    // The map height is the bare height map also where a place or a road shapes the ground.
    CHECK(ground.MapHeight(-3000.0f, 2500.0f) == field->Map(0u, -3000.0f, 2500.0f), "map height");
    CHECK(std::fabs(ground.MapHeight(-3000.0f, 2500.0f) - ground.Height(-3000.0f, 2500.0f)) > 1.0f, "map height on a flat place");
    for (int i = 0; i < 200; ++i)
    {
        const float x = 300.0f + static_cast<float>(i) * 3.0f, z = 560.0f - static_cast<float>(i);
        CHECK(std::fabs(ground.Height(x, z) - field->Height(x, z)) < 1e-3f, "facade differs at a lattice node");
        Vec3f n;
        ground.HeightNormal(x + 0.3f, z + 0.6f, &n);
        CHECK(std::fabs(n.x * n.x + n.y * n.y + n.z * n.z - 1.0f) < 1e-4f && n.y > 0.0f, "normal");
    }

    // Surface: the road is road, the flat place is not, weights are a partition.
    {
        std::string script = "{ Script \"GenWorld Colors\"\n{ Item\n";
        for (int i = 0; i < 118; ++i)
            script += "{ ItemColor\n{ \"01/01/2008 00:00\" " + std::to_string(i) + " 100 50 }\n}\n";
        auto coloured = std::make_shared<GroundWorld>();
        CHECK(coloured->InitColours(script.data(), script.size()), "colour script");
        CHECK(std::fabs(coloured->colours[1].r - 2.0f / 255.0f) < 1e-6f, "second colour is entry 2");
        CHECK(!coloured->InitColours("{ Script", 8u), "wrong script accepted");
        CHECK(world->InitColours(script.data(), script.size()), "colour script");
        GroundPoint p;
        GroundSurface s;
        ground.Surface(600.0f, 512.0f, 1.0f, &p, &s);
        CHECK(p.onRoad && s.roadShare > 0.5f, "road share %f", s.roadShare);
        ground.Surface(600.0f, 812.0f, 1.0f, &p, &s);
        CHECK(!p.onRoad && s.roadShare == 0.0f && s.decal == kNoDecal, "road beside the road");
        for (int i = 0; i < 300; ++i)
        {
            ground.Surface(static_cast<float>(i) * 11.0f, 500.0f + static_cast<float>(i), 1.0f, &p, &s);
            float sum = 0.0f;
            for (int k = 0; k < 4; ++k)
            {
                sum += s.layerWeight[k];
                CHECK((s.layerId[k] == kNoLayer) == (s.layerWeight[k] == 0.0f), "layer without weight");
                CHECK(k == 0 || s.layerWeight[k] <= s.layerWeight[k - 1], "layers not sorted");
            }
            CHECK(sum <= 1.0001f && s.near.g >= 0.0f && s.near.g <= 1.0f, "weights %f", sum);
        }
        // Snow goes by the height and slope of the map (0x004DE750, 0x006B9A40), not of the finished ground.
        {
            GroundField snowy(world.get());
            GroundPoint high;
            snowy.Evaluate(600.0f, 1400.0f, &high);
            high.mapHeight = high.height = 4000.0f;
            const Vec3f up = {0.0f, 1.0f, 0.0f}, steep = {0.8f, 0.6f, 0.0f};
            high.mapNormal = up;
            snowy.Surface(high, steep, 1.0f, &s);
            CHECK(s.snow > 0.9f, "no snow on a steep step of a snowy hill: %f", s.snow);
            high.mapNormal = steep;
            snowy.Surface(high, up, 1.0f, &s);
            CHECK(s.snow < 0.1f, "snow on a ledge of a steep mountain: %f", s.snow);
            high.mapNormal = up;
            high.mapHeight = 2000.0f;
            snowy.Surface(high, up, 1.0f, &s);
            CHECK(s.snow == 0.0f, "snow below the snow line: %f", s.snow);
        }
        // Where no grass grows lies bare soil, layers 0 and 1 (0x006BBB67): as grass to 30 and 31, so is the rest to them.
        {
            uint32_t bare = 0u;
            for (int i = 0; i < 300; ++i)
            {
                ground.Surface(static_cast<float>(i) * 11.0f, 900.0f + static_cast<float>(i), 1.0f, &p, &s);
                float soil = 0.0f, tufts = 0.0f;
                for (int k = 0; k < 4; ++k)
                {
                    soil += s.layerId[k] <= 1u ? s.layerWeight[k] : 0.0f;
                    tufts += s.layerId[k] == 30u || s.layerId[k] == 31u ? s.layerWeight[k] : 0.0f;
                }
                // With both halves of both among the four that are kept
                if (s.layerId[3] == kNoLayer && soil > 0.05f && tufts > 0.05f)
                {
                    ++bare;
                    CHECK(std::fabs(soil * s.grass - tufts * (1.0f - s.grass)) < 0.03f, "soil %f, grass %f of %f", soil, tufts, s.grass);
                }
                CHECK(s.grass > 0.5f || tufts <= soil + 0.03f || s.layerId[3] != kNoLayer, "dry ground without bare soil");
            }
            std::printf("points with bare soil and grass: %u\n", bare);
        }
        // The dry plains (map 18) are cracked clay, layer 24 of 0x006BB670; elsewhere there is none.
        {
            Format6ElevationGrid dry[kGroundMapCount];
            for (uint32_t i = 0; i < kGroundMapCount; ++i)
                dry[i] = grids[i];
            dry[18] = MakeGrid(4u, 63.0f, [](uint32_t, uint32_t) { return 63u; });
            auto plains = std::make_shared<GroundWorld>();
            plains->InitLandscape(1234u, place.data(), 1u, dry, kGroundMapCount);
            CHECK(plains->InitRoads(road.data(), road.size()) && plains->InitColours(script.data(), script.size()), "dry plains");
            Ground clay(plains);
            const auto share = [&](Ground& g, float x, float z) {
                g.Surface(x, z, 1.0f, &p, &s);
                float v = 0.0f;
                for (int k = 0; k < 4; ++k)
                    v += s.layerId[k] == 24u ? s.layerWeight[k] : 0.0f;
                return v;
            };
            CHECK(share(clay, 600.0f, 1400.0f) > 0.5f, "clay on the plain %f", share(clay, 600.0f, 1400.0f));
            CHECK(share(ground, 600.0f, 1400.0f) == 0.0f, "clay without a plain");
            CHECK(share(clay, 600.0f, 512.0f) < 0.5f, "clay on the road %f", share(clay, 600.0f, 512.0f));
        }
        // A lake fills its basin and nothing above its level.
        const Lake& lake = world->lakes[0];
        CHECK(world->LakeDepth(lake.x, lake.y - 5.0f, lake.z) == 5.0f, "lake depth");
        CHECK(world->LakeDepth(lake.x, lake.y + 5.0f, lake.z) == 0.0f, "lake above its level");
        CHECK(world->LakeDepth(lake.x + 9000.0f, lake.y - 5.0f, lake.z) == 0.0f, "lake outside its bounds");
    }

    // What the wheels feel: a partition, road on the road, the nearest lattice point, tarmac on raised objects.
    {
        float w[kSurfaceTypeCount], v[kSurfaceTypeCount], depth = 0.0f;
        for (int i = 0; i < 300; ++i)
        {
            const float x = static_cast<float>(i) * 11.0f, z = 500.0f + static_cast<float>(i);
            const float y = ground.Height(x, z);
            ground.DriveSurface(x, y, z, w, &depth);
            float sum = 0.0f;
            for (float f : w)
            {
                CHECK(f >= 0.0f && f <= 1.0f, "drive weight %f", f);
                sum += f;
            }
            CHECK(std::fabs(sum - 1.0f) < 1e-4f && depth >= 0.0f, "drive weights %f depth %f", sum, depth);
            float same = 0.0f;
            ground.DriveSurface(x + 0.4f, y, z - 0.4f, v, &same);
            CHECK(memcmp(w, v, sizeof(w)) == 0 && same == depth, "drive surface not constant in a cell");
            const float n = ground.MicroNoise(x + 0.3f, z);
            CHECK(n >= 0.0f && n <= 1.0f, "noise %f", n);
        }
        ground.DriveSurface(600.0f, ground.Height(600.0f, 512.0f), 512.0f, w, &depth);
        CHECK(w[0] + w[1] + w[2] > 0.5f, "road is not hard: %f %f %f", w[0], w[1], w[2]);
        ground.DriveSurface(600.0f, ground.Height(600.0f, 812.0f) + 3.0f, 812.0f, w, &depth);
        CHECK(w[0] == 1.0f, "raised object is not tarmac");
    }

    // Driving surfaces are a partition; the visible water lies the shore depth below the lake level.
    {
        GroundPoint p;
        GroundSurface s;
        float w[kSurfaceTypeCount];
        for (int i = 0; i < 200; ++i)
        {
            ground.Surface(static_cast<float>(i) * 17.0f, 505.0f + 0.1f * static_cast<float>(i), 1.0f, &p, &s);
            SurfaceTypes(p, s, w);
            float sum = 0.0f;
            for (float v : w)
            {
                CHECK(v >= 0.0f && v <= 1.0f, "surface share %f", v);
                sum += v;
            }
            CHECK(std::fabs(sum - 1.0f) < 1e-4f, "surface shares sum to %f", sum);
        }
        p = GroundPoint();
        s = GroundSurface();
        p.height = 748.0f;
        s.waterDepth = 7.0f;
        s.waterShore = 2.0f;
        CHECK(WaterLevel(p, s) == 753.0f, "water level %f", WaterLevel(p, s));
        SurfaceTypes(p, s, w);
        CHECK(w[0] == 1.0f, "lake bed drives as tarmac");
        s.waterDepth = 2.0f;
        CHECK(WaterLevel(p, s) == kNoWater, "water on the shore");
        s = GroundSurface();
        s.sand = 1.0f;
        SurfaceTypes(p, s, w);
        CHECK(std::fabs(w[9] - 1.0f) < 1e-6f, "sand %f", w[9]);
        s.stony = 1.0f;
        SurfaceTypes(p, s, w);
        CHECK(std::fabs(w[10] - 1.0f) < 1e-6f, "stony sand %f", w[10]);
    }

    // Tiles: neighbours share their edge, the morph targets are the vertices of the coarser tile.
    {
        auto builder = std::make_unique<GroundTileBuilder>(world.get());
        GroundTile a, b, parent;
        builder->Build({10, 21, 1u}, &a);
        builder->Build({11, 21, 1u}, &b);
        builder->Build({5, 10, 2u}, &parent);
        uint32_t covered = 0;
        for (const GroundPart& part : a.parts)
        {
            CHECK(part.firstIndex + part.indexCount <= a.indices.size(), "part beyond the indices");
            for (uint32_t i = 0; i < part.indexCount; ++i)
                CHECK(a.indices[part.firstIndex + i] < part.vertexCount, "index beyond the part");
            CHECK(part.blockEnd[kBlockCount - 1u] == part.indexCount, "blocks do not cover the part");
            if (part.pass != GroundPart::kNear && !part.blended)
                covered += part.indexCount;
        }
        CHECK(covered == 0u || covered == kTileIndices, "base pass covers %u indices", covered);
        // Narrow strips: the same triangles in every block, with less work for a chip that keeps 12 vertices.
        {
            auto narrow = std::make_unique<GroundTileBuilder>(world.get());
            narrow->SetNarrowStrips(true);
            GroundTile n;
            narrow->Build({10, 21, 1u}, &n);
            CHECK(n.parts.size() == a.parts.size() && n.vertices.size() == a.vertices.size(), "parts of narrow strips");
            const auto block = [](const GroundTile& t, const GroundPart& part, uint32_t from, uint32_t to) {
                std::vector<std::array<float, 9>> out((to - from) / 3u);
                for (uint32_t i = from; i < to; ++i)
                    memcpy(&out[(i - from) / 3u][(i - from) % 3u * 3u],
                           t.vertices[part.firstVertex + t.indices[part.firstIndex + i]].pos0, 12u);
                std::sort(out.begin(), out.end());
                return out;
            };
            uint32_t worked[2] = {};
            for (size_t p = 0; p < a.parts.size() && p < n.parts.size(); ++p)
            {
                CHECK(memcmp(a.parts[p].blockEnd, n.parts[p].blockEnd, sizeof(a.parts[p].blockEnd)) == 0, "blocks of part %zu", p);
                for (uint32_t b = 0; b < kBlockCount; ++b)
                {
                    const uint32_t from = b ? a.parts[p].blockEnd[b - 1u] : 0u, to = a.parts[p].blockEnd[b];
                    CHECK(block(a, a.parts[p], from, to) == block(n, n.parts[p], from, to), "part %zu block %u", p, b);
                }
                VertexWorkScratch scratch;
                worked[0] += CountVertexWork(&a.indices[a.parts[p].firstIndex], a.parts[p].indexCount, 12u, &scratch).worked;
                worked[1] += CountVertexWork(&n.indices[n.parts[p].firstIndex], n.parts[p].indexCount, 12u, &scratch).worked;
            }
            CHECK(worked[1] < worked[0], "vertices worked on: %u, narrow %u", worked[0], worked[1]);
        }
        // With the shorter split the 96 m tiles have near parts over their blocks with rock and nowhere else.
        {
            CHECK(a.steep == 0u && parent.steep == 0u, "rock blocks with the retail split");
            Format6ElevationGrid steepGrids[kGroundMapCount];
            steepGrids[0] = MakeGrid(64u, 4095.0f, [](uint32_t x, uint32_t z) { return ((x ^ z) & 1u) * 4000u; });
            for (uint32_t i = 1; i < kGroundMapCount; ++i)
                steepGrids[i] = MakeGrid(4u, 63.0f, [](uint32_t, uint32_t) { return 0u; });
            auto mountains = std::make_shared<GroundWorld>();
            mountains->InitLandscape(1234u, place.data(), 1u, steepGrids, kGroundMapCount);
            CHECK(mountains->InitRoads(road.data(), road.size()), "road in the mountains");
            auto shorter = std::make_unique<GroundTileBuilder>(mountains.get());
            shorter->SetSplit(true, 70u, 1u, 30u);
            shorter->SetMinPartTriangles(16u);
            uint32_t some = 0u, all = 0u, none = 0u;
            for (int32_t n = 0; n < 400; ++n)
            {
                GroundTile t;
                shorter->Build({(n % 20 - 10) * 13 + 5, (n / 20 - 10) * 13 + 10, 2u}, &t);
                (t.steep == 0u ? none : t.steep == (1u << kBlockCount) - 1u ? all : some) += 1u;
                uint32_t base[kBlockCount] = {}, near[kBlockCount] = {};
                for (const GroundPart& part : t.parts)
                    for (uint32_t b = 0; b < kBlockCount; ++b)
                        (part.pass == GroundPart::kNear ? near : base)[b] += part.blockEnd[b] - (b ? part.blockEnd[b - 1u] : 0u);
                for (uint32_t b = 0; b < kBlockCount; ++b)
                {
                    const uint32_t block = kTileIndices / kBlockCount;
                    CHECK(base[b] == block, "block %u: %u base indices", b, base[b]);
                    CHECK(near[b] == ((t.steep >> b & 1u) ? block : 0u), "block %u: %u near indices, steep %x", b, near[b], t.steep);
                }
                CHECK(t.parts[0].pass == GroundPart::kBase && !t.parts[0].blended, "the base comes first");
            }
            std::printf("96 m tiles with rock: %u in part, %u whole, %u none\n", some, all, none);
            CHECK(some > 0u && none > 0u, "no mixed tile in the sample");
        }
        // Shadow casters: every step covers the whole tile, with the triangle winding of the parts.
        GroundTile fine;
        builder->Build({21, 43, 0u}, &fine); // several near parts
        for (const GroundTile* tile : {&a, &fine})
        {
            const float size = tile->key.Size();
            for (int32_t step = 1; step <= 8; step *= 2)
            {
                const int32_t side = kTileCells / CoarseBlockCells(step);
                uint16_t indices[kTileIndices];
                uint16_t* end = indices;
                for (int32_t n = 0; n < side * side; ++n)
                    end = WriteCoarseBlock(tile->lattice, step, n % side, n / side, 0u, end);
                CHECK(end - indices == static_cast<ptrdiff_t>(kTileIndices) / (step * step), "%d indices with step %d",
                      static_cast<int>(end - indices), step);
                double area = 0.0;
                const auto twice = [&](const uint16_t* t, const uint32_t base) {
                    const float* p = tile->vertices[base + t[0]].pos0;
                    const float* q = tile->vertices[base + t[1]].pos0;
                    const float* r = tile->vertices[base + t[2]].pos0;
                    return (q[0] - p[0]) * (r[2] - p[2]) - (q[2] - p[2]) * (r[0] - p[0]);
                };
                const float sign = twice(tile->indices.data() + tile->parts[0].firstIndex, tile->parts[0].firstVertex);
                for (const uint16_t* t = indices; t < end; t += 3)
                {
                    const float one = twice(t, 0u);
                    CHECK(one * sign > 0.0f, "caster triangle turned over");
                    area += 0.5 * std::fabs(one);
                }
                CHECK(std::fabs(area - size * size) < 0.01 * size, "casters cover %f of %f m2", area, size * size);
            }
        }
        using Edge = std::map<std::pair<float, float>, float>;
        const auto collect = [](const GroundTile& tile, bool target)
        {
            Edge e;
            for (const GroundVertex& v : tile.vertices)
                e[target ? std::make_pair(v.pos1[0], v.pos1[2]) : std::make_pair(v.pos0[0], v.pos0[2])] =
                    target ? v.pos1[1] : v.pos0[1];
            return e;
        };
        const Edge ea = collect(a, false), eb = collect(b, false), ep = collect(parent, false), ta = collect(a, true);
        uint32_t shared = 0, targets = 0;
        for (const auto& kv : ea)
        {
            const auto it = eb.find(kv.first);
            if (it == eb.end())
                continue;
            ++shared;
            CHECK(it->second == kv.second, "crack of %f m", it->second - kv.second);
        }
        CHECK(shared == static_cast<uint32_t>(kTileSide), "%u shared vertices", shared);
        for (const auto& kv : ta)
        {
            const auto it = ep.find(kv.first);
            if (it == ep.end())
                continue;
            ++targets;
            CHECK(std::fabs(it->second - kv.second) < 1e-3f, "morph target %f, coarser tile %f", kv.second, it->second);
        }
        CHECK(targets == 169u, "%u of 169 morph targets are vertices of the coarser tile", targets);
    }

    // Horizon: a block is only left out when no line of sight reaches it.
    {
        const auto ground = [](float x, float z)
        { return 40.0f * std::sin(x * 0.011f) * std::cos(z * 0.017f) + 9.0f * std::sin(x * 0.05f + z * 0.03f); };
        const Vec3f eye = {3.0f, ground(3.0f, 5.0f) + 3.0f, 5.0f}, forward = {0.6f, -0.3f, 0.8f};
        std::vector<HorizonBlock> blocks;
        for (int32_t i = -40; i < 40; ++i)
        {
            for (int32_t j = -40; j < 40; ++j)
            {
                HorizonBlock b = {static_cast<float>(i) * 16.0f, static_cast<float>(j) * 16.0f, 16.0f, 1e9f, -1e9f, 0.0f, 0.0f, 0u};
                for (int32_t k = 0; k < 289; ++k)
                {
                    const float y = ground(b.x + static_cast<float>(k % 17), b.z + static_cast<float>(k / 17));
                    b.minY = std::min(b.minY, y - 0.3f);
                    b.maxY = std::max(b.maxY, y + 0.3f);
                }
                SquareDistance(b.x, b.z, b.size, eye.x, eye.z, &b.nearest, &b.farthest);
                b.id = static_cast<uint32_t>(i * 80 + j + 3240);
                blocks.push_back(b);
            }
        }
        std::vector<uint32_t> hidden;
        GroundHorizon horizon;
        horizon.Run(eye, forward, &blocks, [&](uint32_t id) { hidden.push_back(id); });
        CHECK(hidden.size() > 300u, "only %zu blocks hidden", hidden.size());
        uint32_t seen = 0;
        for (const uint32_t id : hidden)
        {
            const float x0 = static_cast<float>(static_cast<int32_t>(id / 80u) - 40) * 16.0f;
            const float z0 = static_cast<float>(static_cast<int32_t>(id % 80u) - 40) * 16.0f;
            for (int32_t k = 0; k < 25; ++k)
            {
                const float x = x0 + static_cast<float>(k % 5) * 4.0f, z = z0 + static_cast<float>(k / 5) * 4.0f;
                const float y = ground(x, z) + 0.05f;
                bool blocked = false;
                for (int32_t s = 1; s < 1000 && !blocked; ++s)
                {
                    const float f = static_cast<float>(s) * 0.001f;
                    blocked = ground(Lerp(eye.x, x, f), Lerp(eye.z, z, f)) > Lerp(eye.y, y, f);
                }
                seen += blocked ? 0u : 1u;
            }
        }
        CHECK(seen == 0u, "%u points of hidden blocks are visible", seen);
    }

    TestTileStore();

    // Selection: the ground is covered once whatever is ready, and neighbours are at most one level apart.
    {
        TileSelection sel;
        for (int step = 0; step < 40; ++step)
        {
            const float x = 137.0f * static_cast<float>(step), z = -71.0f * static_cast<float>(step);
            sel.Run(x, z, 20000.0f, [](const TileKey&) { return true; });
            CHECK(sel.complete && sel.missing.empty(), "complete with everything ready");
            double area = 0.0;
            for (size_t i = 0; i < sel.drawn.size(); ++i)
            {
                const TileKey& k = sel.drawn[i];
                const float s = k.Size(), x0 = static_cast<float>(k.x) * s, z0 = static_cast<float>(k.z) * s;
                area += static_cast<double>(s) * s;
                for (size_t j = 0; j < i; ++j)
                {
                    const TileKey& o = sel.drawn[j];
                    const float t = o.Size(), u0 = static_cast<float>(o.x) * t, v0 = static_cast<float>(o.z) * t;
                    const float overlapX = std::min(x0 + s, u0 + t) - std::max(x0, u0);
                    const float overlapZ = std::min(z0 + s, v0 + t) - std::max(z0, v0);
                    CHECK(overlapX <= 0.0f || overlapZ <= 0.0f, "tiles overlap");
                    const bool edge = (overlapX == 0.0f && overlapZ > 0.0f) || (overlapZ == 0.0f && overlapX > 0.0f);
                    CHECK(!edge || std::abs(static_cast<int>(k.level) - static_cast<int>(o.level)) <= 1,
                          "levels %u and %u share an edge", k.level, o.level);
                }
            }
            CHECK(area > 3.14159 * 20000.0 * 20000.0, "hole in the ground");
        }
        sel.Run(100.0f, 100.0f, 20000.0f, [](const TileKey& k) { return k.level >= 3u; });
        CHECK(sel.complete && !sel.missing.empty(), "coarser tiles stand in");
        sel.Run(100.0f, 100.0f, 20000.0f, [](const TileKey&) { return false; });
        CHECK(!sel.complete && sel.drawn.empty(), "nothing ready");

        // Coarser groundlod levels (1..3) with tightened 1.6 split: no cracks (<= 1 level apart), no overlap, full coverage.
        for (uint32_t lod = 1u; lod <= 3u; ++lod)
        {
            for (int step = 0; step < 10; ++step)
            {
                const float x = 137.0f * static_cast<float>(step), z = -71.0f * static_cast<float>(step);
                sel.Run(x, z, 20000.0f, [](const TileKey&) { return true; }, kTileLevels - 1u, 0.0f, lod, true);
                CHECK(sel.complete && sel.missing.empty(), "groundlod=%u complete", lod);
                double area = 0.0;
                for (size_t i = 0; i < sel.drawn.size(); ++i)
                {
                    const TileKey& k = sel.drawn[i];
                    CHECK(k.level >= lod, "groundlod=%u min level", lod);
                    const float s = k.Size(), x0 = static_cast<float>(k.x) * s, z0 = static_cast<float>(k.z) * s;
                    area += static_cast<double>(s) * s;
                    for (size_t j = 0; j < i; ++j)
                    {
                        const TileKey& o = sel.drawn[j];
                        const float t = o.Size(), u0 = static_cast<float>(o.x) * t, v0 = static_cast<float>(o.z) * t;
                        const float overlapX = std::min(x0 + s, u0 + t) - std::max(x0, u0);
                        const float overlapZ = std::min(z0 + s, v0 + t) - std::max(z0, v0);
                        CHECK(overlapX <= 0.0f || overlapZ <= 0.0f, "groundlod=%u tiles overlap", lod);
                        const bool edge = (overlapX == 0.0f && overlapZ > 0.0f) || (overlapZ == 0.0f && overlapX > 0.0f);
                        CHECK(!edge || std::abs(static_cast<int>(k.level) - static_cast<int>(o.level)) <= 1,
                              "groundlod=%u levels %u and %u share an edge", lod, k.level, o.level);
                    }
                }
                CHECK(area > 3.14159 * 20000.0 * 20000.0, "groundlod=%u horizon intact", lod);
            }
        }

        // groundsplit (75 / 60 / 50 / 40 %) for groundlod=0 and groundlod=1: crisp foreground, zero cracks, horizon intact.
        for (uint32_t lod = 0u; lod <= 1u; ++lod)
        {
            sel.Run(137.0f, -71.0f, 20000.0f, [](const TileKey&) { return true; }, kTileLevels - 1u, 0.0f, lod, lod > 0u, 100u);
            const size_t baseTiles = sel.drawn.size();
            for (const uint32_t pct : {75u, 60u, 50u, 40u})
            {
                for (uint32_t lv = lod; lv + 1u < kTileLevels; ++lv)
                    CHECK(MorphStart(lv, lod > 0u, pct, lod) >= 0.0f, "groundsplit=%u lod=%u MorphStart(%u) < 0", pct, lod, lv);
                for (int step = 0; step < 8; ++step)
                {
                    const float x = 137.0f * static_cast<float>(step), z = -71.0f * static_cast<float>(step);
                    sel.Run(x, z, 20000.0f, [](const TileKey&) { return true; }, kTileLevels - 1u, 0.0f, lod, lod > 0u, pct);
                    CHECK(sel.complete && sel.missing.empty(), "groundsplit=%u lod=%u complete", pct, lod);
                    if (step == 1)
                        CHECK(sel.drawn.size() < baseTiles, "groundsplit=%u lod=%u reduces tiles (%zu vs %zu)",
                              pct, lod, sel.drawn.size(), baseTiles);
                    double area = 0.0;
                    uint32_t fineCount = 0u;
                    for (size_t i = 0; i < sel.drawn.size(); ++i)
                    {
                        const TileKey& k = sel.drawn[i];
                        CHECK(k.level >= lod, "groundsplit=%u lod=%u min level", pct, lod);
                        if (k.level == lod)
                            ++fineCount;
                        const float s = k.Size(), x0 = static_cast<float>(k.x) * s, z0 = static_cast<float>(k.z) * s;
                        area += static_cast<double>(s) * s;
                        for (size_t j = 0; j < i; ++j)
                        {
                            const TileKey& o = sel.drawn[j];
                            const float t = o.Size(), u0 = static_cast<float>(o.x) * t, v0 = static_cast<float>(o.z) * t;
                            const float overlapX = std::min(x0 + s, u0 + t) - std::max(x0, u0);
                            const float overlapZ = std::min(z0 + s, v0 + t) - std::max(z0, v0);
                            CHECK(overlapX <= 0.0f || overlapZ <= 0.0f, "groundsplit=%u lod=%u overlap", pct, lod);
                            const bool edge = (overlapX == 0.0f && overlapZ > 0.0f) || (overlapZ == 0.0f && overlapX > 0.0f);
                            CHECK(!edge || std::abs(static_cast<int>(k.level) - static_cast<int>(o.level)) <= 1,
                                  "groundsplit=%u lod=%u levels %u and %u share edge", pct, lod, k.level, o.level);
                        }
                    }
                    CHECK(fineCount > 0u, "groundsplit=%u lod=%u keeps foreground level %u", pct, lod, lod);
                    CHECK(area > 3.14159 * 20000.0 * 20000.0, "groundsplit=%u lod=%u horizon intact", pct, lod);
                }
            }
        }
    }

    // GroundShaderTier: disabled at 0, distance == 1 applies unconditionally (depth == 0 foreground), > 1 switches at threshold.
    CHECK(GroundShaderTier(500.0f, 0.0f, 0.0f) == 0u, "default full shader");
    CHECK(GroundShaderTier(0.0f, 40.0f, 120.0f) == 0u, "foreground stays 3-bump when threshold > 1");
    CHECK(GroundShaderTier(0.0f, 1.0f, 80.0f) == 1u && GroundShaderTier(81.0f, 1.0f, 80.0f) == 2u, "1-bump everywhere at 1");
    CHECK(GroundShaderTier(0.0f, 0.0f, 1.0f) == 2u && GroundShaderTier(0.0f, 1.0f, 1.0f) == 2u, "0-bump everywhere at 1");
    CHECK(GroundShaderTier(79.0f, 80.0f, 0.0f) == 0u && GroundShaderTier(81.0f, 80.0f, 0.0f) == 1u, "1-bump threshold");
    CHECK(GroundShaderTier(199.0f, 80.0f, 200.0f) == 1u && GroundShaderTier(201.0f, 80.0f, 200.0f) == 2u, "0-bump threshold");
    CHECK(GroundShaderTier(50.0f, 0.0f, 40.0f) == 2u, "0-bump alone");

    // GroundFarDistance: 0/negative = retail 50200 m, > 0 clamped to [1000, 50200].
    CHECK(GroundFarDistance(0) == 50200.0f && GroundFarDistance(-100) == 50200.0f, "farview default");
    CHECK(GroundFarDistance(500) == 1000.0f && GroundFarDistance(8000) == 8000.0f && GroundFarDistance(90000) == 50200.0f,
          "farview clamp");

    if (g_failures == 0)
        printf("PASS retail_ground_test\n");
    return g_failures != 0;
}
