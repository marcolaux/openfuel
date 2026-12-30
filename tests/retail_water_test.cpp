// Host test of retail_water.cpp: the tile mesh over a round lake.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "fuelgx/retail_water.h"

using namespace fuelgx;

static int g_checks = 0, g_failures = 0;
#define CHECK(c)                                                   \
    do                                                             \
    {                                                              \
        ++g_checks;                                                \
        if (!(c))                                                  \
        {                                                          \
            ++g_failures;                                          \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);    \
        }                                                          \
    } while (0)

// A lake of 30 m radius around (48, 48) at 753 m.
static int Lake(void*, float x, float z, float* outWaterY, uint8_t outColor[4])
{
    if ((x - 48.0f) * (x - 48.0f) + (z - 48.0f) * (z - 48.0f) >= 30.0f * 30.0f)
        return 0;
    *outWaterY = 753.0f;
    const uint8_t color[4] = {13u, 18u, 22u, 40u};
    memcpy(outColor, color, 4u);
    return x < 48.0f ? kRetailRiver : 1; // the western half flows
}

// One pothole point at (8, 8) in ground that rises with x; points beyond x = 40 are far from any road.
static int Pothole(void*, float x, float z, bool force, float* outY, uint8_t outColor[4])
{
    if (x > 40.0f && !force)
        return -1;
    const float ground[3] = {0.2f, 0.4f, 0.6f};
    return RetailPuddleVertex(700.0f + 0.01f * x, x == 8.0f && z == 8.0f ? 0.5f : 0.0f, ground, outY, outColor) ? 1 : 0;
}

static void TestTile()
{
    std::vector<RetailWaterVertex> v;
    std::vector<uint16_t> idx;
    const uint32_t cells = BuildRetailWaterTile(&Lake, nullptr, 0.0f, 0.0f, 4.0f, &v, &idx);
    CHECK(cells > 150u && cells < 24u * 24u); // about pi 30^2 / 16 cells and the shore ring
    CHECK(idx.size() == cells * 6u);
    bool wet = false, dry = false;
    for (const RetailWaterVertex& p : v)
    {
        CHECK(p.y == 753.0f && p.u == p.x && p.v == p.z);
        wet = wet || (p.a == 40u && p.r == 13u && p.g == 18u && p.b == 22u);
        dry = dry || p.a == 0u;
    }
    CHECK(wet && dry);
    for (size_t i = 0; i + 2 < idx.size(); i += 3)
    {
        const RetailWaterVertex &a = v[idx[i]], &b = v[idx[i + 1]], &c = v[idx[i + 2]];
        CHECK((b.z - a.z) * (c.x - a.x) - (b.x - a.x) * (c.z - a.z) > 0.0f); // faces up
    }
    CHECK(BuildRetailWaterTile(&Lake, nullptr, 960.0f, 960.0f, 4.0f, &v, &idx) == 0u && v.empty() && idx.empty());

    // Coarser waterlod tile tessellations (12x12 and 8x8) cover the same 96 m tile with fewer triangles and valid winding.
    const RetailWaterLodParams p0 = WaterLodParams(0), p1 = WaterLodParams(1), p2 = WaterLodParams(2);
    CHECK(p0.minLevel == 0u && p0.tileCells == 24u && p0.coarseSplit == 0.0f);
    CHECK(p1.minLevel == 1u && p1.tileCells == 12u && p1.coarseSplit > 0.0f);
    CHECK(p2.minLevel == 0u && p2.tileCells == 12u && p2.coarseSplit > 0.0f && p2.coarseSplit < p1.coarseSplit);
    const uint32_t c12 = BuildRetailWaterTile(&Lake, nullptr, 0.0f, 0.0f, 96.0f / 12.0f, &v, &idx, 12u);
    CHECK(c12 > 30u && c12 < cells / 2u && idx.size() == c12 * 6u);
    for (size_t i = 0; i + 2 < idx.size(); i += 3)
    {
        const RetailWaterVertex &a = v[idx[i]], &b = v[idx[i + 1]], &c = v[idx[i + 2]];
        CHECK((b.z - a.z) * (c.x - a.x) - (b.x - a.x) * (c.z - a.z) > 0.0f);
    }
    const uint32_t c8 = BuildRetailWaterTile(&Lake, nullptr, 0.0f, 0.0f, 96.0f / 8.0f, &v, &idx, 8u);
    CHECK(c8 > 10u && c8 < c12 && idx.size() == c8 * 6u);
    for (size_t i = 0; i + 2 < idx.size(); i += 3)
    {
        const RetailWaterVertex &a = v[idx[i]], &b = v[idx[i + 1]], &c = v[idx[i + 2]];
        CHECK((b.z - a.z) * (c.x - a.x) - (b.x - a.x) * (c.z - a.z) > 0.0f);
    }
}

