// Host test of the lake beds that are left out below opaque water (src/retail_ground_lake.h, tunables lakebed and lakelid) with the ground and the
// water of the game: from cameras of races and free ride and from others all around the shores the ground that is left and the water with its waves are
// drawn, and then no pixel of a block left out may lie in front of them. Then the same with a rule broken on purpose, which the picture has to show.
// Skipped without the game data.
//   lake_bed_test          the test
//   lake_bed_test points   a line for each camera with wrong pixels
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <set>
#include <thread>
#include <tuple>
#include <vector>

#include "fuelgx/retail_water.h"
#include "fuelgx/world_lod.h"
#include "fuelgx/world_terrain.h"
#include "ground_picture.h"
#include "hill_cameras.h"
#include "retail_ground.h"
#include "retail_ground_field.h"
#include "retail_ground_lake.h"
#include "retail_ground_mesh.h"
#include "retail_ground_select.h"
#include "retail_path.h"

using namespace fuelgx;
using namespace fuelgx::retail_ground;

namespace
{

constexpr uint32_t kLod = 1u, kSplit = 70u, kFade = 30u; // Performance and Quality
constexpr float kReach = 8000.0f;
constexpr int kWaterLod = 2;

// The slowest places of CR20 in Quality on the console, one of CR3
constexpr HillCamera kSlow[] = {
    {"cr20_a", {-53154.8f, 1023.3f, 190.3f}, {-53170.2f, 1018.8f, 202.24f}, 73.5f}, {"cr20_b", {-53153.2f, 1023.6f, 199.3f}, {-53161.28f, 1019.14f, 217.04f}, 77.5f},
    {"cr20_c", {-53127.3f, 1024.2f, 169.8f}, {-53140.24f, 1020.08f, 184.48f}, 81.6f}, {"cr3", {-51287.1f, 755.8f, -30043.4f}, {-51303.4f, 750.28f, -30033.22f}, 71.1f},
};

enum class Broken { No, HalfWater, NoLid };

struct Count
{
    uint32_t cameras = 0u, blocks = 0u, beds = 0u, left = 0u, wrong = 0u, bare = 0u, lid = 0u;
    void Add(const Count& o)
    {
        cameras += o.cameras, blocks += o.blocks, beds += o.beds, left += o.left, wrong += o.wrong, bare += o.bare, lid += o.lid;
    }
};

bool Outside(const Lens& l, const Vec3f& lo, const Vec3f& hi)
{
    for (const Vec4f& p : l.planes)
        if (p.x * (p.x > 0.0f ? hi.x : lo.x) + p.y * (p.y > 0.0f ? hi.y : lo.y) + p.z * (p.z > 0.0f ? hi.z : lo.z) + p.w < 0.0f)
            return true;
    return false;
}

class Scene
{
public:
    explicit Scene(const GroundWorld* world) : world_(world), field_(world), builder_(world)
    {
        builder_.SetMinPartTriangles(16u);
        builder_.SetSplit(true, kSplit, kLod, kFade);
        builder_.SetEdges(true);
    }

