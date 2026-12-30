// tests/screen_effects_test.cpp: mud, water and dirt on the screen (no game data)
#include <cmath>
#include <cstdio>

#include "fuelgx/screen_effects.h"

using namespace fuelgx;

namespace
{

int g_checks = 0, g_failures = 0;

#define CHECK(cond)                                                          \
    do                                                                       \
    {                                                                        \
        ++g_checks;                                                          \
        if (!(cond))                                                         \
        {                                                                    \
            ++g_failures;                                                    \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
        }                                                                    \
    } while (0)

constexpr float kDt = 1.0f / 60.0f;
constexpr float kDry[kRetailMaxWheels] = {};

struct Rig
{
    ScreenEffects fx;
    WheelEmitter wheels[kRetailMaxWheels];
    ScreenEffectInput in;

    Rig()
    {
        in.wheels = wheels;
        in.waterDepth = kDry;
        in.speed = 20.0f;
    }
    void Run(float seconds)
    {
        for (int i = 0; i < static_cast<int>(seconds / kDt + 0.5f); ++i)
            StepScreenEffects(&fx, in, kDt);
    }
    uint32_t Count(ScreenSplatKind kind) const
    {
        uint32_t n = 0u;
        for (uint32_t i = 0u; i < fx.count; ++i)
            n += fx.splats[i].kind == kind ? 1u : 0u;
        return n;
    }
};

void TestNothing()
{
    Rig r;
    r.Run(10.0f);
    CHECK(r.fx.count == 0u);
}

void TestMud()
{
    Rig r;
    r.wheels[2].parts[kPartSmoke].on = true;
    r.in.speed = 2.9f;
    r.Run(2.0f);
    CHECK(r.fx.count == 0u); // Too slow
    r.in.speed = 3.1f;
    r.Run(20.0f);
    const uint32_t n = r.Count(ScreenSplatKind::Mud); // One every 0.7 to 1 s, each stays for 4 s
    CHECK(n >= 4u && n <= 6u && n == r.fx.count);
    for (uint32_t i = 0u; i < r.fx.count; ++i)
    {
        const ScreenSplat& s = r.fx.splats[i];
        CHECK(s.sizeX >= 0.3f && s.sizeX <= 0.5f && s.sizeX == s.sizeY && s.picture < 3u);
        CHECK(s.y >= -1.0f && s.y <= 0.7f * std::fabs(s.x) + 0.3f - 1.0f + 1.0e-5f);
    }
    r.wheels[2].parts[kPartSmoke].on = false;
    r.Run(4.1f);
    CHECK(r.fx.count == 0u);
}

void TestSplashSides()
{
    for (int side = 0; side < 2; ++side)
    {
        Rig r;
        float depth[kRetailMaxWheels] = {};
        depth[side * 2 + 1] = 0.2f;
        r.in.waterDepth = depth;
        r.Run(10.0f);
        CHECK(r.Count(ScreenSplatKind::Splash) >= 8u && r.fx.count == r.Count(ScreenSplatKind::Splash));
        for (uint32_t i = 0u; i < r.fx.count; ++i)
            CHECK(side == 0 ? r.fx.splats[i].x <= 0.0f : r.fx.splats[i].x >= 0.0f);
    }
}

void TestRain()
{
    Rig r;
    r.in.wetness = 0.04f;
    r.Run(2.0f);
    CHECK(r.fx.count == 0u);
    r.in.wetness = 0.2f;
    r.Run(12.0f);
    const uint32_t light = r.fx.count;
    r.in.wetness = 1.0f;
    r.Run(12.0f);
    CHECK(light > 5u && r.fx.count > 4u * light && r.fx.count < kMaxScreenSplats);

    // On a standing vehicle water runs down, in motion it is driven outwards.
    Rig still;
    still.in.speed = 0.0f;
    still.in.wetness = 1.0f;
    still.Run(kDt);
    CHECK(still.fx.count == 1u);
    still.in.wetness = 0.0f;
    const ScreenSplat before = still.fx.splats[0];
    still.Run(1.0f);
    const ScreenSplat slow = still.fx.splats[0];
    CHECK(std::fabs(slow.x - before.x) < 1.0e-6f && std::fabs(slow.y - before.y + 0.05f) < 1.0e-3f);
    still.in.speed = 20.0f;
    still.Run(1.0f);
    const ScreenSplat fast = still.fx.splats[0];
    CHECK(std::hypot(fast.x, fast.y) - std::hypot(slow.x, slow.y) > 0.045f);
}

void TestDirt()
{
    Rig r;
    r.in.frontDirt = 0.1f;
    r.Run(1.0f);
    CHECK(r.fx.count == 0u);
    r.in.frontDirt = 0.4f;
    r.wheels[0].parts[kPartSmoke].on = true;
    r.in.speed = 0.0f;
    for (float& c : r.wheels[0].parts[kPartSmoke].next.rgba)
        c = 0.2f;
    r.Run(10.0f); // Stays longer than the others
    CHECK(r.fx.count == 4u && r.Count(ScreenSplatKind::Dirt) == 4u);
    CHECK(std::fabs(r.fx.dirtColour.x - 0.2f) < 1.0e-3f);
    SpecialEffectsVertex v[16];
    CHECK(PackScreenSplats(r.fx, ScreenSplatKind::Mud, 0u, v) == 0u);
    {
        // Mud that knows its place in the picture: turned by a quarter, its corner (-, -) goes to the lower right.
        ScreenEffects one;
        one.count = 1u;
        one.splats[0].sizeX = one.splats[0].sizeY = 0.5f;
        CHECK(PackScreenSplats(one, ScreenSplatKind::Mud, 0u, v) == 1u && v[0].rgba[0] == 0x3800u && v[0].rgba[1] == 0x3800u);
        one.splats[0].turn = 1.5707963f;
        CHECK(PackScreenSplats(one, ScreenSplatKind::Mud, 0u, v, true) == 1u);
        CHECK(std::abs(static_cast<int>(v[0].rgba[0]) - 0x3922) <= 1 && std::abs(static_cast<int>(v[0].rgba[1]) - 0x3A00) <= 1); // .6417, .75
        CHECK(v[0].rgba[2] == 0x3800u && v[0].rgba[3] == 0x3C00u);
    }
    CHECK(PackScreenSplats(r.fx, ScreenSplatKind::Dirt, 0u, v) == 4u);
    CHECK(v[0].positionRotation[1] == 0.95f && v[0].rgba[3] == 0x3A66u); // 0.8 as FLOAT16
    r.in.frontDirt = 0.0f;                                              // Washed
    r.Run(kDt);
    CHECK(r.fx.count == 0u);
}

} // namespace

int main()
{
    TestNothing();
    TestMud();
    TestSplashSides();
    TestRain();
    TestDirt();
    std::printf("screen_effects_test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
