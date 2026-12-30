// Host test of src/vehicle_patches.cpp: which vehicles have a dark patch, how it fades in, where it lies and how large it is.
// Synthetic vehicles, no game data.
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

#include "fuelgx/vehicle_patches.h"

using namespace fuelgx;

namespace
{

int g_failures = 0, g_checks = 0;
#define CHECK(cond)                                                                                                    \
    do                                                                                                                 \
    {                                                                                                                  \
        ++g_checks;                                                                                                    \
        if (!(cond))                                                                                                   \
        {                                                                                                              \
            ++g_failures;                                                                                              \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                                \
        }                                                                                                              \
    } while (0)

float Real(uint16_t h)
{
    if ((h & 0x7FFFu) == 0u)
        return 0.0f;
    const float v = std::ldexp(1.0f + static_cast<float>(h & 0x3FFu) / 1024.0f, static_cast<int>((h >> 10) & 31u) - 15);
    return (h & 0x8000u) ? -v : v;
}

bool Near(float a, float b, float e) { return std::fabs(a - b) <= e; }

struct Rig
{
    std::unique_ptr<VehiclePatches> patches{new VehiclePatches()};
    std::vector<float> params = std::vector<float>(kRetailVehicleParamCount, 0.0f);
    std::vector<SkidTrailVertex> out = std::vector<SkidTrailVertex>(kMaxPatchQuads * 4u);
    VehicleState state;
    VehicleModel model;
    PatchVehicle v;
    PatchFrame frame;

    Rig()
    {
        params[49] = params[50] = 0.4f;
        params[51] = params[52] = 0.3f;
        model.wheelbase = 2.5f;
        model.trackWidth = 1.5f;
        model.dimensions = {2.0f, 1.5f, 4.0f};
        const float x[4] = {0.75f, -0.75f, 0.75f, -0.75f}, z[4] = {1.25f, 1.25f, -1.25f, -1.25f};
        for (int i = 0; i < 4; ++i)
            model.wheelHubRestPos[i] = {x[i], 0.4f, z[i]};
        v.slot = 3u;
        v.state = &state;
        v.model = &model;
        v.params = params.data();
        v.simulated = true;
        frame.eye = {0.0f, 3.0f, -10.0f};
        frame.dt = 0.1f;
    }
    uint32_t Pack() { return PackVehiclePatches(patches.get(), &v, 1u, frame, out.data()); }
    float Opacity(uint32_t quad) const { return Real(out[quad * 4u].rgba[3]); }
    // Size of a quad; the pull towards the eye changes it a little
    float Across(uint32_t q) const { return out[q * 4u + 2u].positionTangent[0] - out[q * 4u].positionTangent[0]; }
    float Along(uint32_t q) const { return out[q * 4u + 1u].positionTangent[2] - out[q * 4u].positionTangent[2]; }
};

void TestCar()
{
    Rig r;
    CHECK(r.Pack() == 5u);
    CHECK(Near(r.Opacity(0), 0.3f, 0.001f) && Near(r.Opacity(1), 0.15f, 0.001f));
    for (int i = 0; i < 4; ++i)
        r.Pack();
    CHECK(r.Opacity(0) == 1.0f && r.Opacity(4) == 0.5f);
    CHECK(Near(r.Across(0), 2.4f, 0.04f) && Near(r.Along(0), 4.0f, 0.12f));
    CHECK(Near(r.Across(1), 0.6f, 0.02f) && Near(r.Along(1), 1.28f, 0.03f));
    for (uint32_t i = 0; i < 20u; ++i)
    {
        const SkidTrailVertex& p = r.out[i];
        CHECK(p.positionTangent[1] > 0.0f && p.positionTangent[1] < 0.25f && p.normalLift[1] == 1.0f);
        CHECK(p.rgba[0] == 0u && p.rgba[1] == 0u && p.rgba[2] == 0u);
    }
    // Fog leaves a fifth
    r.frame.fog = 1.0f;
    r.Pack();
    CHECK(Near(r.Opacity(0), 0.2f, 0.001f));
    r.frame.fog = 0.25f;
    r.Pack();
    CHECK(Near(r.Opacity(0), 0.75f, 0.001f));
}

void TestWhen()
{
    Rig r;
    r.frame.eye = {0.0f, 3.0f, -30.0f};
    CHECK(r.Pack() == 1u); // The wheels only to 20 m
    r.frame.eye.z = -150.0f;
    CHECK(r.Pack() == 1u);
    r.frame.reach = 60.0f;
    CHECK(r.Pack() == 0u && r.patches->whole[3] == 0.0f);
    r.frame.eye.z = -10.0f;
    r.frame.reach = 200.0f;
    // Behind the camera it goes on fading in, but is not drawn
    r.frame.view = {0.0f, 0.0f, -1.0f};
    CHECK(r.Pack() == 0u && r.patches->whole[3] > 0.0f);
    r.frame.view = {0.0f, 0.0f, 1.0f};
    CHECK(Near((r.Pack(), r.Opacity(0)), 0.6f, 0.001f));
    // A wheel in the air has none; both on the left up: no large one either
    r.state.wheelGrounded[kWheelFrontLeft] = false;
    CHECK(r.Pack() == 4u);
    r.state.wheelGrounded[kWheelRearLeft] = false;
    CHECK(r.Pack() == 2u && r.patches->whole[3] == 0.0f);
    r.v.simulated = false; // Moves along its way: what the last simulated step left does not count
    CHECK(r.Pack() == 5u);
    // Gone and back: fades in anew
    CHECK(PackVehiclePatches(r.patches.get(), nullptr, 0u, r.frame, r.out.data()) == 0u && r.patches->wheel[3][0] == 0.0f);
}

void TestBike()
{
    Rig r;
    r.model.isTwoWheeler = true;
    r.model.trackWidth = 0.2f;
    r.model.dimensions = {0.8f, 1.1f, 2.2f};
    for (Vec3f& hub : r.model.wheelHubRestPos)
        hub.x = 0.0f;
    r.frame.dt = 1.0f;
    CHECK(r.Pack() == 3u);
    CHECK(Near(r.Opacity(0), 0.6f, 0.001f));
    CHECK(Near(r.Across(0), 0.96f, 0.02f) && Near(r.Along(0), 2.5f, 0.04f));
}

void TestSlope()
{
    Rig r;
    const float s = std::sin(0.4f), c = std::cos(0.4f);
    r.state.groundNormal = {0.0f, c, -s}; // Uphill along +Z
    r.state.up = r.state.groundNormal;
    r.state.forward = {0.0f, s, c};
    r.frame.eye = {0.0f, 12.0f, -4.0f};
    CHECK(r.Pack() == 5u);
    for (uint32_t i = 0; i < 20u; ++i)
    {
        const float* const p = r.out[i].positionTangent;
        const float above = p[1] * c - p[2] * s;
        CHECK(above > 0.0f && above < 0.25f);
    }
}

void TestRoom()
{
    Rig r;
    std::vector<PatchVehicle> many(kMaxPatchVehicles, r.v);
    for (uint32_t i = 0; i < kMaxPatchVehicles; ++i)
        many[i].slot = i;
    CHECK(PackVehiclePatches(r.patches.get(), many.data(), kMaxPatchVehicles, r.frame, r.out.data()) == kMaxPatchQuads);
}

} // namespace

int main()
{
    TestCar();
    TestWhen();
    TestBike();
    TestSlope();
    TestRoom();
    std::printf("vehicle_patches_test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