    Count Look(const HillCamera& c, float seconds, Broken broken)
    {
        Count count;
        count.cameras = 1u;
        const Lens lens = MakeLens(c);
        const auto ready = [](const TileKey&) { return true; };
        const RetailWaterLodParams wp = WaterLodParams(kWaterLod);
        TileSelection water, ground;
        water.Run(lens.eye.x, lens.eye.z, std::min(wp.maxDistance, kReach), ready, kRetailWaterLevels - 1u, wp.coarseSplit, wp.minLevel);
        std::vector<LakeCells> sheet;
        for (const TileKey& key : water.drawn)
            sheet.push_back(Water(key, broken != Broken::NoLid).lake);
        ground.Run(lens.eye.x, lens.eye.z, kReach, ready, kTileLevels - 1u, 0.0f, kLod, true, kSplit);

        std::vector<LakeTops> tops(ground.drawn.size());
        std::vector<const LakeCells*> near;
        LakeBeds beds;
        beds.Begin(lens.eye);
        std::vector<uint32_t> left(ground.drawn.size(), 0u), seen(ground.drawn.size(), 0u);
        const auto each = [&](const TileKey& key, const GroundTile& t, auto&& use) {
            const float size = key.Size(), block = size / kTileBlocks;
            for (uint32_t n = 0; n < kBlockCount; ++n)
                use(n, static_cast<float>(key.x + 1) * size - block * static_cast<float>(n % kTileBlocks + 1u),
                    static_cast<float>(key.z + 1) * size - block * static_cast<float>(n / kTileBlocks + 1u), block, t.blockMinY[n], t.blockMaxY[n]);
        };
        for (uint32_t i = 0; i < ground.drawn.size(); ++i)
        {
            const GroundTile& t = Ground(ground.drawn[i]);
            FindLakeTops(t.key, t.lake, t.blockMinY, t.blockMaxY, sheet, &near, &tops[i]);
            beds.AddTile(static_cast<float>(t.key.x) * t.key.Size(), static_cast<float>(t.key.z) * t.key.Size(), t.key.Size());
            each(t.key, t, [&](uint32_t n, float x, float z, float size, float lo, float hi) {
                float nearest, farthest;
                SquareDistance(x, z, size, lens.eye.x, lens.eye.z, &nearest, &farthest);
                if (nearest > kReach || Outside(lens, {x, lo, z}, {x + size, hi, z + size}))
                    return;
                seen[i] |= 1u << n;
                ++count.blocks;
                if ((tops[i].bed >> n & 1u) == 0u)
                    return;
                ++count.beds;
                beds.AddBed(x, z, size, lo, hi, tops[i].level[n], i * kBlockCount + n);
            });
        }
        if (beds.Empty())
            return count;
        for (uint32_t i = 0; i < ground.drawn.size(); ++i)
            each(ground.drawn[i], Ground(ground.drawn[i]), [&](uint32_t n, float x, float z, float size, float, float) {
                if (!Outside(lens, {x, beds.Lowest(), z}, {x + size, beds.Highest(), z + size}))
                    beds.AddOpen(x, z, size, tops[i].top[n]);
            });
        beds.Run([&](uint32_t id) { left[id / kBlockCount] |= 1u << (id % kBlockCount), ++count.left; });
        if (count.left == 0u)
            return count;

        std::vector<float> depth(static_cast<size_t>(kW * kH), 0.0f);
        const auto nearer = [&](int at, float z) { depth[static_cast<size_t>(at)] = std::max(depth[static_cast<size_t>(at)], z); };
        std::set<std::tuple<uint32_t, int32_t, int32_t>> sizes;
        for (const TileKey& key : ground.drawn)
            sizes.insert(std::make_tuple(key.level, key.x, key.z));
        for (uint32_t i = 0; i < ground.drawn.size(); ++i)
        {
            const TileKey& key = ground.drawn[i];
            constexpr int32_t kNext[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
            uint32_t sides = SidesTowards(key, lens.eye.x, lens.eye.z); // as Impl::Select in retail_ground_draw.cpp
            for (uint32_t side = 0; side < 4u; ++side)
                if (sizes.count(std::make_tuple(key.level, key.x + kNext[side][0], key.z + kNext[side][1])) != 0u)
                    sides &= ~(1u << side);
            Draw(lens, Ground(key), seen[i] & ~left[i], nearer, sides);
        }
        for (const TileKey& key : water.drawn)
        {
            if (broken == Broken::HalfWater && ((key.x + key.z) & 1) != 0)
                continue;
            const WaterTile& t = Water(key, broken != Broken::NoLid);
            count.lid += t.lidTriangles;
            const auto at = [&](uint16_t v) {
                const RetailWaterVertex& w = t.vertices[v];
                return Vec3f{w.x, w.y - kLakeWave * (std::sin(-w.x * 0.25f + seconds) * 0.5f + 0.5f), w.z}; // vh_water_anim
            };
            for (size_t k = 0; k + 2u < t.indices.size(); k += 3u)
            {
                const Vec3f p[3] = {at(t.indices[k]), at(t.indices[k + 1u]), at(t.indices[k + 2u])};
                Raster(lens, p, nearer);
            }
        }
        for (uint32_t i = 0; i < ground.drawn.size(); ++i)
            Draw(lens, Ground(ground.drawn[i]), left[i], [&](int at, float z) {
                const float d = depth[static_cast<size_t>(at)];
                count.wrong += z > d;
                count.bare += d == 0.0f;
            });
        return count;
    }

private:
    struct WaterTile
    {
        std::vector<RetailWaterVertex> vertices;
        std::vector<uint16_t> indices; // of the lake; rivers do not hide their bed
        LakeCells lake;
        uint32_t lidTriangles = 0u;
    };
    const WaterTile& Water(const TileKey& key, bool lid)
    {
        auto& t = water_[std::make_tuple(key.level, key.x, key.z, lid)];
        if (t)
            return *t;
        t = std::make_unique<WaterTile>();
        struct Source
        {
            Scene* s;
            bool distant;
        } source = {this, key.level == kRetailWaterLevels - 1u};
        const uint32_t cells = WaterLodParams(kWaterLod).tileCells;
        const float size = key.Size(), x = static_cast<float>(key.x) * size, z = static_cast<float>(key.z) * size;
        std::vector<uint16_t> river;
        BuildRetailWaterTile(
            [](void* context, float px, float pz, float* y, uint8_t colour[4]) {
                const Source& s = *static_cast<const Source*>(context);
                return RetailWaterSurface(s.s->field_, *s.s->world_, px, pz, s.distant, y, colour, true);
            },
            &source, x, z, size / static_cast<float>(cells), &t->vertices, &t->indices, cells, size < kRetailWaterDetailSize ? &river : nullptr);
        t->lake.Set(x, z, size, static_cast<int32_t>(cells), t->vertices, t->indices);
        const size_t before = t->indices.size();
        if (lid)
            AddLakeLid(t->lake, &t->vertices, &t->indices);
        t->lidTriangles = static_cast<uint32_t>((t->indices.size() - before) / 3u);
        return *t;
    }
    const GroundTile& Ground(const TileKey& key)
    {
        auto& t = tiles_[std::make_tuple(key.level, key.x, key.z)];
        if (!t)
        {
            t = std::make_unique<GroundTile>();
            builder_.Build(key, t.get());
        }
        return *t;
    }
    template <typename Pixel>
    static void Draw(const Lens& l, const GroundTile& t, uint32_t blocks, Pixel&& pixel, uint32_t sides = 0u)
    {
        const float band = MorphBand(t.key.level, kFade), start = MorphStart(t.key.level, true, kSplit, kLod) + 0.5f * t.key.Size() - band;
        const auto moved = [&](uint32_t vertex) { // where the shader has it
            const GroundVertex& v = t.vertices[vertex];
            const float dx = v.pos0[0] - l.eye.x, dz = v.pos0[2] - l.eye.z;
            const float m = std::min(std::max((std::sqrt(dx * dx + dz * dz) - start) / band, 0.0f), 1.0f);
            return Vec3f{v.pos0[0] + m * (v.pos1[0] - v.pos0[0]), v.pos0[1] + m * (v.pos1[1] - v.pos0[1]), v.pos0[2] + m * (v.pos1[2] - v.pos0[2])};
        };
        for (; blocks != 0u; blocks &= blocks - 1u)
        {
            const int32_t n = __builtin_ctz(blocks);
            uint16_t indices[kBlockCells * kBlockCells * 6];
            const uint16_t* end = WriteCoarseBlock(t.lattice, 1, n % kTileBlocks, n / kTileBlocks, 0u, indices);
            for (const uint16_t* k = indices; k < end; k += 3)
            {
                const Vec3f p[3] = {moved(k[0]), moved(k[1]), moved(k[2])};
                Raster(l, p, pixel);
            }
            // The walls under the edges towards tiles of another size
            for (uint32_t hang = sides & BlockSides(static_cast<uint32_t>(n)), side = 0u; hang != 0u; hang >>= 1, ++side)
                for (const GroundPart& part : t.parts)
                {
                    const uint32_t e = BlockEdge(static_cast<uint32_t>(n), side), first = e > 0u ? part.edgeEnd[e - 1u] : 0u;
                    for (uint32_t k = first; (hang & 1u) != 0u && !part.blended && k + 2u < part.edgeEnd[e]; k += 3u)
                    {
                        const uint16_t* i = t.edges.data() + part.firstEdge + k;
                        const Vec3f p[3] = {moved(part.firstVertex + i[0]), moved(part.firstVertex + i[1]), moved(part.firstVertex + i[2])};
                        Raster(l, p, pixel);
                    }
                }
        }
    }

    const GroundWorld* world_;
    GroundField field_;
    GroundTileBuilder builder_;
    std::map<std::tuple<uint32_t, int32_t, int32_t>, std::unique_ptr<GroundTile>> tiles_;
    std::map<std::tuple<uint32_t, int32_t, int32_t, bool>, std::unique_ptr<WaterTile>> water_;
};

// Cameras around the lakes: from the middle of each outwards until the water ends, there and before it, low and high.
std::vector<HillCamera> ShoreCameras(const GroundWorld* world)
{
    std::vector<HillCamera> out;
    GroundField field(world);
    for (size_t k = 0; k < world->lakes.size(); ++k)
        for (int turn = 0; turn < 5; ++turn)
        {
            const float a = 1.2566f * static_cast<float>(turn) + 0.7f * static_cast<float>(k), dx = std::sin(a), dz = std::cos(a);
            const auto level = [&](float r) {
                GroundSurface s;
                return VisibleWater(*world, field, world->lakes[k].x + r * dx, world->lakes[k].z + r * dz, false, &s);
            };
            float r = 100.0f, water = level(r);
            if (water == kNoWater)
                continue;
            for (float y; r < 9000.0f && (y = level(r + 50.0f)) != kNoWater; r += 50.0f)
                water = y;
            constexpr float kUp[] = {2.5f, 6.0f, 20.0f, 60.0f, 200.0f}, kTurn[] = {3.1f, 2.0f, 1.2f, 4.2f, 0.0f}, kBefore[] = {-40.0f, 10.0f, 60.0f, 300.0f, 700.0f};
            const float at = r - kBefore[(static_cast<size_t>(turn) + k) % 5u];
            HillCamera c = {"shore", {world->lakes[k].x + at * dx, 0.0f, world->lakes[k].z + at * dz}, {}, 75.0f};
            c.eye[1] = std::max(water, field.Height(c.eye[0], c.eye[2]) + 1.0f) + kUp[turn];
            const float look = a + kTurn[(static_cast<size_t>(turn) + 2u * k) % 5u];
            c.target[0] = c.eye[0] + 20.0f * std::sin(look);
            c.target[1] = c.eye[1] - 1.0f - 2.0f * static_cast<float>(turn);
            c.target[2] = c.eye[2] + 20.0f * std::cos(look);
            out.push_back(c);
        }
    return out;
}

// A bed of 100 m, 1000 m ahead and 10 m below the water; the eye 20 m above it. Its lines of sight meet the water 680 to 780 m away.
int OpenBlocks()
{
    struct Case
    {
        const char* name;
        float x, z, size, top;
        bool left;
    };
    constexpr float kLevel = 500.0f;
    constexpr Case kCases[] = {
        {"nothing open", 0.0f, 0.0f, 0.0f, 1e9f, true},          {"open where they meet the water", -50.0f, 700.0f, 100.0f, 480.0f, false},
        {"the same, as high as the lake", -50.0f, 700.0f, 100.0f, kLevel, true}, {"open below them", -50.0f, 200.0f, 100.0f, 480.0f, true},
        {"open beside them", 300.0f, 700.0f, 100.0f, 480.0f, true}, {"open behind the bed", -50.0f, 1300.0f, 100.0f, 480.0f, true},
        {"a narrow open one", 20.0f, 730.0f, 5.0f, 499.0f, false},
    };
    int failed = 0;
    for (const Case& c : kCases)
    {
        LakeBeds beds;
        beds.Begin({0.0f, kLevel + 20.0f, 0.0f});
        beds.AddTile(-50.0f, 1000.0f, 100.0f);
        beds.AddBed(-50.0f, 1000.0f, 100.0f, kLevel - 10.0f, kLevel - 9.0f, kLevel, 7u);
        if (c.size > 0.0f)
            beds.AddOpen(c.x, c.z, c.size, c.top);
        bool left = false;
        beds.Run([&](uint32_t id) { left = id == 7u; });
        if (left != c.left)
            std::printf("  bed %s: %s\n", c.name, left ? "left out" : "drawn"), ++failed;
    }
    LakeBeds low; // too near to the water for the near plane
    low.Begin({0.0f, kLevel + 1.0f, 0.0f});
    low.AddTile(-50.0f, 1000.0f, 100.0f);
    low.AddBed(-50.0f, 1000.0f, 100.0f, kLevel - 10.0f, kLevel - 9.0f, kLevel, 7u);
    failed += !low.Empty();
    return failed;
}

} // namespace

int main(int argc, char** argv)
{
    WorldTerrain terrain;
    const WorldTerrainBuildOptions options;
    if (!LoadWorldTerrainFromFile(RetailPath("WORLD/USA1.DPC").c_str(), &terrain, &options) || !terrain.ground)
    {
        std::printf("lake_bed_test: no game data, skipped\n");
        return 0;
    }
    const std::shared_ptr<const GroundWorld> world = terrain.ground->World();
    const bool tell = argc > 1 && std::strcmp(argv[1], "points") == 0;
    std::vector<HillCamera> cameras(std::begin(kSlow), std::end(kSlow));
    cameras.insert(cameras.end(), std::begin(kHillCameras), std::end(kHillCameras));
    const std::vector<HillCamera> shores = ShoreCameras(world.get());
    cameras.insert(cameras.end(), shores.begin(), shores.end());

    constexpr size_t kThreads = 4u;
    int failed = OpenBlocks();
    const auto run = [&](const char* what, Broken broken, size_t every) {
        Count sum, part[kThreads], slow;
        std::vector<std::thread> threads;
        for (size_t t = 0; t < kThreads; ++t)
            threads.emplace_back([&, t] {
                Scene scene(world.get());
                for (size_t i = t * cameras.size() / kThreads; i < (t + 1u) * cameras.size() / kThreads; ++i)
                {
                    if (i % every != 0u && i >= 4u)
                        continue;
                    const Count c = scene.Look(cameras[i], 1.7f * static_cast<float>(i), broken);
                    part[t].Add(c);
                    if (i == 0u)
                        slow = c;
                    if (tell && c.wrong != 0u)
                        std::printf("  camera %zu %s at %.1f %.1f %.1f: %u pixels, %u over nothing\n", i, cameras[i].name, static_cast<double>(cameras[i].eye[0]),
                                    static_cast<double>(cameras[i].eye[1]), static_cast<double>(cameras[i].eye[2]), c.wrong, c.bare);
                }
            });
        for (std::thread& t : threads)
            t.join();
        for (const Count& c : part)
            sum.Add(c);
        std::printf("%s: %u cameras, %u blocks in view, %u of them bed, %u left out (%u at the slowest place of CR20), %u triangles of lids; pixels of them in front %u, over "
                    "nothing %u\n", what, sum.cameras, sum.blocks, sum.beds, sum.left, slow.left, sum.lid, sum.wrong, sum.bare);
        failed += (sum.wrong != 0u) != (broken != Broken::No);
        if (broken == Broken::No)
            failed += slow.left < 250u || sum.left * 2u < sum.beds;
    };
    run("as in the game", Broken::No, 1u);
    run("half of the water missing", Broken::HalfWater, 7u);
    run("without the lids", Broken::NoLid, 3u);
    std::printf("lake_bed_test: %s\n", failed ? "FAIL" : "ok");
    return failed ? 1 : 0;
}
