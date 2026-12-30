// Host test of the search for ground that hills hide (src/retail_ground_horizon.h, tunable hillpieces) with the ground of the game: from 124
// cameras of races and free ride on the console (tests/hill_cameras.h) the ground is drawn once without the blocks left out, and then no pixel of
// a block left out may lie in front. The ground is solid for this: where two sizes of tiles meet, the coarser one has begun to move to the next size
// before the finer one has arrived, and leaves a gap of up to some metres through which one looks below the ground (in the game too, whatever is
// left out). A wall down from the edges of the drawn tiles closes them. What is seen of blocks left out through the gaps is counted apart.
// Second, the hanging edges of the tiles (GroundTile::edges, tunable groundedges), drawn as the game draws them, have to close every gap.
// Skipped without the game data.
//   hill_pieces_test          the test, with the triangles left out for 1 and 3 pieces a side
//   hill_pieces_test points   a line for each pixel that is wrong
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <set>
#include <thread>
#include <tuple>
#include <vector>

#include "fuelgx/world_lod.h"
#include "fuelgx/world_terrain.h"
#include "ground_picture.h"
#include "hill_cameras.h"
#include "retail_ground_field.h"
#include "retail_ground_horizon.h"
#include "retail_ground_mesh.h"
#include "retail_ground_pool.h"
#include "retail_ground_select.h"
#include "retail_path.h"

#include "retail_ground.h"

using namespace fuelgx;
using namespace fuelgx::retail_ground;

