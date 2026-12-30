// Host test of what the wind carries (wind_tank.h).
#include "fuelgx/wind_tank.h"

#include <cmath>
#include <cstdio>
#include <vector>

#include "fuelgx/vehicle_effects.h"

using namespace fuelgx;

namespace
{

int g_checks = 0, g_failures = 0;
#define CHECK(c) (++g_checks, (c) ? (void)0 : (void)(++g_failures, std::printf("FAIL line %d: %s\n", __LINE__, #c)))

bool Near(double a, double b, double by = 1e-3) { return std::fabs(a - b) < by; }

float FromHalf(uint16_t h)
{
    const int e = (h >> 10) & 31;
    const float m = e == 0 ? 0.0f : std::ldexp(1.0f + static_cast<float>(h & 1023) / 1024.0f, e - 15);
    return (h & 0x8000) != 0 ? -m : m;
}

float Alpha(const SpecialEffectsVertex& v) { return FromHalf(v.rgba[3]); }

float Level(float, float, void* user) { return *static_cast<const float*>(user); }

// Level up to 20 m ahead of an eye at z -40, then steep up
float Wall(float, float z, void*) { return z < -20.0f ? 2.0f : 2.0f + (z + 20.0f) * 8.0f; }

// Of pieces that stand upright across z: 0 1 / 2 3, each with two upright edges
double Area(const std::vector<SpecialEffectsVertex>& v, uint32_t quads)
{
    double sum = 0.0;
    for (uint32_t q = 0u; q < quads; ++q)
    {
        const auto at = [&](uint32_t c, int axis) { return static_cast<double>(v[q * 4u + c].positionRotation[axis]); };
        sum += 0.5 * std::fabs(at(2, 0) - at(0, 0)) * (at(1, 1) - at(0, 1) + at(3, 1) - at(2, 1));
    }
    return sum;
}

} // namespace

