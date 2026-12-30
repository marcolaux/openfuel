// Host test of the falling snow (snow_tank.h), with vh_snow's way to a flake's place done on the CPU.
#include "fuelgx/snow_tank.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#include "fuelgx/vehicle_effects.h"

using namespace fuelgx;

namespace
{

int g_checks = 0, g_failures = 0;
#define CHECK(c) (++g_checks, (c) ? (void)0 : (void)(++g_failures, std::printf("FAIL line %d: %s\n", __LINE__, #c)))

float Wrap(float p, float centre, float half) // MapTankCoordinate of snow.vhl
{
    p -= centre / half;
    const float s = p > 0.0f ? 1.0f : p < 0.0f ? -1.0f : 0.0f;
    return (std::fmod(p + s, 2.0f) - s) * half + centre;
}

} // namespace

int main()
{
    std::vector<SpecialEffectsVertex> v(kSnowFlakes * 4u), again(v.size());
    FillSnowFlakes(v.data(), kSnowFlakes);
    uint32_t seed = kSnowFlakeSeed; // in pieces the same flakes
    for (uint32_t at = 0u; at < kSnowFlakes; at += 1000u)
        seed = FillSnowFlakes(again.data() + at * 4u, std::min(1000u, kSnowFlakes - at), seed);
    double sum[3] = {};
    bool same = true, inside = true;
    for (size_t i = 0; i < v.size(); ++i)
        for (int k = 0; k < 4; ++k)
        {
            const float p = v[i].positionRotation[k];
            same = same && p == again[i].positionRotation[k] && p == v[i & ~size_t(3)].positionRotation[k];
            inside = inside && p >= -1.0f && p <= 1.0f;
            if (k < 3)
                sum[k] += p;
        }
    CHECK(same && inside);
    for (double s : sum)
        CHECK(std::fabs(s / static_cast<double>(v.size())) < 0.03);
    CHECK(v[0].uvscale[2] == 0xBC00u && v[0].uvscale[3] == 0xBC00u && v[3].uvscale[2] == 0x3C00u && v[3].uvscale[3] == 0x3C00u);

    CHECK(SnowFlakeCount(0.0f, kSnowFlakes) == 0u && SnowFlakeCount(0.5f, kSnowFlakes) == 6000u && SnowFlakeCount(2.0f, 100u) == 100u);

    // Without snow nothing moves; dense snow falls at 1 half box x .6 a second, 10.2 m/s, thin snow at half of it
    SnowTank tank;
    StepSnowTank(&tank, 0.0f, {5.0f, 0.0f, 0.0f}, 1.0f);
    CHECK(tank.fallen.x == 0.0f && tank.fallen.y == 0.0f);
    StepSnowTank(&tank, 1.0f, {2.0f, 0.0f, 0.0f}, 1.0f);
    CHECK(tank.fallen.x == 1.0f && tank.fallen.y == -1.0f && tank.fallen.z == 0.0f);

    // A flake stays where it is while the camera moves, and always lies in the box ahead of it
    float c[kSnowConstantVectors][4];
    float before = 0.0f;
    for (int step = 0; step < 40; ++step)
    {
        const float eyeX = 51000.0f + 0.25f * static_cast<float>(step);
        SnowConstants(tank, {0.0f, 0.0f, 0.0f}, {eyeX, 700.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, c);
        CHECK(c[4][2] == kSnowBoxHalf && c[1][3] == kSnowBoxHalf);
        const float x = Wrap(v[0].positionRotation[0] + 0.6f * c[1][0], c[4][0], c[1][3]);
        CHECK(std::fabs(x - eyeX) <= kSnowBoxHalf + 0.05f);
        const float moved = std::fabs(x - before);
        CHECK(step == 0 || moved < 0.05f || std::fabs(moved - 2.0f * kSnowBoxHalf) < 0.05f);
        before = x;
    }

    std::printf("snow_tank_test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