namespace
{

constexpr int kSides[] = {1, kBlockPieces};
constexpr uint32_t kBlockTriangles = kBlockCells * kBlockCells * 2;

struct Settings
{
    const char* name;
    uint32_t lod, split, fade;
    float reach;
};
constexpr Settings kSettings[] = {{"Performance and Quality", 1u, 70u, 30u, 8000.0f}, {"Original", 0u, 100u, 100u, 20000.0f}};

struct Count
{
    uint64_t blocks = 0u, left[4] = {}, wrong[4] = {}, bare[4] = {}, gaps[4] = {}; // by the pieces a side; `gaps`: seen through gaps only
    uint64_t open[4] = {}, still[4] = {}, hung = 0u; // pixels of all gaps, and of those that are left with hanging edges; triangles of these with 1
    double ns[4] = {};
    size_t bytes = 0u, tiles = 0u, largest = 0u;
    void Add(const Count& o)
    {
        blocks += o.blocks;
        bytes = std::max(bytes, o.bytes);
        tiles = std::max(tiles, o.tiles);
        largest = std::max(largest, o.largest);
        for (int i = 0; i < 4; ++i)
            left[i] += o.left[i], wrong[i] += o.wrong[i], bare[i] += o.bare[i], gaps[i] += o.gaps[i], ns[i] += o.ns[i], open[i] += o.open[i], still[i] += o.still[i];
        hung += o.hung;
    }
};

class Scene
{
public:
    Scene(const GroundWorld* world, const Settings& s, bool tell) : settings_(s), builder_(world), tell_(tell)
    {
        builder_.SetMinPartTriangles(16u);
        builder_.SetEdges(true);
        builder_.SetSplit(s.lod > 0u, s.split, s.lod, s.fade);
    }
    // `lower`: metres taken from the highest point of every block, a wrong bound that the picture has to show
    void Look(const HillCamera& c, Count* count, float lower = 0.0f)
    {
        const Lens lens = MakeLens(c);
        TileSelection sel;
        sel.Run(lens.eye.x, lens.eye.z, settings_.reach, [](const TileKey&) { return true; }, kTileLevels - 1u, 0.0f, settings_.lod,
                settings_.lod > 0u, settings_.split);
        std::vector<HorizonBlock> blocks;
        std::vector<std::pair<const GroundTile*, uint32_t>> of;
        drawn_.clear();
        for (const TileKey& key : sel.drawn)
            drawn_.insert(std::make_tuple(key.level, key.x, key.z));
        for (const TileKey& key : sel.drawn)
        {
            const float size = key.Size(), block = size / kTileBlocks, x0 = static_cast<float>(key.x) * size, z0 = static_cast<float>(key.z) * size;
            if (Outside(lens, {x0, -500.0f, z0}, {x0 + size, 5000.0f, z0 + size}))
                continue;
            const GroundTile* t = Tile(key);
            for (uint32_t n = 0; n < kBlockCount; ++n)
            {
                HorizonBlock b;
                b.x = x0 + size - block * static_cast<float>(n % kTileBlocks + 1u);
                b.z = z0 + size - block * static_cast<float>(n / kTileBlocks + 1u);
                b.size = block;
                b.minY = t->blockMinY[n];
                b.maxY = std::max(t->blockMaxY[n] - lower, b.minY);
                b.pieces = &t->pieces[n];
                SquareDistance(b.x, b.z, block, lens.eye.x, lens.eye.z, &b.nearest, &b.farthest);
                if (b.nearest > settings_.reach || Outside(lens, {b.x, b.minY, b.z}, {b.x + block, b.maxY, b.z + block}))
                    continue;
                b.id = static_cast<uint32_t>(blocks.size());
                blocks.push_back(b);
                of.push_back({t, n});
            }
        }
        count->blocks += blocks.size();
        count->tiles = std::max(count->tiles, sel.drawn.size());
        const Vec3f forward = {lens.planes[0].x + lens.planes[1].x, 0.0f, lens.planes[0].z + lens.planes[1].z};
        for (const int side : kSides)
        {
            std::vector<uint8_t> hidden(blocks.size(), 0u);
            const auto hide = [&](uint32_t id) { hidden[id] = 1u; };
            const auto t0 = std::chrono::steady_clock::now();
            if (side == 1)
                horizon_.Run(lens.eye, forward, &blocks, hide);
            else
                horizon_.RunPieces(lens.eye, forward, blocks, hide);
            count->ns[side] += std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count();
            count->left[side] += static_cast<uint64_t>(std::count(hidden.begin(), hidden.end(), 1u));
            std::fill(depth_.begin(), depth_.end(), 0.0f);
            for (size_t i = 0; i < blocks.size(); ++i)
                if (!hidden[i])
                    Draw(lens, *of[i].first, of[i].second, [&](int at, float z) { Nearer(&depth_, at, z); });
            solid_ = depth_;
            for (size_t i = 0; i < blocks.size(); ++i)
                if (!hidden[i])
                    DrawWalls(lens, *of[i].first, of[i].second, [&](int at, float z) { Nearer(&solid_, at, z); });
            hung_ = depth_;
            for (size_t i = 0; i < blocks.size(); ++i)
                if (!hidden[i])
                    count->hung += DrawEdges(lens, *of[i].first, of[i].second, [&](int at, float z) { Nearer(&hung_, at, z); }) * (side == 1);
            for (size_t at = 0; at < solid_.size(); ++at)
            {
                count->open[side] += solid_[at] > depth_[at] * 1.0001f;
                count->still[side] += solid_[at] > hung_[at] * 1.0001f;
            }
            if (tell_)
                std::printf("%s side %d: %llu pixels of gaps so far\n", c.name, side, static_cast<unsigned long long>(count->open[side]));
            for (size_t i = 0; i < blocks.size(); ++i)
                if (hidden[i])
                    Draw(lens, *of[i].first, of[i].second, [&](int at, float z) {
                        const float d = solid_[static_cast<size_t>(at)];
                        if (z <= d)
                        {
                            count->gaps[side] += z > depth_[static_cast<size_t>(at)];
                            return;
                        }
                        ++count->wrong[side];
                        count->bare[side] += d == 0.0f;
                        if (tell_)
                            std::printf("%s side %d pixel %d %d: left out %.3f m, drawn %.3f m, level %u block %u, %.0f m tile\n", c.name, side, at % kW, at / kW, 1.0f / z,
                                        d > 0.0f ? 1.0f / d : -1.0f, of[i].first->key.level, of[i].second, of[i].first->key.Size());
                    });
        }
        count->bytes = horizon_.PieceBytes();
        count->largest = largest_;
    }

private:
    static bool Outside(const Lens& l, const Vec3f& lo, const Vec3f& hi)
    {
        for (const Vec4f& p : l.planes)
            if (p.x * (p.x > 0.0f ? hi.x : lo.x) + p.y * (p.y > 0.0f ? hi.y : lo.y) + p.z * (p.z > 0.0f ? hi.z : lo.z) + p.w < 0.0f)
                return true;
        return false;
    }
    const GroundTile* Tile(const TileKey& key)
    {
        auto& t = tiles_[std::make_tuple(key.level, key.x, key.z)];
        if (!t)
        {
            t = std::make_unique<GroundTile>();
            builder_.Build(key, t.get());
            largest_ = std::max(largest_, t->vertices.size());
        }
        return t.get();
    }
    static void Nearer(std::vector<float>* depth, int at, float z) { (*depth)[static_cast<size_t>(at)] = std::max((*depth)[static_cast<size_t>(at)], z); }
    // Where the shader has a vertex
    Vec3f Moved(const Lens& l, const GroundTile& t, uint32_t vertex) const
    {
        const GroundVertex& v = t.vertices[vertex];
        const float band = MorphBand(t.key.level, settings_.fade);
        const float start = MorphStart(t.key.level, settings_.lod > 0u, settings_.split, settings_.lod) + 0.5f * t.key.Size() - band;
        const float dx = v.pos0[0] - l.eye.x, dz = v.pos0[2] - l.eye.z;
        const float m = std::min(std::max((std::sqrt(dx * dx + dz * dz) - start) / band, 0.0f), 1.0f);
        return {v.pos0[0] + m * (v.pos1[0] - v.pos0[0]), v.pos0[1] + m * (v.pos1[1] - v.pos0[1]), v.pos0[2] + m * (v.pos1[2] - v.pos0[2])};
    }
    template <typename Pixel>
    void Draw(const Lens& l, const GroundTile& t, uint32_t n, Pixel&& pixel) const
    {
        uint16_t indices[kBlockTriangles * 3u];
        WriteCoarseBlock(t.lattice, 1, static_cast<int32_t>(n % kTileBlocks), static_cast<int32_t>(n / kTileBlocks), 0u, indices);
        for (uint32_t k = 0; k < kBlockTriangles; ++k)
        {
            const Vec3f p[3] = {Moved(l, t, indices[k * 3u]), Moved(l, t, indices[k * 3u + 1u]), Moved(l, t, indices[k * 3u + 2u])};
            Raster(l, p, pixel);
        }
    }
    // Down from the edges the block has towards tiles of another size
    template <typename Pixel>
    void DrawWalls(const Lens& l, const GroundTile& t, uint32_t n, Pixel&& pixel) const
    {
        const int32_t bx = static_cast<int32_t>(n % kTileBlocks) * kBlockCells, bz = static_cast<int32_t>(n / kTileBlocks) * kBlockCells;
        const auto wall = [&](int32_t x0, int32_t z0, int32_t x1, int32_t z1) {
            const Vec3f a = Moved(l, t, t.lattice[z0 * kTileSide + x0]), b = Moved(l, t, t.lattice[z1 * kTileSide + x1]);
            const Vec3f c = {a.x, a.y - 60.0f, a.z}, d = {b.x, b.y - 60.0f, b.z};
            const Vec3f p[3] = {a, b, c}, q[3] = {b, d, c};
            Raster(l, p, pixel);
            Raster(l, q, pixel);
        };
        // Lattice points count down from the highest x and z.
        const auto other = [&](int32_t dx, int32_t dz) { return drawn_.count(std::make_tuple(t.key.level, t.key.x + dx, t.key.z + dz)) == 0u; };
        const bool x0 = bx == 0 && other(1, 0), x1 = bx + kBlockCells == kTileCells && other(-1, 0);
        const bool z0 = bz == 0 && other(0, 1), z1 = bz + kBlockCells == kTileCells && other(0, -1);
        for (int32_t k = 0; k < kBlockCells; ++k)
        {
            if (x0)
                wall(0, bz + k, 0, bz + k + 1);
            if (x1)
                wall(kTileCells, bz + k, kTileCells, bz + k + 1);
            if (z0)
                wall(bx + k, 0, bx + k + 1, 0);
            if (z1)
                wall(bx + k, kTileCells, bx + k + 1, kTileCells);
        }
    }