int main()
{
    // Leaves up to 30 % of a full wind of 27 m/s, both up to 60 %, then debris alone from nothing again
    CHECK(WindSharesAt(0.0f).leaves == 0.0f && WindSharesAt(0.0f).debris == 0.0f);
    CHECK(Near(WindSharesAt(4.05f).leaves, 0.5f) && WindSharesAt(4.05f).debris == 0.0f);
    CHECK(Near(WindSharesAt(13.5f).debris, 0.2857f) && Near(WindSharesAt(13.5f).leaves, 0.7143f));
    CHECK(WindSharesAt(16.3f).leaves == 0.0f && WindSharesAt(16.3f).debris < 0.02f);
    CHECK(Near(WindSharesAt(27.0f).debris, 1.0f) && Near(WindSharesAt(99.0f).debris, 1.0f));

    CHECK(WindLeafCount(1.0f, 2.0f, 256u) == 256u && WindLeafCount(0.5f, 35.0f, 256u) == 128u);
    CHECK(WindLeafCount(1.0f, 52.5f, 256u) == 128u && WindLeafCount(1.0f, 80.0f, 256u) == 0u);

    // The way goes along the wind, whatever its strength, at a pace that follows the vehicle within limits
    WindTank tank;
    StepWindTank(&tank, {0.0f, 0.0f, 0.0f}, 30.0f, 1.0f);
    CHECK(tank.leaves.x == 0.0f && tank.debris.x == 0.0f);
    StepWindTank(&tank, {0.0f, 0.0f, 20.0f}, 0.0f, 1.0f);
    CHECK(Near(tank.leaves.z, 0.09f) && Near(tank.debris.z, 3.0f) && tank.leaves.x == 0.0f);
    StepWindTank(&tank, {5.0f, 0.0f, 0.0f}, 50.0f, 1.0f);
    CHECK(Near(tank.leaves.x, 0.6f) && Near(tank.debris.x, 6.0f));

    std::vector<SpecialEffectsVertex> v(kWindDebris * 4u);
    FillWindPieces(v.data(), kWindDebris, 7u);
    bool inside = true;
    unsigned pictures = 0u;
    for (size_t i = 0; i < v.size(); ++i)
    {
        for (float p : v[i].positionRotation)
            inside = inside && p >= -1.0f && p <= 1.0f;
        const float u = FromHalf(v[i & ~size_t(3)].uvscale[0]);
        inside = inside && u >= 0.0f && u <= 0.75f && Near(FromHalf(v[i].uvscale[0]), u + ((i & 2) != 0 ? 0.25f : 0.0f));
        pictures |= 1u << static_cast<int>(u * 4.0f);
    }
    CHECK(inside && pictures == 15u);

    // No dust below 10 m/s; in a full wind 8 to 12 puffs each time, and none of them older than 2 s
    const Vec3f eye = {100.0f, 5.0f, -40.0f}, ahead = {0.0f, 0.0f, 1.0f}, wind = {27.0f, 0.0f, 0.0f};
    const float dt = 1.0f / 30.0f;
    WindDust dust;
    for (int i = 0; i < 300; ++i)
        StepWindDust(&dust, {9.0f, 0.0f, 0.0f}, eye, ahead, 1u, dt);
    CHECK(dust.count == 0u);
    StepWindDust(&dust, wind, eye, ahead, 1u, dt);
    CHECK(dust.count >= 7u && dust.count <= 12u);
    for (uint32_t i = 0u; i < dust.count; ++i)
    {
        // It passes the plane 10 m ahead of the camera after a second, up to 30 m to the side
        const WindDust::Puff& p = dust.puffs[i];
        CHECK(Near(p.at.x + p.velocity.x, eye.x, 0.01f) && std::fabs(p.at.z - (eye.z + 10.0f)) <= 30.01f && p.size >= 7.2f && p.size <= 12.0f);
    }
    uint32_t most = 0u;
    double puffs = 0.0, fewer = 0.0;
    WindDust third;
    for (int i = 0; i < 3000; ++i)
    {
        StepWindDust(&dust, wind, eye, ahead, 1u, dt);
        StepWindDust(&third, wind, eye, ahead, 3u, dt);
        most = dust.count > most ? dust.count : most;
        puffs += dust.count;
        fewer += third.count;
        for (uint32_t k = 0u; k < dust.count; ++k)
            CHECK(dust.puffs[k].age <= 2.0f);
    }
    CHECK(most <= kMaxWindDust && most > 12u && fewer < 0.45 * puffs && fewer > 0.28 * puffs);

    // Nothing behind it but sky: the whole puff without its corners, as thick as it is. One in place of three hides as much as the
    // three, and what is behind the camera is left out.
    WindDust one;
    one.count = 2u;
    one.puffs[0].at = {100.0f, 5.0f, -30.0f};
    one.puffs[0].age = 1.0f;
    one.puffs[0].size = 10.0f;
    one.puffs[0].alpha = 0.2f;
    one.puffs[1] = one.puffs[0];
    one.puffs[1].at.z = -50.0f;
    v.resize(kMaxWindDustQuads * 4u);
    float level = -1e6f;
    uint32_t n = FillWindDust(one, eye, ahead, 1u, &Level, &level, v.data(), kMaxWindDustQuads);
    CHECK(n != 0u && n <= kWindDustColumns * kWindDustRows && Near(Area(v, n), 350.0, 20.0) && Area(v, n) <= 350.5);
    for (uint32_t i = 0u; i < n * 4u; ++i)
        CHECK(Near(Alpha(v[i]), 0.2f) && v[i].uvscale[2] == 0u && v[i].uvscale[3] == 0u && FromHalf(v[i].uvscale[0]) >= 0.5f &&
              FromHalf(v[i].uvscale[0]) <= 0.75f && FromHalf(v[i].uvscale[1]) >= 0.75f && FromHalf(v[i].uvscale[1]) <= 1.0f);
    CHECK(FillWindDust(one, eye, ahead, 3u, &Level, &level, v.data(), kMaxWindDustQuads) == n && Near(Alpha(v[0]), 0.488f));
    CHECK(FillWindDust(one, eye, ahead, 1u, &Level, &level, v.data(), 1u) == 1u);

    // Level ground 3 m below the eye. No piece reaches below it, none ends there in a line: the dust is gone where it meets the ground, for
    // every roll and pitch, and between the corners it is as thick as the way behind it to the ground over 50 m
    level = 2.0f;
    const float pitches[4] = {0.0f, -0.05f, -0.3f, 0.2f};
    for (const float pitch : pitches)
        for (int r = 0; r < 12; ++r)
        {
            const Vec3f view = {0.0f, std::sin(pitch), std::cos(pitch)};
            one.count = 1u;
            one.puffs[0].roll = 0.55f * static_cast<float>(r);
            one.puffs[0].at = {eye.x + 3.0f, eye.y + 10.0f * view.y, eye.z + 10.0f * view.z};
            n = FillWindDust(one, eye, view, 1u, &Level, &level, v.data(), kMaxWindDustQuads);
            CHECK(n != 0u);
            float worst = 0.0f, lowest = 1e9f, thickest = 0.0f, atGround = 0.0f;
            for (uint32_t q = 0u; q < n; ++q)
                for (int k = 0; k <= 8; ++k)
                {
                    const SpecialEffectsVertex *const a = &v[q * 4u], *const b = a + 1u;
                    const float t = static_cast<float>(k) / 8.0f;
                    const auto mix = [&](int c) { return a->positionRotation[c] + t * (b->positionRotation[c] - a->positionRotation[c]); };
                    const float y = mix(1), alpha = Alpha(*a) + t * (Alpha(*b) - Alpha(*a));
                    const float down = eye.y - y, along = (mix(2) - eye.z) * view.z + (y - eye.y) * view.y;
                    const float behind = down > 1e-3f ? along * (eye.y - level) / down - along : 1e9f;
                    const float want = 0.2f * std::fmin(std::fmax(behind / kWindDustSoft, 0.0f), 1.0f);
                    worst = std::fmax(worst, std::fabs(alpha - want));
                    if (alpha > 0.0f)
                        lowest = std::fmin(lowest, y);
                    thickest = std::fmax(thickest, alpha);
                    if (y < level + 0.02f)
                        atGround = std::fmax(atGround, alpha);
                }
            CHECK(lowest > level - 0.01f && lowest < level + 1.0f && atGround < 0.002f && Near(thickest, 0.2f) && worst < 0.04f);
        }

    // A slope 10 m behind the puff leaves a fifth of it, not a line
    one.puffs[0].at = {eye.x, eye.y, eye.z + 10.0f};
    n = FillWindDust(one, eye, ahead, 1u, &Wall, nullptr, v.data(), kMaxWindDustQuads);
    float left = 0.0f;
    for (uint32_t i = 0u; i < n * 4u; ++i)
        if (v[i].positionRotation[1] < eye.y + 5.0f)
            left = std::fmax(left, Alpha(v[i]));
    CHECK(n != 0u && left > 0.01f && left < 0.2f * 18.5f / kWindDustSoft);

    // The dust stops with the wind
    for (int i = 0; i < 70; ++i)
        StepWindDust(&dust, {0.0f, 0.0f, 0.0f}, eye, ahead, 1u, dt);
    CHECK(dust.count == 0u);

    float c[kWindConstantVectors][4];
    WindDebrisConstants(tank, eye, ahead, c);
    CHECK(c[0][2] == eye.z + 70.0f && c[1][3] == 70.0f && c[2][0] == 0.5f && c[2][3] == 2.0f);
    WindLeafConstants(tank, eye, ahead, c);
    CHECK(c[2][0] == 0.3f && c[2][1] == 3.0f && c[2][2] == 5.0f);

    std::printf("wind_tank_test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
