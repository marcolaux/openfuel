// Host test of include/fuelgx/world_search.h: what the draw rules of world_lod.h let through is always chosen, most of the rest is not.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "fuelgx/world_search.h"

using namespace fuelgx;

static int g_checks = 0;
static int g_fails = 0;
#define CHECK(cond)                                                \
    do                                                             \
    {                                                              \
        ++g_checks;                                                \
        if (!(cond))                                               \
        {                                                          \
            ++g_fails;                                             \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        }                                                          \
    } while (0)

static float Random(float lo, float hi) { return lo + (hi - lo) * static_cast<float>(rand()) / static_cast<float>(RAND_MAX); }

static WorldCullView RandomView(bool slice)
{
    WorldCullView v;
    v.eye = {Random(-500.0f, 500.0f), Random(0.0f, 80.0f), Random(-500.0f, 500.0f)};
    for (Vec4f& p : v.planes)
    {
        const float a = Random(0.0f, 6.2832f), up = Random(-0.3f, 0.3f), flat = sqrtf(1.0f - up * up);
        p = {cosf(a) * flat, up, sinf(a) * flat, 0.0f};
        p.w = -(p.x * v.eye.x + p.y * v.eye.y + p.z * v.eye.z) + (slice ? Random(5.0f, 60.0f) : 0.0f);
    }
    v.minRadius = slice ? 1.0f : 0.0f;
    v.fadeScale = (rand() & 1) ? 1.0f : 0.5f;
    if (slice)
    {
        v.receiverCount = 1u;
        v.receivers[0] = {1.0f, 0.0f, 0.0f, -v.eye.x};
        v.shadowWay = {-0.6f, -0.8f, 0.0f};
        v.receiverMargin = 2.0f;
    }
    return v;
}

int main()
{
    std::vector<uint32_t> chosen;
    uint32_t needed = 0u, looked = 0u, all = 0u, missedByTooFew = 0u;
    for (int round = 0; round < 400; ++round)
    {
        const WorldCullView view = RandomView((round & 1) != 0);
        std::vector<SearchSphere> spheres;
        std::vector<SearchPoint> points;
        std::vector<float> fades; // fade distance, far cut, scale of each point
        for (uint32_t i = 0u; i < 300u; ++i)
        {
            const Vec3f at = {Random(-600.0f, 600.0f), Random(0.0f, 60.0f), Random(-600.0f, 600.0f)};
            spheres.push_back({at, Random(0.2f, 12.0f), i});
            const float fade = (i % 7u == 0u) ? 0.0f : Random(1.0f, 60.0f), cut = (i % 5u == 0u) ? Random(1.0f, 40.0f) : 0.0f;
            const float scale = Random(0.5f, 2.0f);
            DpcDrawRange range;
            range.farCut = cut;
            points.push_back(MakeSearchPoint(at, fade, range, scale, i % 3u == 0u, i));
            fades.insert(fades.end(), {fade, cut, scale});
        }
        for (const bool tooFew : {false, true})
        {
            SearchLeftOut left;
            SearchSpheres(spheres, view, nullptr, tooFew ? -3.0f : kSearchMargin, &chosen, &left);
            CHECK(chosen.size() + left.small + left.outOfView == spheres.size());
            SearchCheck check(chosen);
            for (uint32_t i = 0u; i < spheres.size(); ++i)
            {
                const bool drawn = !(view.minRadius > 0.0f && spheres[i].radius < view.minRadius) &&
                                   SphereInView(view, spheres[i].center, spheres[i].radius);
                const bool found = check.Chosen(i);
                if (tooFew)
                    missedByTooFew += drawn && !found ? 1u : 0u;
                else
                    CHECK(found || !drawn);
            }
            left = SearchLeftOut();
            SetSearchEnds(&points, view.fadeScale, true, tooFew ? -10.0f : kSearchMargin);
            SearchPoints(points, view.eye, nullptr, &chosen, &left);
            CHECK(chosen.size() + left.faded == points.size());
            SearchCheck pointCheck(chosen);
            for (uint32_t i = 0u; i < points.size(); ++i)
            {
                DpcDrawRange range;
                range.farCut = fades[3u * i + 1u];
                const float scale = fades[3u * i + 2u];
                const float fadeScale = points[i].solid ? SolidFadeScale(fades[3u * i], scale, view.fadeScale) : view.fadeScale;
                const bool drawn = ObjectFade(fades[3u * i], range, scale * fadeScale, Distance(points[i].pivot, view.eye)) >= kMinVisibleFade;
                const bool found = pointCheck.Chosen(i);
                if (tooFew)
                    missedByTooFew += drawn && !found ? 1u : 0u;
                else
                {
                    CHECK(found || !drawn);
                    needed += drawn ? 1u : 0u;
                    looked += found ? 1u : 0u;
                    ++all;
                }
            }
        }
    }
    CHECK(looked < needed + needed / 50u + 10u); // hardly any for nothing
    CHECK(needed > 0u && needed < all / 2u);
    CHECK(missedByTooFew > 0u); // the check can fail

    // What may have been moved is chosen wherever it stood.
    WorldCullView away;
    for (Vec4f& p : away.planes)
        p = {1.0f, 0.0f, 0.0f, -1000.0f};
    uint32_t filter[16] = {};
    filter[(37u >> 5) & 15u] |= 1u << (37u & 31u);
    SearchLeftOut left;
    SearchSpheres({{{0.0f, 0.0f, 0.0f}, 1.0f, 36u}, {{0.0f, 0.0f, 0.0f}, 1.0f, 37u}}, away, filter, kSearchMargin, &chosen, &left);
    CHECK(chosen.size() == 1u && chosen[0] == 1u && left.outOfView == 1u);
    const Vec3f far = {5000.0f, 0.0f, 0.0f};
    std::vector<SearchPoint> two = {MakeSearchPoint(far, 1.0f, DpcDrawRange(), 1.0f, false, 36u), MakeSearchPoint(far, 1.0f, DpcDrawRange(), 1.0f, false, 37u)};
    SetSearchEnds(&two, 1.0f, true, kSearchMargin);
    SearchPoints(two, away.eye, filter, &chosen, &left);
    CHECK(chosen.size() == 1u && chosen[0] == 1u && left.faded == 1u);

    printf("world_search_test: %d checks, %d failures\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}
