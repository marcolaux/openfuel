// Host test of src/vehicle_sparks.cpp: how many sparks a contact and a pipe throw, how they fly, their end and the streaks
// that are drawn. Synthetic vehicle, no game data.
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

#include "fuelgx/vehicle_sparks.h"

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

struct Rig
{
    std::unique_ptr<VehicleSparks> s{new VehicleSparks()};
    std::vector<float> params = std::vector<float>(kRetailVehicleParamCount, 0.0f);
    VehicleState state;
    VehicleExhaust pipe;
    EffectVehicle v;
    EffectFrame frame;

    explicit Rig(float speed)
    {
        params[619] = 200.0f; // km/h: 48.3 m/s
        state.retail.ready = true;
        state.retail.velocity[2] = speed;
        pipe.direction = {0.0f, 0.0f, -1.0f};
        for (int i = 0; i < 4; ++i)
            v.chassis.m[i * 5] = 1.0f;
        v.state = &state;
        v.params = params.data();
        frame.dt = 1.0f / 60.0f;
    }
    void Step(uint32_t perBurst = 20u, uint32_t most = kMaxSparks) { StepVehicleSparks(s.get(), &v, 1u, frame, perBurst, most); }
    void Slide()
    {
        ++state.retail.sparkSerial;
        state.retail.sparkMotion[2] = state.retail.velocity[2];
    }
};

void TestContact()
{
    Rig r(20.0f);
    r.Step();
    CHECK(r.s->count == 0u);
    r.Slide();
    r.Step();
    CHECK(r.s->count == 20u);
    for (uint32_t i = 0u; i < r.s->count; ++i)
    {
        const Spark& p = r.s->sparks[i];
        CHECK(p.life >= 0.1f && p.life <= 0.3f && p.rides);
        CHECK(std::fabs(p.origin.y) <= 0.3f);
        // Between 10 m/s backwards and 10 m/s up
        CHECK(p.velocity.x == 0.0f && std::fabs(p.velocity.y - p.velocity.z - 10.0f) < 1.0e-3f && p.velocity.z <= 0.0f);
    }
    r.Step(); // No contact any more: none is added, and they move along with the vehicle
    CHECK(r.s->count == 20u && std::fabs(r.s->sparks[0].origin.z - 20.0f / 60.0f) < 1.0e-4f);
    for (int i = 0; i < 20; ++i)
        r.Step();
    CHECK(r.s->count == 0u && r.s->peak == 20u);

    // Backwards: they fly to the front
    Rig back(-15.0f);
    back.Slide();
    back.Step();
    CHECK(back.s->count == 20u && back.s->sparks[0].velocity.z >= 0.0f);

    // As many a second at 30 pictures a second, never more than allowed, and none when switched off
    Rig slow(20.0f);
    slow.frame.dt = 1.0f / 30.0f;
    slow.Slide();
    slow.Step();
    CHECK(slow.s->count == 40u);
    Rig many(20.0f);
    for (int i = 0; i < 60; ++i)
    {
        many.Slide();
        many.Step(20u, 100u);
    }
    CHECK(many.s->peak == 100u);
    Rig off(20.0f);
    off.Slide();
    off.Step(0u, 0u);
    CHECK(off.s->count == 0u);

    // Other vehicles throw none at a contact
    Rig other(20.0f);
    other.v.slot = 3u;
    other.Slide();
    other.Step();
    CHECK(other.s->count == 0u);
}

void TestPipes()
{
    Rig r(20.0f);
    r.v.exhausts = &r.pipe;
    r.v.exhaustCount = 1u;
    r.state.retail.throttle = 1.0f;
    r.Step();
    CHECK(r.s->count == 0u);
    r.state.retail.gear = 2;
    r.Step();
    CHECK(r.s->count == 1u); // One for each pipe, thin, for .7 to 1 s
    const Spark p = r.s->sparks[0];
    CHECK(p.life >= 0.7f && p.life <= 1.0f && p.halfWidth >= 0.003f && p.halfWidth <= 0.005f && p.pipe);
    CHECK(p.length >= 0.06f && p.length <= 0.105f && p.origin.y == 0.0f);
    CHECK(std::fabs(p.velocity.x) <= 5.0f && p.velocity.x == p.velocity.y && std::fabs(p.velocity.x - p.velocity.z - 1.5f) < 1.0e-4f);
    r.Step();
    CHECK(r.s->count == 1u); // Once a change
    r.state.retail.throttle = 0.2f;
    r.state.retail.gear = 3;
    r.Step();
    CHECK(r.s->count == 1u);
    Rig off(20.0f);
    off.v.exhausts = &off.pipe;
    off.v.exhaustCount = 1u;
    off.state.retail.throttle = 1.0f;
    off.state.retail.gear = 2;
    off.Step(0u);
    CHECK(off.s->count == 0u);

    // Near the top speed about 60 / 16 bursts a second
    Rig top(47.0f);
    top.v.exhausts = &top.pipe;
    top.v.exhaustCount = 1u;
    int bursts = 0;
    for (int i = 0; i < 6000; ++i)
    {
        top.s->count = 0u;
        top.Step();
        bursts += top.s->count == 1u;
    }
    CHECK(bursts > 250 && bursts < 500);
}

void TestPack()
{
    Rig r(20.0f);
    std::vector<SpecialEffectsVertex> out(kMaxSparks * 8u);
    const Vec3f eye = {5.0f, 0.0f, 0.0f}, view = {-1.0f, 0.0f, 0.0f};
    r.Slide();
    r.Step();
    CHECK(PackVehicleSparks(*r.s, eye, view, out.data(), false) == 0u); // No length yet
    r.Step();
    const uint32_t quads = PackVehicleSparks(*r.s, eye, view, out.data(), false);
    CHECK(quads == 20u);
    const auto gap = [&](uint32_t a, uint32_t b) {
        const float* p = out[a].positionRotation;
        const float* q = out[b].positionRotation;
        return std::sqrt((p[0] - q[0]) * (p[0] - q[0]) + (p[1] - q[1]) * (p[1] - q[1]) + (p[2] - q[2]) * (p[2] - q[2]));
    };
    for (uint32_t q = 0u; q < quads; ++q)
    {
        CHECK(std::fabs(gap(q * 4u, q * 4u + 1u) - 0.05f) < 1.0e-3f);
        const float length = gap(q * 4u, q * 4u + 2u);
        CHECK(length > 0.05f && length < 0.18f); // At most its way in 1/60 s
    }
    CHECK(PackVehicleSparks(*r.s, eye, {1.0f, 0.0f, 0.0f}, out.data(), false) == 0u); // Behind the camera
    CHECK(PackVehicleSparks(*r.s, eye, view, out.data(), true) == 20u);
    CHECK(gap(0u, 1u) == 0.0f && gap(2u, 3u) == 0.0f && gap(1u, 2u) > 0.04f);
}

} // namespace

int main()
{
    TestContact();
    TestPipes();
    TestPack();
    std::printf("vehicle_sparks_test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
