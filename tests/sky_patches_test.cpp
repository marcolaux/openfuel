// tests/sky_patches_test.cpp: the sky dome in patches (sky_patches.h) is the whole dome, and nothing in view is left out.
#include "fuelgx/sky_patches.h"

#include <stdio.h>

#include <algorithm>
#include <array>
#include <vector>

#include "fuelgx/world_axes.h"
#include "fuelgx/world_lod.h"

using namespace fuelgx;

static int g_checks = 0, g_fails = 0;
#define CHECK(c) (++g_checks, (c) ? (void)0 : (void)(++g_fails, printf("FAIL line %d: %s\n", __LINE__, #c)))

static std::vector<std::array<uint16_t, 3>> Triangles(const std::vector<uint16_t>& list)
{
    std::vector<std::array<uint16_t, 3>> t(list.size() / 3u);
    for (size_t i = 0u; i < list.size(); ++i)
        t[i / 3u][i % 3u] = list[i];
    std::sort(t.begin(), t.end());
    return t;
}

// Vertices worked on when the last `size` are kept.
static uint32_t Worked(const uint16_t* idx, uint32_t count, uint32_t size)
{
    std::vector<uint16_t> kept(size, 0xFFFFu);
    uint32_t n = 0u;
    for (uint32_t i = 0u; i < count; ++i)
        if (std::find(kept.begin(), kept.end(), idx[i]) == kept.end())
            kept[n++ % size] = idx[i];
    return n;
}

int main()
{
    std::vector<uint16_t> whole(kSkyDomeIndices), parts(kSkyDomeIndices);
    for (uint32_t ring = 0u; ring < kSkyRings; ++ring)
        for (uint32_t s = 0u; s < kSkySlices; ++s)
            PutSkyQuad(&whole[(ring * kSkySlices + s) * 6u], ring, s);
    FillSkyPatchIndices(parts.data());
    CHECK(Triangles(whole) == Triangles(parts)); // corner for corner

    std::vector<Vec3f> v((kSkySlices + 1u) * (kSkyRings + 1u));
    for (uint32_t i = 0u; i < v.size(); ++i)
    {
        const float e = SkyRingElevation(i / (kSkySlices + 1u));
        const float a = 6.28318530718f * static_cast<float>(i % (kSkySlices + 1u)) / static_cast<float>(kSkySlices);
        v[i] = {cosf(e) * cosf(a), sinf(e), cosf(e) * sinf(a)};
    }

    uint32_t missing = 0u, mostRuns = 0u, views = 0u, race = 0u, raceViews = 0u, raceRuns = 0u, raceWorked = 0u;
    for (float fov : {35.0f, 55.0f, 90.0f})
        for (int pitch = -90; pitch <= 90; pitch += 5)
            for (int yaw = 0; yaw < 360; yaw += 7)
                for (int roll : {0, 25})
                {
                    const float p = static_cast<float>(pitch) * 0.0174533f, y = static_cast<float>(yaw) * 0.0174533f;
                    const float o = static_cast<float>(roll) * 0.0174533f;
                    const Vec3f f = {cosf(p) * cosf(y), sinf(p), cosf(p) * sinf(y)}, side = {-sinf(y), 0.0f, cosf(y)};
                    const Vec3f top = {-sinf(p) * cosf(y), cosf(p), -sinf(p) * sinf(y)};
                    const auto mix = [](const Vec3f& a, float s, const Vec3f& b, float t) {
                        return Vec3f{a.x * s + b.x * t, a.y * s + b.y * t, a.z * s + b.z * t};
                    };
                    const axes::CameraBasis basis = {mix(side, cosf(o), top, sinf(o)), mix(top, cosf(o), side, -sinf(o)), f};
                    const Mat4 camera = axes::CameraToWorld(basis, {300.0f, 40.0f, -900.0f});
                    const float tanY = tanf(0.5f * fov * 0.0174533f);
                    const Mat4 projection = axes::PerspectiveProjection(tanY * 960.0f / 544.0f, tanY, 1.0f, 50000.0f);
                    const WorldCullView view = MakeWorldCullView(camera, projection, 544.0f);
                    SkyRun runs[kMaxSkyRuns];
                    const uint32_t count = SkyRunsInView(view.planes, runs);
                    std::vector<uint8_t> drawn(kSkyDomeIndices / 3u, 0u);
                    uint32_t triangles = 0u;
                    for (uint32_t i = 0u; i < count; ++i)
                    {
                        triangles += runs[i].triangles;
                        for (uint32_t t = 0u; t < runs[i].triangles; ++t)
                            ++drawn[runs[i].startIndex / 3u + t];
                    }
                    ++views;
                    mostRuns = std::max(mostRuns, count);
                    for (uint32_t t = 0u; t < drawn.size(); ++t)
                    {
                        bool out = false; // all three corners outside the same plane
                        for (const Vec4f& q : view.planes)
                        {
                            bool all = true;
                            for (uint32_t c = 0u; c < 3u; ++c)
                            {
                                const Vec3f& d = v[parts[t * 3u + c]];
                                all = all && q.x * d.x + q.y * d.y + q.z * d.z < 0.0f;
                            }
                            out = out || all;
                        }
                        missing += drawn[t] > 1u || (!out && drawn[t] == 0u);
                    }
                    if (fov == 55.0f && (pitch == -10 || pitch == -5) && roll == 0)
                    {
                        ++raceViews;
                        race += triangles;
                        raceRuns += count;
                        for (uint32_t i = 0u; i < count; ++i)
                            raceWorked += Worked(&parts[runs[i].startIndex], runs[i].triangles * 3u, 16u);
                    }
                }
    CHECK(missing == 0u);
    CHECK(mostRuns <= kMaxSkyRuns);
    CHECK(race / raceViews < kSkyDomeIndices / 3u / 4u); // less than a quarter from a car
    for (uint32_t size : {12u, 16u, 24u, 32u})
        printf("cache of %u: whole dome %u vertices, in patches %u\n", size, Worked(whole.data(), kSkyDomeIndices, size),
               Worked(parts.data(), kSkyDomeIndices, size));
    printf("from a car: %u triangles, %u vertices (cache of 16), %.2f draws; most draws %u in %u views\n", race / raceViews,
           raceWorked / raceViews, static_cast<double>(raceRuns) / raceViews, mostRuns, views);
    printf("sky_patches_test: %d checks, %d failures\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}
