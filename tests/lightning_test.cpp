// Host test of the strikes of lightning (lightning.h): how often, where, how long, the flash, and the bands of a bolt's quad.
#include "fuelgx/lightning.h"

#include <cmath>
#include <cstdio>
#include <vector>

#include "fuelgx/vehicle_effects.h"

using namespace fuelgx;

namespace
{

int g_checks = 0, g_failures = 0;
#define CHECK(c) (++g_checks, (c) ? (void)0 : (void)(++g_failures, std::printf("FAIL line %d: %s\n", __LINE__, #c)))

constexpr float kStep = 1.0f / 60.0f;

float Ground(float, float, void* user) { return *static_cast<float*>(user); }

float Unpack(uint16_t h)
{
    if ((h & 0x7FFFu) == 0u)
        return 0.0f;
    return (h & 0x8000u ? -1.0f : 1.0f) * std::ldexp(1.0f + static_cast<float>(h & 0x3FFu) / 1024.0f, ((h >> 10) & 31) - 15);
}

} // namespace

int main()
{
    const Vec3f eye = {1000.0f, 300.0f, -500.0f}, forward = {0.0f, 0.0f, 1.0f};
    float ground = 100.0f;

    Lightning l;
    for (int i = 0; i < 6000; ++i)
        StepLightning(&l, 0.94f, eye, forward, &Ground, &ground, kStep);
    CHECK(l.strikes == 0u); // below 0.95 none

    uint32_t flashes = 0u, before = 0u, alive = 0u;
    for (int i = 0; i < 60 * 600; ++i) // ten minutes
    {
        StepLightning(&l, 1.0f, eye, forward, &Ground, &ground, kStep);
        const float distance = std::hypot(l.thunder.x - eye.x, l.thunder.z - eye.z);
        if (l.strikes != before)
        {
            before = l.strikes;
            CHECK(distance > 848.0f && distance < 4243.0f);
            if (l.flash > 0.0f)
            {
                ++flashes;
                CHECK(l.flash <= 0.45f * (1.0f - 848.0f / 3000.0f) && l.thunder.z > eye.z);
            }
            l.flash = 0.0f;
        }
        for (const LightningBolt& bolt : l.bolts)
            if (bolt.life > 0.0f)
            {
                ++alive;
                CHECK(bolt.life <= 1.2f && bolt.picture < kLightningPictures && bolt.foot.y == ground);
                CHECK(std::fabs(bolt.foot.y + bolt.height - (eye.y + 600.0f)) < 0.01f);
            }
    }
    CHECK(l.strikes > 200u && l.strikes < 290u); // one in 2.5 s
    CHECK(flashes > 10u && flashes < l.strikes / 3u);
    CHECK(alive > 0u);

    // The flash waits for a picture, but not long; bolts go out when the clouds open
    l.flash = 0.3f;
    l.flashAge = 0.0f;
    StepLightning(&l, 0.0f, eye, forward, &Ground, &ground, kStep);
    CHECK(l.flash == 0.3f);
    for (int i = 0; i < 90; ++i)
        StepLightning(&l, 0.0f, eye, forward, &Ground, &ground, kStep);
    CHECK(l.flash == 0.0f);
    for (const LightningBolt& bolt : l.bolts)
        CHECK(bolt.life == 0.0f);

    LightningBolt bolt;
    bolt.life = 1.0f;
    CHECK(LightningAlpha(bolt) == 1.0f);
    bolt.life = 0.15f;
    CHECK(std::fabs(LightningAlpha(bolt) - 0.5f) < 1e-4f);

    // A picture: alpha lit in blocks 10 and 11 of the first bolt's band 3, colour in blocks 8 to 13 there
    std::vector<uint8_t> pixels(256u * 64u * 16u, 0u);
    CHECK(!ReadLightningShape(pixels.data(), pixels.size() - 1u, nullptr));
    for (uint32_t x = 8u; x < 14u; ++x)
    {
        uint8_t* const block = pixels.data() + ((3u * 4u + 1u) * 256u + x) * 16u;
        block[0] = x == 10u || x == 11u ? 200u : 0u;
        block[9] = 0xF8u;
    }
    LightningShape shape;
    CHECK(ReadLightningShape(pixels.data(), pixels.size(), &shape));
    CHECK(shape.from[0][0][3] == 10.0f / 64.0f && shape.to[0][0][3] == 12.0f / 64.0f);
    CHECK(shape.from[1][0][3] == 8.0f / 64.0f && shape.to[1][0][3] == 14.0f / 64.0f);
    CHECK(shape.to[0][0][2] == 0.0f && shape.to[0][1][3] == 0.0f);

    Lightning one;
    one.bolts[0].foot = {1000.0f, 100.0f, 1500.0f};
    one.bolts[0].height = 800.0f;
    one.bolts[0].life = 1.0f;
    std::vector<SpecialEffectsVertex> v(kMaxLightningQuads * 4u);
    CHECK(FillLightning(one, shape, 0.0f, eye, forward, v.data()) == 1u);
    CHECK(std::fabs(Unpack(v[0].uvscale[2]) - (10.0f / 64.0f - 0.5f) * 720.0f) < 0.5f);
    CHECK(std::fabs(Unpack(v[2].uvscale[2]) - (12.0f / 64.0f - 0.5f) * 720.0f) < 0.5f);
    CHECK(std::fabs(Unpack(v[1].uvscale[3]) - (0.5f - 3.0f / 16.0f) * 800.0f) < 0.5f); // upper edge
    CHECK(std::fabs(Unpack(v[1].uvscale[1]) - 3.0f / 16.0f) < 1e-3f);
    CHECK(v[0].positionRotation[1] == 500.0f && v[0].positionRotation[3] == 0.0f);
    CHECK(Unpack(v[0].rgba[0]) == 3.5f && Unpack(v[0].rgba[3]) == 1.0f);
    CHECK(FillLightning(one, shape, 1.0f, eye, forward, v.data()) == 1u);
    CHECK(std::fabs(Unpack(v[0].uvscale[2]) - (8.0f / 64.0f - 0.5f) * 720.0f) < 0.5f);
    CHECK(FillLightning(one, shape, 0.0f, eye, {0.0f, 0.0f, -1.0f}, v.data()) == 0u); // behind the camera

    std::printf("lightning_test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