// Vertices of the traced camp lake: the deep floor, the dark bed and the colour the old port drew.
static void TestPuddle()
{
    float y = 0.0f;
    uint8_t c[4];
    const float ground[3] = {0.2f, 0.4f, 0.6f};
    CHECK(RetailPuddleVertex(100.0f, 0.15f, ground, &y, c)); // 9/64 - 0.05 above the ground, as traced
    CHECK(fabsf(y - 100.090625f) < 1e-4f && c[0] == 51u && c[1] == 102u && c[2] == 153u && c[3] == 10u);
    CHECK(!RetailPuddleVertex(100.0f, 0.0f, ground, &y, c));
    CHECK(fabsf(y - 99.95f) < 1e-4f && c[0] == 25u && c[1] == 51u && c[2] == 76u && c[3] == 0u);

    std::vector<RetailWaterVertex> v;
    std::vector<uint16_t> idx;
    CHECK(BuildRetailPuddleTile(&Pothole, nullptr, 0.0f, 0.0f, 1.0f, &v, &idx) == 6u); // the triangles of one point
    CHECK(v.size() == 7u && idx.size() == 18u);
    for (size_t i = 0; i + 2 < idx.size(); i += 3)
    {
        const RetailWaterVertex &a = v[idx[i]], &b = v[idx[i + 1]], &d = v[idx[i + 2]];
        CHECK((b.z - a.z) * (d.x - a.x) - (b.x - a.x) * (d.z - a.z) > 0.0f);
    }
    CHECK(BuildRetailPuddleTile(&Pothole, nullptr, 24.0f, 0.0f, 1.0f, &v, &idx) == 0u && v.empty());
}

static void TestRiver()
{
    std::vector<RetailWaterVertex> v;
    std::vector<uint16_t> lake, river, all;
    const uint32_t cells = BuildRetailWaterTile(&Lake, nullptr, 0.0f, 0.0f, 4.0f, &v, &all);
    CHECK(BuildRetailWaterTile(&Lake, nullptr, 0.0f, 0.0f, 4.0f, &v, &lake, kRetailWaterTileCells, &river) == cells);
    CHECK(!lake.empty() && !river.empty() && lake.size() + river.size() == all.size());
    for (size_t i = 0; i + 2 < lake.size(); i += 3)
        CHECK(v[lake[i]].x >= 48.0f || v[lake[i]].a == 0u);
}

static void TestColour()
{
    const float water[3] = {30.0f / 255.0f, 48.0f / 255.0f, 62.0f / 255.0f};
    const float sand[3] = {71.0f / 255.0f, 72.0f / 255.0f, 70.0f / 255.0f};
    const float bed[3] = {23.0f / 255.0f, 25.0f / 255.0f, 26.0f / 255.0f};
    uint8_t c[4];
    RetailWaterColour(water, sand, c);
    CHECK(c[0] == 25u && c[1] == 30u && c[2] == 33u && c[3] == 40u);
    RetailWaterColour(water, bed, c);
    CHECK(c[0] == 13u && c[1] == 18u && c[2] == 22u && c[3] == 40u);
}

static void TestGlint()
{
    const float cone = 30.0f * 0.01745329f;
    const Vec3f eye = {0.0f, 3.0f, 0.0f};
    const Vec3f ahead = {0.0f, 0.0f, 40.0f}, behind = {0.0f, 0.0f, -40.0f}, under = {0.0f, 0.0f, 0.0f};
    const Vec3f sun = {0.0f, 0.5f, 0.866f}; // 30 degrees up, towards +z
    CHECK(RetailWaterGlintPossible(eye, sun, ahead, 10.0f, 0.5f, cone));
    CHECK(!RetailWaterGlintPossible(eye, sun, behind, 10.0f, 0.5f, cone));
    CHECK(RetailWaterGlintPossible(eye, sun, under, 50.0f, 0.5f, cone)); // a tile around the camera
    CHECK(!RetailWaterGlintPossible(eye, {0.0f, -0.2f, 0.98f}, ahead, 10.0f, 0.5f, cone)); // the sun has set
    CHECK(!RetailWaterGlintPossible(eye, {1.0f, 0.0001f, 0.0f}, ahead, 10.0f, 0.5f, cone)); // and far to the side
}

