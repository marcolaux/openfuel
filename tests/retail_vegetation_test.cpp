// Host tests of src/retail_vegetation.cpp: trunks and vertices without retail data; placement rules on the
// original world when $FUEL_GAME_DIR or ~/Projects/fuel-game is there.
#include "fuelgx/ingame_hud_menu.h"
#include "fuelgx/race_rtc.h"
#include "fuelgx/retail_vegetation.h"
#include "fuelgx/world_streaming.h"
#include "retail_ground.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace
{

using namespace fuelgx;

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

void TestSynthetic()
{
    RetailVegetation veg;
    veg.trees.resize(3);
    veg.trees[1].trunkRadius = 0.5f;
    veg.trees[2].flags = kVegetationNoCollision | 1u;
    veg.bushes.resize(1);
    const Vec3f pos = {10.0f, 20.0f, 30.0f};
    CHECK(veg.TrunkOf(VegetationLayer::Trees, 1u, pos, 4.0f).radius == 1.0f, "radius follows the size");
    CHECK(veg.TrunkOf(VegetationLayer::Trees, 2u, pos, 6.0f).radius == 2.0f, "radius ends at 2 m");
    CHECK(veg.TrunkOf(VegetationLayer::Trees, 3u, pos, 6.0f).radius == 0.0f, "flag 2 is not solid");
    CHECK(veg.TrunkOf(VegetationLayer::Bushes, 1u, pos, 4.0f).layer == VegetationLayer::Bushes, "trunk layer");

    // An upright type without tilt keeps its foot and stands straight.
    VegetationPlant plant;
    plant.type = 1u;
    plant.pos = pos;
    plant.groundNormal = {0.6f, 0.8f, 0.0f};
    veg.trees[0].scaleLo = 0.5f;
    veg.trees[0].scaleHi = 1.0f;
    const VegetationTransform t = veg.TransformOf(VegetationLayer::Trees, plant);
    CHECK(t.scale >= 3.0f && t.scale <= 6.0f, "scale %f", t.scale);
    CHECK(std::fabs(t.up.y - 1.0f) < 1e-3f, "lean 0 grows straight up");
    veg.trees[0].lean = 1.0f;
    const VegetationTransform leaning = veg.TransformOf(VegetationLayer::Trees, plant);
    CHECK(std::fabs(leaning.up.x - 0.6f) < 2e-2f, "lean 1 follows the ground, up.x %f", leaning.up.x);

    VegetationMeshPart part;
    part.vertices.push_back({{0.0f, 1.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, 0.25f, 0.5f, 0.0f, 0.0f});
    uint8_t out[kVegetationVertexStride];
    EmitVegetationPart(part, t, 1.0f, out);
    float p[3];
    memcpy(p, out, sizeof(p));
    CHECK(std::fabs(p[0] - pos.x) < 0.02f && std::fabs(p[1] - (t.base.y + t.scale)) < 0.02f, "vertex at %f %f", p[0], p[1]);
}

std::string GameRoot()
{
    if (const char* env = getenv("FUEL_GAME_DIR"))
        return env;
    const char* home = getenv("HOME");
    return home ? std::string(home) + "/Projects/fuel-game" : std::string();
}

bool GrowsAt(const RetailVegetation& veg, VegetationLayer layer, float x, float z)
{
    const int32_t cx = static_cast<int32_t>(std::floor(x / kVegetationLatticeMeters));
    const int32_t cz = static_cast<int32_t>(std::floor(z / kVegetationLatticeMeters));
    for (int32_t i = 0; i < 9; ++i)
    {
        const VegetationPlant p = veg.PlantAt(layer, cx - 1 + i % 3, cz - 1 + i / 3);
        if (p.type != 0 && std::fabs(p.pos.x - x) < 0.2f && std::fabs(p.pos.z - z) < 0.2f)
            return true;
    }
    return false;
}

// Race CR3-Yell-CT starts at the first camp. The captured game has no plants on its starting grid.
void TestRaceClearings(const RetailVegetation& veg, RetailVegetation* cleared, const std::string& usa1)
{
    std::vector<RaceCourse> courses;
    ExtractMissionCoursesFromDpcFile(usa1.c_str(), &courses);
    CareerCatalog career;
    const char hub[] = "AddMissionParam \"CR3-Yell-CT\" \"26_37_54_26_37_54_26\" 18 18 \"C#100_R#0_W#40\" 0 \"C#100_R#0_W#40\" 0 NONE NONE\n";
    ParseHubInfosFromTscText(hub, sizeof(hub) - 1u, &career);
    std::vector<VegetationClearing> clearings;
    AppendCourseClearings(courses, career, &clearings);
    CHECK(clearings.size() > 2u * courses.size() && !courses.empty(), "%zu clearings of %zu courses", clearings.size(),
          courses.size());
    cleared->SetClearings(clearings);
    CHECK(GrowsAt(veg, VegetationLayer::Trees, -51310.4f, -30364.4f), "tree without the race");
    CHECK(!GrowsAt(*cleared, VegetationLayer::Trees, -51310.4f, -30364.4f), "tree on the starting grid");
    // Within the circle, but across a border of the grid the original looks races up in: the captured game has it.
    CHECK(GrowsAt(*cleared, VegetationLayer::Bushes, -51229.2f, -30369.2f), "bush beyond the grid cell");
}

void TestRetailWorld()
{
    const std::string usa1 = GameRoot() + "/WORLD/USA1.DPC", shared = GameRoot() + "/DATAS/SHARED.DPC";
    FILE* f = fopen(usa1.c_str(), "rb");
    if (!f)
    {
        printf("retail_vegetation_test: no retail data, placement not tested\n");
        return;
    }
    fclose(f);

    SharedArchiveCatalog catalog;
    CHECK(catalog.AddArchive(usa1.c_str()) && catalog.AddArchive(shared.c_str()), "archives");
    WorldTerrainBuildOptions opts;
    opts.hasExplicitFocus = true;
    opts.explicitFocus = {-51235.0f, 0.0f, -30272.0f};
    WorldTerrain terrain;
    CHECK(LoadWorldTerrainFromFile(usa1.c_str(), &terrain, &opts), "terrain");
    RetailVegetation veg, other, cleared;
    const TerrainCatalogBridge bridge = MakeTerrainCatalogBridge(&catalog);
    if (!veg.Load(terrain, bridge) || !other.Load(terrain, bridge) || !cleared.Load(terrain, bridge))
    {
        CHECK(false, "vegetation: %s", veg.problem);
        return;
    }
    CHECK(veg.trees.size() == 94u && veg.bushes.size() == 26u, "%zu trees, %zu bushes", veg.trees.size(), veg.bushes.size());

    retail_ground::GroundField field(terrain.ground->World().get());
    uint32_t count = 0;
    const int32_t x0 = -2612, z0 = -1564, n = 100;
    for (int32_t i = 0; i < n * n; ++i)
    {
        const VegetationPlant p = veg.PlantAt(VegetationLayer::Trees, x0 + i % n, z0 + i / n);
        if (p.type == 0u)
            continue;
        ++count;
        CHECK(!field.ExcludesPlants(p.pos.x, p.pos.z), "tree on a flat place at %f %f", p.pos.x, p.pos.z);
        CHECK(p.pos.y >= 755.0f, "tree in the lake at %f %f %f", p.pos.x, p.pos.y, p.pos.z);
        const float dy = field.Height(std::floor(p.pos.x + 0.5f), std::floor(p.pos.z + 0.5f)) - p.pos.y;
        CHECK(dy == 0.0f, "tree %f m off the ground", dy);
    }
    CHECK(count > 2000u && count < 4000u, "%u trees", count);

    // Grass: two tufts of the captured game (first camp, looking east) with their atlas cell and size.
    struct Tuft { float x, y, z; int16_t corner[4]; };
    const Tuft seen[] = {{-51239.3359f, 753.0585f, -30238.4668f, {4096, 8192, -127, 0}},
                         {-51239.2695f, 753.0585f, -30237.668f, {12288, 8192, -127, 0}}};
    std::vector<uint8_t> grass, parts;
    const uint32_t tufts = veg.EmitGrass(-51248, -30240, 16, &grass);
    CHECK(tufts > 0u && grass.size() == static_cast<size_t>(tufts) * kGrassVertices * kVegetationVertexStride, "%u tufts",
          tufts);
    for (const Tuft& want : seen)
    {
        bool found = false;
        for (size_t at = 0; at < grass.size(); at += kGrassVertices * kVegetationVertexStride)
        {
            float p[3];
            std::memcpy(p, &grass[at], sizeof(p));
            found = found || (std::fabs(p[0] - want.x) < 0.01f && std::fabs(p[1] - want.y) < 0.01f &&
                              std::fabs(p[2] - want.z) < 0.01f && std::memcmp(&grass[at + 12u], want.corner, 8u) == 0);
        }
        CHECK(found, "no tuft at %f %f", want.x, want.z);
    }
    // CR47, about 120 m after the start: hard ground, the grass of the PC game is high there.
    parts.clear();
    const uint32_t hard = veg.EmitGrass(19667, 597, 16, &parts);
    uint32_t high = 0;
    for (size_t at = 0; at < parts.size(); at += kGrassVertices * kVegetationVertexStride)
    {
        int16_t top[4]; // third corner: the tip
        std::memcpy(top, &parts[at + 2u * kVegetationVertexStride + 12u], sizeof(top));
        high += top[3] > 300 ? 1u : 0u;
    }
    printf("grass at CR47: %u of %u tufts higher than 1.17 m\n", high, hard);
    CHECK(hard > 0u && high * 4u > hard, "only %u of %u tufts are high", high, hard);
    parts.clear();
    // Other threads get the same light under the trees, but only near the viewer.
    VegetationCanopy canopy(veg);
    canopy.SetEye({-51390.0f, 0.0f, -30387.0f});
    const float shade = VegetationCanopy::Light(&canopy, -51392.0f, 0.0f, -30387.0f);
    CHECK(shade < 0.9f && shade == veg.CanopyLight(-51392.0f, -30387.0f), "light %f", shade);
    CHECK(VegetationCanopy::Light(&canopy, -51792.0f, 0.0f, -30387.0f) == 1.0f, "no canopy far away");
    // The tiles must not matter.
    uint32_t sum = 0;
    for (int32_t i = 0; i < 4; ++i)
        sum += other.EmitGrass(-51248 + i % 2 * 8, -30240 + i / 2 * 8, 8, &parts);
    CHECK(sum == tufts, "%u tufts in four parts, %u in one", sum, tufts);

    // The answer must not depend on the order of the questions.
    for (int32_t i = n * n - 1; i >= 0; --i)
    {
        const int32_t x = x0 + i % n, z = z0 + i / n;
        const VegetationPlant a = veg.PlantAt(VegetationLayer::Trees, x, z), b = other.PlantAt(VegetationLayer::Trees, x, z);
        CHECK(a.type == b.type && a.pos.x == b.pos.x && a.pos.y == b.pos.y && a.pos.z == b.pos.z, "order matters at %d %d", x, z);
    }
    TestRaceClearings(veg, &cleared, usa1);
}

void TestSwitchHelpers()
{
    // VegThinCount matches the Bresenham accumulator (acc = 50) for every count and density.
    for (int pct = 0; pct <= 100; pct += 13)
    {
        for (uint32_t n = 0; n <= 128; n += 17)
        {
            uint32_t acc = 50u, kept = 0u;
            for (uint32_t i = 0; i < n; ++i)
            {
                acc += static_cast<uint32_t>(pct);
                if (acc >= 100u)
                {
                    acc -= 100u;
                    ++kept;
                }
            }
            CHECK(kept == VegThinCount(n, pct), "thin n=%u pct=%d: %u vs %u", n, pct, kept, VegThinCount(n, pct));
        }
    }
    CHECK(VegThinCount(200u, 100) == 200u && VegThinCount(200u, 0) == 0u, "thin extremes");

    // VegKeepPlantAt: deterministic per 20 m lattice cell, ~50% kept at 50%.
    uint32_t kept50 = 0u;
    for (int z = -20; z < 20; ++z)
        for (int x = -20; x < 20; ++x)
        {
            const float px = static_cast<float>(x) * 20.0f + 5.0f, pz = static_cast<float>(z) * 20.0f + 5.0f;
            CHECK(VegKeepPlantAt(px, pz, 100) && !VegKeepPlantAt(px, pz, 0), "keep extremes");
            const bool k = VegKeepPlantAt(px, pz, 50);
            CHECK(k == VegKeepPlantAt(px + 2.0f, pz + 3.0f, 50), "keep stable inside cell");
            kept50 += k ? 1u : 0u;
        }
    CHECK(kept50 > 700u && kept50 < 900u, "50%% density kept %u / 1600", kept50);

    // VegDensity: `treedense` lifts trees of the main view, never bushes, shadows or a density below `vegdense`.
    CHECK(VegDensity(true, false, 50, 0) == 50 && VegDensity(false, false, 50, 0) == 50, "treedense 0 = as vegdense");
    CHECK(VegDensity(true, false, 50, 100) == 100 && VegDensity(true, false, 50, 75) == 75, "treedense lifts the trees");
    CHECK(VegDensity(false, false, 50, 100) == 50, "bushes keep vegdense");
    CHECK(VegDensity(true, true, 50, 100) == 50 && VegDensity(false, true, 50, 100) == 50, "shadows keep vegdense");
    CHECK(VegDensity(true, false, 100, 50) == 100 && VegDensity(true, false, -5, 400) == 100, "never fewer, clamped");

    // VegScaleFade: identity at 100, proportional at 50.
    float st = 0.0f, inv = 0.0f;
    VegScaleFade(40.0f, 1.0f / 37.0f, 100, &st, &inv);
    CHECK(fabsf(st - 40.0f) < 1e-4f && fabsf(inv - 1.0f / 37.0f) < 1e-5f, "fade 100");
    VegScaleFade(40.0f, 1.0f / 37.0f, 50, &st, &inv);
    CHECK(fabsf(st - 20.0f) < 1e-4f && fabsf(st + 0.5f / inv - 29.25f) < 1e-3f, "fade 50");

    // VegCardTransition: retail at 140, shifted at 60, all cards at 0.
    float fb = 0.0f, ne = 0.0f, fn[2] = {}, ff[2] = {};
    VegCardTransition(140, &fb, &ne, fn, ff);
    CHECK(fb == 132.5f && ne == 147.5f && fn[0] == 132.5f && ff[0] == 147.5f, "card 140");
    VegCardTransition(60, &fb, &ne, fn, ff);
    CHECK(fabsf(fb - 52.5f) < 1e-4f && fabsf(ne - 67.5f) < 1e-4f && fabsf(fn[1] - 1.0f / 30.0f) < 1e-5f, "card 60");
    VegCardTransition(0, &fb, &ne, fn, ff);
    CHECK(fb == 0.0f && ne == 0.0f, "card 0");
}

// The far card of a tree: DXT5 blocks that are solid or empty as a whole, and one with each way of writing alpha
void TestCrown()
{
    std::vector<uint8_t> pixels(64u * 64u, 0u); // alpha 0 / 0
    VegetationMeshPart card;
    for (int k = 0; k < 4; ++k)
    {
        VegetationMeshVertex v = {};
        v.side = k & 1 ? 2.0f : -3.0f;
        v.up = k & 2 ? 8.0f : 0.0f;
        v.u = k & 1 ? 1.0f : 0.5f; // the right half of the picture
        v.v = k & 2 ? 0.0f : 1.0f;
        card.vertices.push_back(v);
    }
    CHECK(!CrownOfCard(card, pixels.data(), pixels.size(), 64, 64).leafy, "an empty card");
    for (int y = 0; y < 16; ++y)
        for (int x = 0; x < 16; ++x)
            if (x < 8 || y < 8)
                pixels[static_cast<size_t>(y * 16 + x) * 16u] = 255u; // first alpha, code 0: solid
    const VegetationCrown half = CrownOfCard(card, pixels.data(), pixels.size(), 64, 64);
    CHECK(half.leafy && half.height == 8.0f && fabsf(half.radius - 2.5f) < 1e-4f, "half of the card is solid: %.3f", static_cast<double>(half.radius));
    std::fill(pixels.begin(), pixels.end(), 0u);
    for (size_t b = 0; b < pixels.size(); b += 16u)
    {
        pixels[b] = 0u, pixels[b + 1u] = 255u;
        for (size_t k = 2u; k < 8u; ++k)
            pixels[b + k] = 0xFFu; // code 7 with the smaller alpha first: 255
    }
    CHECK(fabsf(CrownOfCard(card, pixels.data(), pixels.size(), 64, 64).radius - 5.0f) < 1e-4f, "the six step form");
    for (size_t b = 0; b < pixels.size(); b += 16u)
        pixels[b] = 255u, pixels[b + 1u] = 0u; // code 7 of the eight step form: a seventh of 255
    CHECK(CrownOfCard(card, pixels.data(), pixels.size(), 64, 64).radius == 0.0f, "the eight step form");
    CHECK(!CrownOfCard(card, pixels.data(), 100u, 64, 64).leafy && !CrownOfCard({}, pixels.data(), pixels.size(), 64, 64).leafy, "no pixels, no card");
}

} // namespace

int main()
{
    TestSwitchHelpers();
    TestSynthetic();
    TestCrown();
    TestRetailWorld();
    if (g_failures == 0)
        printf("PASS retail_vegetation_test\n");
    return g_failures != 0;
}
