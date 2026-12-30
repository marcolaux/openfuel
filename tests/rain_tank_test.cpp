// Host test of the falling rain and its splashes (rain_tank.h), with vh_rain's way to a drop's place done on the CPU.
#include "fuelgx/rain_tank.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

#include "fuelgx/vehicle_effects.h"

using namespace fuelgx;

namespace
{

int g_checks = 0, g_failures = 0;
#define CHECK(c) (++g_checks, (c) ? (void)0 : (void)(++g_failures, std::printf("FAIL line %d: %s\n", __LINE__, #c)))

constexpr float kStep = 1.0f / 60.0f;

bool Near(float a, float b, float e = 1e-4f) { return std::fabs(a - b) <= e; }

float Unpack(uint16_t h) // FLOAT16 without the special ones
{
    if ((h & 0x7FFFu) == 0u)
        return 0.0f;
    return (h & 0x8000u ? -1.0f : 1.0f) * std::ldexp(1.0f + static_cast<float>(h & 0x3FFu) / 1024.0f, ((h >> 10) & 31) - 15);
}

float Wrap(float p, float centre, float half) // MapTankCoordinate of rain.vhl
{
    p -= centre / half;
    const float s = p > 0.0f ? 1.0f : p < 0.0f ? -1.0f : 0.0f;
    return (std::fmod(p + s, 2.0f) - s) * half + centre;
}

float Slope(float x, float z, void* user)
{
    ++*static_cast<int*>(user);
    return 100.0f + 0.1f * x - 0.2f * z;
}

void TestDrops()
{
    std::vector<SpecialEffectsVertex> v(kRainDrops * 4u), again(v.size());
    FillRainDrops(v.data(), kRainDrops);
    uint32_t seed = kRainDropSeed; // in pieces the same drops
    for (uint32_t at = 0u; at < kRainDrops; at += 1000u)
        seed = FillRainDrops(again.data() + at * 4u, std::min(1000u, kRainDrops - at), seed);
    bool same = true, inside = true, picture = true;
    double sum[3] = {};
    uint32_t columns = 0u;
    for (size_t i = 0; i < v.size(); ++i)
    {
        for (int k = 0; k < 4; ++k)
            same = same && v[i].positionRotation[k] == again[i].positionRotation[k] &&
                   v[i].positionRotation[k] == v[i & ~size_t(3)].positionRotation[k];
        for (int k = 0; k < 3; ++k)
        {
            inside = inside && std::fabs(v[i].positionRotation[k]) <= 1.0f;
            sum[k] += v[i].positionRotation[k];
        }
        inside = inside && v[i].positionRotation[3] >= 1.0f && v[i].positionRotation[3] < 1000.0f;
        const float u = (Unpack(v[i].uvscale[0]) - 0.8125f) * 128.0f, w = Unpack(v[i].uvscale[1]); // u in columns
        const float left = std::floor(u);
        columns |= 1u << static_cast<uint32_t>(left);
        picture = picture && left >= 0.0f && left <= 3.0f && Near(u - left, i & 2u ? 0.75f : 0.25f) && w == (i & 1u ? 0.875f : 0.90625f);
        picture = picture && Unpack(v[i].uvscale[2]) == (i & 2u ? 1.0f : -1.0f) && Unpack(v[i].uvscale[3]) == (i & 1u ? 1.0f : -1.0f);
    }
    CHECK(same);
    CHECK(inside);
    CHECK(picture);
    CHECK(columns == 15u);
    for (double s : sum)
        CHECK(std::fabs(s / static_cast<double>(v.size())) < 0.03);
    CHECK(kRainDrops * 4u <= 65536u); // 16 bit indices
    CHECK(RainCount(0.0f, kRainDrops) == 0u && RainCount(0.5f, kRainDrops) == 6144u && RainCount(3.0f, 10u) == 10u);

    // Without rain nothing moves
    RainTank tank;
    StepRainTank(&tank, 0.0f, {30.0f, 0.0f, 0.0f}, {5.0f, 0.0f, 0.0f}, kStep);
    CHECK(tank.fallen.y == 0.0f && tank.vehicle.x == 0.0f);
    StepRainTank(&tank, 1.0f, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, kStep);
    CHECK(Near(tank.fallen.y, -0.05f));
    // At 30 m/s they lean towards the vehicle, never more than 5; the way stays within one box
    for (int i = 0; i < 6000; ++i)
        StepRainTank(&tank, 0.5f, {0.0f, 0.0f, 30.0f}, {2.0f, 0.0f, 0.0f}, kStep);
    CHECK(Near(tank.lean.x, 0.6f) && Near(tank.lean.z, -3.0f));
    CHECK(std::fabs(tank.fallen.x) < 2.0f && std::fabs(tank.fallen.y) < 2.0f && std::fabs(tank.fallen.z) < 2.0f);
    for (int i = 0; i < 100; ++i)
        StepRainTank(&tank, 0.5f, {0.0f, 0.0f, 90.0f}, {0.0f, 0.0f, 0.0f}, kStep);
    CHECK(Near(tank.lean.z, -5.0f, 1e-3f));

    // A drop stays where it is while the camera moves, and lies in the box ahead of it
    tank = RainTank();
    float c[kRainConstantVectors][4], before = 0.0f;
    for (int step = 0; step < 60; ++step)
    {
        const float eyeZ = -56000.0f + 0.5f * static_cast<float>(step);
        RainConstants(tank, {0.0f, 700.0f, eyeZ}, {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, c);
        CHECK(Near(c[4][2], eyeZ + 40.0f, 0.01f) && Near(c[4][1], 698.5f) && c[1][3] == kRainBoxHalf);
        const float z = Wrap(v[0].positionRotation[2] + c[5][2], c[4][2], c[1][3]);
        CHECK(std::fabs(z - c[4][2]) <= kRainBoxHalf + 0.05f);
        const float moved = std::fabs(z - before);
        CHECK(step == 0 || moved < 0.05f || Near(moved, 2.0f * kRainBoxHalf, 0.05f));
        before = z;
    }
}

void TestSplashes()
{
    const auto s = std::make_unique<RainSplashes>();
    int asked = 0;
    Vec3f car = {51000.0f, 0.0f, -11000.0f};
    car.y = Slope(car.x, car.z, &asked);
    StepRainSplashes(s.get(), 0.0f, car, &Slope, &asked, kStep);
    CHECK(s->steps == 0u);

    // Any first number of splashes is spread over the pictures
    int early = 0;
    for (uint32_t i = 0u; i < 64u; ++i)
        early += SplashStart(i) < 0.5f * kSplashSeconds ? 1 : 0;
    CHECK(early == 32);

    std::vector<SpecialEffectsVertex> buffers[3];
    uint32_t filled[3] = {};
    for (auto& b : buffers)
        b.resize(kRainSplashes * 4u);
    uint32_t most = 0u;
    for (int step = 0; step < 600; ++step)
    {
        car.z += 0.5f; // 30 m/s
        car.y = Slope(car.x, car.z, &asked);
        asked = 0;
        StepRainSplashes(s.get(), 1.0f, car, &Slope, &asked, kStep);
        CHECK(asked <= 32);
        const int b = step % 3;
        most = std::max(most, FillRainSplashes(*s, filled[b], buffers[b].data(), kRainSplashes));
        filled[b] = s->steps;
    }
    CHECK(most > 0u && most <= 96u); // three steps' worth
    int placed = 0, near = 0, ground = 0, mirrored = 0, copied = 0;
    const std::vector<SpecialEffectsVertex>& last = buffers[599 % 3];
    for (uint32_t i = 0u; i < kRainSplashes; ++i)
    {
        const RainSplashes::Splash& p = s->splashes[i];
        placed += p.changed != 0u;
        near += std::hypot(p.place.x - car.x, p.place.z - car.z) < 20.0f * 1.4143f + 20.0f;
        int unused = 0;
        ground += Near(p.place.y, Slope(p.place.x, p.place.z, &unused) + 0.2f, 0.01f);
        mirrored += p.mirrored;
        const SpecialEffectsVertex* q = &last[i * 4u];
        copied += q[0].positionRotation[0] == p.place.x && q[3].positionRotation[2] == p.place.z && q[1].positionRotation[3] == SplashStart(i) &&
                  Unpack(q[0].uvscale[0]) == (p.mirrored ? 0.0625f : 0.0f) && Unpack(q[2].uvscale[0]) == (p.mirrored ? 0.0f : 0.0625f) &&
                  Unpack(q[0].uvscale[1]) == 1.0f && Unpack(q[1].uvscale[1]) == 0.0f;
    }
    CHECK(placed == 1024);
    CHECK(near == 1024);
    CHECK(ground == 1024);
    CHECK(copied == 1024);
    CHECK(mirrored > 0 && mirrored < 1024);

    float c[kSplashConstantVectors][4];
    SplashConstants(*s, c);
    CHECK(c[4][0] >= 0.0f && c[4][0] < kSplashSeconds && c[4][2] == 16.0f && c[3][2] == 0.0625f);

    // Less rain, and more again
    for (int step = 0; step < 60; ++step)
        StepRainSplashes(s.get(), 0.1f, car, &Slope, &asked, kStep);
    CHECK(s->next < 102u);
    StepRainSplashes(s.get(), 1.0f, car, &Slope, &asked, kStep);
    CHECK(s->next <= kRainSplashes);
}

} // namespace

namespace
{
void TestMist()
{
    const Vec3f eye = {100.0f, 50.0f, 200.0f}, ahead = {0.0f, 0.0f, 1.0f}, wind = {10.0f, 0.0f, 0.0f};
    RainMist mist;
    for (int i = 0; i < 600; ++i)
        StepRainMist(&mist, 0.99f, eye, wind, 4u, kStep);
    CHECK(mist.count == 0u); // only in the heaviest rain
    StepRainMist(&mist, 1.0f, eye, wind, 0u, kStep);
    CHECK(mist.count == 0u);
    StepRainMist(&mist, 1.0f, eye, wind, 4u, kStep);
    CHECK(mist.count == 4u && mist.wait >= 0.2f && mist.wait <= 3.0f);
    for (uint32_t i = 0u; i < 4u; ++i)
    {
        const RainMist::Puff& p = mist.puffs[i];
        const float away = std::hypot(p.at.x - 100.0f, p.at.z - 200.0f);
        CHECK(away > 28.2f - 5.7f && away < 42.5f + 5.7f && std::fabs(p.at.y - 75.0f) <= 2.0f);
        CHECK(p.velocity.x >= 8.0f && p.velocity.x <= 10.0f && p.velocity.y <= -12.0f && p.velocity.y >= -16.0f);
        CHECK(p.size >= 40.0f && p.size <= 45.0f && p.life >= 1.0f && p.life <= 1.8f);
    }
    uint32_t most = 0u;
    static SpecialEffectsVertex out[kMaxRainMist * 4u];
    for (int i = 0; i < 60 * 600; ++i)
    {
        StepRainMist(&mist, 1.0f, eye, wind, 4u, kStep);
        most = std::max(most, mist.count);
        const uint32_t quads = FillRainMist(mist, eye, ahead, out);
        CHECK(quads <= mist.count);
        for (uint32_t q = 0u; q < quads * 4u; ++q)
            if (!(out[q].positionRotation[2] > eye.z && Unpack(out[q].rgba[3]) <= 0.3001f && std::fabs(Unpack(out[q].uvscale[2])) <= 45.1f))
            {
                CHECK(false);
                break;
            }
    }
    CHECK(most >= 8u && most <= kMaxRainMist);
    for (int i = 0; i < 120; ++i)
        StepRainMist(&mist, 0.5f, eye, wind, 4u, kStep);
    CHECK(mist.count == 0u); // those alive end by themselves
}
} // namespace

int main()
{
    TestMist();
    TestDrops();
    TestSplashes();
    std::printf("rain_tank_test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