// Coordinates near the tile show the same place of the normal map as the world position does.
static double Apart(double a, double b)
{
    const double d = fabs(a - b);
    return fabs(d - floor(d + 0.5));
}

static void TestLocalUv()
{
    for (const float size : {96.0f, 192.0f, 1536.0f})
        for (const float x0 : {-51264.0f, -96.0f, 0.0f, 65280.0f})
        {
            std::vector<RetailWaterVertex> v;
            for (int i = 0; i <= 24; ++i)
            {
                RetailWaterVertex p = {};
                p.x = p.u = x0 + size * static_cast<float>(i) / 24.0f;
                p.z = p.v = 30272.0f - size * static_cast<float>(i) / 24.0f;
                v.push_back(p);
            }
            RetailWaterLocalUv(x0 + 0.5f * size, 30272.0f - 0.5f * size, &v);
            for (const RetailWaterVertex& p : v)
            {
                CHECK(fabsf(p.u) <= 0.5f * (size + kRetailWaterUvPeriod) && fabsf(p.v) <= 0.5f * (size + kRetailWaterUvPeriod));
                for (const double scale : {0.2, -0.12})
                    CHECK(Apart(p.u * scale, p.x * scale) < 1e-4 && Apart(p.v * scale, p.z * scale) < 1e-4);
            }
        }
    for (const float speed : {-0.12f, -0.01f, 0.256745f})
        for (const float time : {0.0f, 0.5f, 3.0f, 600.0f, 14400.0f})
        {
            const double local = static_cast<double>(RetailWaterLocalScroll(speed, time)) * time;
            CHECK(fabs(local) < 4.001 && Apart(local, static_cast<double>(speed) * time) < 1e-4);
            CHECK(Apart(0.25 * local, 0.25 * static_cast<double>(speed) * time) < 1e-4); // puddles
        }
}

// Ground that falls from 754 m by 0.1 m a metre
static float Beach(void*, float x, float) { return 754.0f - 0.1f * x; }

static void TestLakeDepths()
{
    CHECK(RetailLakeDepthByte(-3.0f) == 0u && RetailLakeDepthByte(kLakeFoamDeep) == 255u && RetailLakeDepthByte(20.0f) == 255u);
    for (const float d : {-1.9f, -0.3f, 0.0f, 0.4f, 3.0f, 5.4f}) // as the shader reads it: a * 7.6 - 2
        CHECK(fabsf(static_cast<float>(RetailLakeDepthByte(d)) / 255.0f * 7.6f - 2.0f - d) < 0.016f);
    std::vector<RetailWaterVertex> before, v;
    std::vector<uint16_t> lakeBefore, lake, river, riverOnly;
    BuildRetailWaterTile(&Lake, nullptr, 0.0f, 0.0f, 4.0f, &before, &lakeBefore, kRetailWaterTileCells, &river);
    v = before;
    lake = lakeBefore;
    CHECK(RetailLakeDepths(&Beach, nullptr, &v, &lake, river));
    CHECK(lake.size() == lakeBefore.size() && v.size() > before.size());
    for (size_t i = 0; i < lake.size(); ++i)
    {
        const RetailWaterVertex &a = v[lake[i]], &b = before[lakeBefore[i]];
        CHECK(a.x == b.x && a.y == b.y && a.z == b.z && a.r == b.r && a.g == b.g && a.b == b.b && a.u == b.u && a.v == b.v);
        CHECK(a.a == RetailLakeDepthByte(b.y - Beach(nullptr, b.x, b.z)));
    }
    for (const uint16_t i : river) // the river is as it was
        CHECK(i < before.size() && memcmp(&v[i], &before[i], sizeof(v[i])) == 0);
    std::vector<bool> used(v.size(), false);
    for (const std::vector<uint16_t>* list : {&lake, &river})
        for (const uint16_t i : *list)
            used[i] = true;
    for (const bool u : used)
        CHECK(u);
    const RetailGroundHeightFn deep = [](void*, float, float) { return 700.0f; };
    CHECK(!RetailLakeDepths(deep, nullptr, &v, &lake, river));
    CHECK(!RetailLakeDepths(&Beach, nullptr, &v, &riverOnly, river));
}

int main()
{
    TestLakeDepths();
    TestLocalUv();
    TestColour();
    TestTile();
    TestPuddle();
    TestRiver();
    TestGlint();
    printf("retail_water_test: %d checks, %d failed\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