    // The walls the tile has for this, as retail_ground_draw.cpp chooses them; returns their number of triangles
    template <typename Pixel>
    uint32_t DrawEdges(const Lens& l, const GroundTile& t, uint32_t n, Pixel&& pixel) const
    {
        const auto other = [&](int32_t dx, int32_t dz) { return drawn_.count(std::make_tuple(t.key.level, t.key.x + dx, t.key.z + dz)) == 0u; };
        const uint32_t open = (other(1, 0) ? 1u : 0u) | (other(-1, 0) ? 2u : 0u) | (other(0, 1) ? 4u : 0u) | (other(0, -1) ? 8u : 0u);
        const uint32_t sides = BlockSides(n) & open & SidesTowards(t.key, l.eye.x, l.eye.z);
        uint32_t triangles = 0u;
        for (uint32_t side = 0; side < 4u; ++side)
            for (const GroundPart& part : t.parts)
            {
                if ((sides & 1u << side) == 0u || part.blended)
                    continue;
                const uint32_t e = BlockEdge(n, side), end = part.edgeEnd[e];
                for (uint32_t k = e > 0u ? part.edgeEnd[e - 1u] : 0u; k < end; k += 3u, ++triangles)
                {
                    const uint16_t* c = &t.edges[part.firstEdge + k];
                    const Vec3f p[3] = {Moved(l, t, part.firstVertex + c[0]), Moved(l, t, part.firstVertex + c[1]), Moved(l, t, part.firstVertex + c[2])};
                    // The chip leaves out triangles that turn their back to the eye.
                    const Vec3f u = {p[1].x - p[0].x, p[1].y - p[0].y, p[1].z - p[0].z}, v = {p[2].x - p[0].x, p[2].y - p[0].y, p[2].z - p[0].z};
                    if (Dot(Cross(u, v), {l.eye.x - p[0].x, l.eye.y - p[0].y, l.eye.z - p[0].z}) * Front(l, t) > 0.0f)
                        Raster(l, p, pixel);
                }
            }
        return triangles;
    }
    // The sign of the same product for the ground itself, seen from above
    float Front(const Lens& l, const GroundTile& t) const
    {
        const Vec3f a = Moved(l, t, t.lattice[0]), b = Moved(l, t, t.lattice[2]), c = Moved(l, t, t.lattice[2 * kTileSide]);
        return Cross({b.x - a.x, b.y - a.y, b.z - a.z}, {c.x - a.x, c.y - a.y, c.z - a.z}).y > 0.0f ? 1.0f : -1.0f;
    }

    size_t largest_ = 0u; // vertices of a tile

    const Settings& settings_;
    GroundTileBuilder builder_;
    bool tell_;
    GroundHorizon horizon_;
    std::map<std::tuple<uint32_t, int32_t, int32_t>, std::unique_ptr<GroundTile>> tiles_;
    std::set<std::tuple<uint32_t, int32_t, int32_t>> drawn_;
    std::vector<float> depth_ = std::vector<float>(static_cast<size_t>(kW * kH)), solid_, hung_;
};

} // namespace

int main(int argc, char** argv)
{
    WorldTerrain terrain;
    const WorldTerrainBuildOptions options;
    if (!LoadWorldTerrainFromFile(RetailPath("WORLD/USA1.DPC").c_str(), &terrain, &options) || !terrain.ground)
    {
        std::printf("hill_pieces_test: no game data, skipped\n");
        return 0;
    }
    const std::shared_ptr<const GroundWorld> world = terrain.ground->World();
    const bool tell = argc > 1 && std::strcmp(argv[1], "points") == 0;
    constexpr size_t kCameras = sizeof(kHillCameras) / sizeof(kHillCameras[0]);
    int failed = 0;
    for (const Settings& s : kSettings)
    {
        constexpr size_t kThreads = 4u;
        Count part[kThreads], sum;
        std::vector<std::thread> threads;
        for (size_t t = 0; t < kThreads; ++t)
            threads.emplace_back([&, t] {
                Scene scene(world.get(), s, tell);
                for (size_t i = kCameras * t / kThreads; i < kCameras * (t + 1u) / kThreads; ++i)
                    scene.Look(kHillCameras[i], &part[t]);
            });
        for (std::thread& t : threads)
            t.join();
        for (const Count& c : part)
            sum.Add(c);
        std::printf("%s: %zu cameras, %.0f blocks in view, up to %zu tiles, %zu KiB for the pieces of a picture\n", s.name, kCameras,
                    static_cast<double>(sum.blocks) / kCameras, sum.tiles, sum.bytes / 1024u);
        for (const int side : kSides)
        {
            std::printf("  %d a side: %.1f blocks left out, %.1f us; pixels of them in front %llu, over nothing %llu, through gaps %llu\n", side,
                        static_cast<double>(sum.left[side]) / kCameras, sum.ns[side] * 1e-3 / kCameras,
                        static_cast<unsigned long long>(sum.wrong[side]), static_cast<unsigned long long>(sum.bare[side]),
                        static_cast<unsigned long long>(sum.gaps[side]));
            std::printf("    pixels of gaps a picture %.1f, with hanging edges %.2f\n", static_cast<double>(sum.open[side]) / kCameras, static_cast<double>(sum.still[side]) / kCameras);
            failed += sum.wrong[side] != 0u || sum.still[side] != 0u || sum.open[side] == 0u;
        }
        std::printf("  hanging edges: %.0f triangles a picture; largest tile %zu vertices\n", static_cast<double>(sum.hung) / kCameras, sum.largest);
        failed += sum.largest > kReserve;
        Count broken; // does the picture notice blocks left out by mistake?
        Scene scene(world.get(), s, false);
        for (size_t i = 0; i < kCameras; i += 31u)
            scene.Look(kHillCameras[i], &broken, 3.0f);
        for (const int side : kSides)
        {
            std::printf("  highest points 3 m too low, %d a side: %llu pixels in front\n", side, static_cast<unsigned long long>(broken.wrong[side]));
            failed += broken.wrong[side] == 0u;
        }
        failed += sum.left[kBlockPieces] <= sum.left[1];
    }
    std::printf("hill_pieces_test: %s\n", failed ? "FAIL" : "ok");
    return failed ? 1 : 0;
}
