// Host test of src/vehicle_effects.cpp: which parts of a wheel emitter run on which ground, how many particles there
// are and how they move, and the geometry of the trails. Synthetic vehicle, no game data.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

#include "fuelgx/vehicle_effects.h"

using namespace fuelgx;

namespace
{

int g_failures = 0, g_checks = 0;
#define CHECK(cond, ...)                                                                                               \
    do                                                                                                                 \
    {                                                                                                                  \
        ++g_checks;                                                                                                    \
        if (!(cond))                                                                                                   \
        {                                                                                                              \
            ++g_failures;                                                                                              \
            std::printf("FAIL %s:%d: ", __FILE__, __LINE__);                                                           \
            std::printf(__VA_ARGS__);                                                                                  \
            std::printf("\n");                                                                                         \
        }                                                                                                              \
    } while (0)

constexpr float kDt = 1.0f / 60.0f;
const Vec3f kSand = {0.40f, 0.30f, 0.20f};

float FromHalf(uint16_t h)
{
    const int e = (h >> 10) & 31;
    const float m = static_cast<float>(h & 1023) / 1024.0f;
    const float v = e == 0 ? std::ldexp(m, -14) : std::ldexp(1.0f + m, e - 15);
    return (h & 0x8000) ? -v : v;
}

struct Rig
{
    std::unique_ptr<VehicleEffects> fx{new VehicleEffects()};
    std::vector<SkidTrailVertex> vertices{kMaxSkidTrails * kSkidTrailVertices};
    std::vector<float> params = std::vector<float>(kRetailVehicleParamCount, 0.0f);
    VehicleState state;
    RetailSurfaceSource surfaces;
    EffectFrame frame;
    uint32_t slot = 0u;

    explicit Rig(int surface, float speed, uint32_t vehicleSlot = 0u) : slot(vehicleSlot)
    {
        fx->skids.vertices = vertices.data();
        params[49] = params[50] = 0.4f;
        params[51] = params[52] = 0.25f;
        params[634] = 1.0f;
        for (int p = 671; p <= 674; ++p)
            params[static_cast<size_t>(p)] = 1.0f;
        RetailVehicleDynamics& d = state.retail;
        d.ready = true;
        d.wheelCount = 4;
        d.position[1] = 0.8f;
        for (int w = 0; w < 4; ++w)
        {
            RetailWheelState& wheel = d.wheels[w];
            wheel.radius = 0.5f;
            wheel.compression = wheel.shownCompression = 0.1f;
            wheel.centre[0] = w < 2 ? 0.8f : -0.8f;
            wheel.centre[1] = 0.4f;
            wheel.centre[2] = (w & 1) ? -1.3f : 1.3f;
            wheel.hub[0] = wheel.centre[0];
            wheel.hub[1] = -0.5f;
            wheel.hub[2] = wheel.centre[2];
            wheel.capacity = 1.0f;
            Ground(w, surface);
        }
        Speed(speed);
        surfaces.sample = [](void*, const Vec3f&, RetailSurfaceBlend* out) { out->colour = kSand; };
        frame.surfaces = &surfaces;
        frame.dt = kDt;
    }
    void Ground(int w, int surface)
    {
        std::memset(state.retail.wheels[w].weights, 0, sizeof(state.retail.wheels[w].weights));
        state.retail.wheels[w].weights[surface] = 1.0f;
    }
    void Speed(float mps)
    {
        state.retail.velocity[2] = mps;
        for (RetailWheelState& wheel : state.retail.wheels)
            wheel.jointSpeed = mps;
    }
    void Slip(float ratio)
    {
        for (RetailWheelState& wheel : state.retail.wheels)
            wheel.demand = ratio;
    }
    void Step(int frames = 1)
    {
        RetailVehicleDynamics& d = state.retail;
        for (int i = 0; i < frames; ++i)
        {
            const float way = d.velocity[2] * kDt;
            d.position[2] += way;
            for (RetailWheelState& wheel : d.wheels)
                wheel.centre[2] += way;
            state.position = {d.position[0], 0.0f, d.position[2]};
            frame.eye = {0.0f, 2.0f, d.position[2] - 5.0f};
            EffectVehicle v;
            v.slot = slot;
            v.state = &state;
            v.params = params.data();
            StepVehicleEffects(fx.get(), &v, 1u, frame);
        }
    }
    uint32_t Count(EffectCell cell) const
    {
        uint32_t n = 0u;
        for (uint32_t i = 0u; i < fx->particleCount; ++i)
            n += fx->particles[i].cell == cell;
        return n;
    }
    uint32_t Trails(SkidTrail::State s) const
    {
        uint32_t n = 0u;
        for (const SkidTrail& t : fx->skids.trails)
            n += t.state == s;
        return n;
    }
    bool Only(EffectCell a, EffectCell b) const { return Count(a) > 0u && Count(a) + Count(b) == fx->particleCount; }
};

void TestSurfaces()
{
    struct Case
    {
        int surface;
        EffectCell wheel;
        bool dust, trail, axle;
    };
    const Case cases[] = {
        {SP_FLATDIRTROAD, EffectCell::Smoke, true, true, true},  {SP_ROUGHDIRTROAD, EffectCell::Stones, true, true, true},
        {SP_FLATEARTH, EffectCell::Smoke, true, true, true},     {SP_FLATROCK, EffectCell::Stones, true, true, true},
        {SP_SMALLSTONES, EffectCell::Stones, true, true, true},  {SP_BIGSTONES, EffectCell::Smoke, true, true, true},
        {SP_FLATSAND, EffectCell::Smoke, true, true, true},      {SP_FLATGRASS, EffectCell::Grass, true, false, false},
        {SP_SOFTSNOW, EffectCell::Smoke, true, true, true},      {SP_TARMAC, EffectCell::Smoke, false, false, false},
    };
    for (const Case& c : cases)
    {
        Rig rig(c.surface, 20.0f);
        rig.Step(60);
        CHECK((rig.Count(c.wheel) > 0u) == c.dust, "surface %d: wheel particles %u", c.surface, rig.Count(c.wheel));
        CHECK((rig.Count(EffectCell::AxleDust) > 0u) == c.axle, "surface %d: axle dust", c.surface);
        CHECK(rig.Count(c.wheel) + rig.Count(EffectCell::AxleDust) == rig.fx->particleCount, "surface %d: nothing else",
              c.surface);
        CHECK((rig.fx->skids.liveCount >= 4u) == c.trail, "surface %d: trails %u", c.surface, rig.fx->skids.liveCount);
    }
    Rig off(SP_FLATSAND, 20.0f);
    off.params[670] = 5.0f; // No effects at wheels 0 and 2
    off.Step(30);
    CHECK(off.fx->skids.liveCount == 2u, "wheels without effects (%u trails)", off.fx->skids.liveCount);
}

void TestWater()
{
    Rig puddle(SP_FLATSAND, 20.0f);
    for (float& depth : puddle.state.retail.waterDepth)
        depth = 0.2f;
    puddle.Step(60);
    CHECK(puddle.Only(EffectCell::Water, EffectCell::AxleDust) && puddle.fx->skids.liveCount == 0u ,
          "water: spray only, no trails (%u)", puddle.fx->skids.liveCount);

    Rig damp(SP_FLATSAND, 20.0f);
    damp.frame.wetness = 0.3f;
    damp.Step(60);
    CHECK(damp.Count(EffectCell::Water) > 0u && damp.Count(EffectCell::Smoke) == 0u && damp.fx->skids.liveCount >= 4u,
          "damp sand: spray and trails");
    Rig road(SP_TARMAC, 20.0f);
    road.frame.wetness = 0.3f;
    road.Step(60);
    CHECK(road.Only(EffectCell::Water, EffectCell::AxleDust) && road.fx->skids.liveCount == 0u, "damp road: spray");
    Rig grass(SP_FLATGRASS, 20.0f);
    grass.frame.wetness = 0.3f;
    grass.Step(60);
    CHECK(grass.fx->skids.liveCount == 0u && grass.Count(EffectCell::Grass) == 0u, "damp grass: neither tufts nor trails");
    Rig soaked(SP_FLATSAND, 20.0f);
    soaked.frame.wetness = 0.9f;
    soaked.Step(60);
    CHECK(soaked.fx->skids.liveCount == 0u && soaked.Count(EffectCell::Water) > 0u, "heavy rain: spray, no trails");
}

void TestSlip()
{
    Rig rig(SP_TARMAC, 20.0f);
    const float* p = rig.params.data();
    RetailVehicleDynamics& d = rig.state.retail;
    d.wheels[1].demand = 1.7f;
    CHECK(std::fabs(WheelEffectSlip(d, p, 1) - 0.7f) < 1.0e-5f, "slip without the brake");
    d.brakePedal = 1.0f;
    CHECK(std::fabs(WheelEffectSlip(d, p, 1) - 2.7f) < 1.0e-5f, "slip with the brake");
    d.velocity[2] = 1.9f;
    CHECK(std::fabs(WheelEffectSlip(d, p, 1) - 0.7f) < 1.0e-5f, "no brake term below 2 m/s");
    d.wheels[1].shownCompression = 0.0f;
    CHECK(WheelEffectSlip(d, p, 1) == 0.0f, "no slip in the air");

    Rig skid(SP_TARMAC, 20.0f);
    skid.Step(30);
    CHECK(skid.fx->particleCount == 0u && skid.fx->skids.liveCount == 0u, "rolling on tarmac leaves nothing");
    skid.Slip(3.0f);
    skid.Step(30);
    CHECK(skid.Count(EffectCell::Smoke) > 0u && skid.Trails(SkidTrail::State::Growing) == 4u, "slipping on tarmac");
    skid.Slip(1.0f);
    skid.Step(2); // Emitters are switched by the slip of the frame before
    CHECK(skid.Trails(SkidTrail::State::Growing) == 0u && skid.Trails(SkidTrail::State::Finished) == 4u,
          "the marks end with the slip");

    Rig burnout(SP_TARMAC, 0.0f);
    for (RetailWheelState& wheel : burnout.state.retail.wheels)
        wheel.jointSpeed = 15.0f;
    burnout.Step(60);
    // One puff every 0.03 to 0.08 s and wheel, life 0.5 s
    CHECK(burnout.Count(EffectCell::Smoke) >= 24u && burnout.Count(EffectCell::Smoke) <= 68u, "burnout puffs %u",
          burnout.Count(EffectCell::Smoke));
    CHECK(burnout.fx->skids.liveCount == 0u, "no marks on the spot");
    for (uint32_t i = 0u; i < burnout.fx->particleCount; ++i)
    {
        const EffectParticle& q = burnout.fx->particles[i];
        if (q.cell == EffectCell::Smoke)
            CHECK(std::fabs(q.velocity.z + 3.0f) < 1.0e-4f && q.rgba[0] == 1.0f, "white smoke thrown backwards");
    }
}

void TestPlayerDust()
{
    Rig rig(SP_FLATSAND, 21.0f);
    rig.Step(120);
    // ts = 0.6: one every 1.2 m for 0.5 s at 21 m/s = 8.75 a wheel
    const uint32_t smoke = rig.Count(EffectCell::Smoke);
    CHECK(smoke >= 28u && smoke <= 40u, "smoke at 21 m/s: %u", smoke);
    const float size = 0.3f + 0.3f * 0.6f;
    float lo = 1.0f, hi = 0.0f;
    for (uint32_t i = 0u; i < rig.fx->particleCount; ++i)
    {
        const EffectParticle& p = rig.fx->particles[i];
        if (p.cell != EffectCell::Smoke)
        {
            CHECK(p.anchor < 0 && p.size >= 2.0f && p.size <= 3.5f && p.rgba[0] > 0.49f && p.rgba[0] < 0.51f, "axle dust");
            continue;
        }
        CHECK(std::fabs(p.size - size) < 1.0e-4f && std::fabs(p.rgba[3] - 0.66f) < 1.0e-4f, "size and alpha");
        CHECK(std::fabs(p.rgba[1] / p.rgba[0] - 0.75f) < 1.0e-3f && std::fabs(p.rgba[2] / p.rgba[0] - 0.5f) < 1.0e-3f,
              "hue of the ground");
        CHECK(std::fabs(p.velocity.z + 21.0f * 0.24f) < 1.0e-3f && p.accel.y == 2.0f, "drifts back and up");
        lo = std::fmin(lo, p.rgba[0]);
        hi = std::fmax(hi, p.rgba[0]);
        const float behind = rig.state.retail.wheels[p.anchor].centre[2] - p.origin.z;
        CHECK(behind > 0.19f && behind < 1.5f, "moves along with its wheel (%.4f, wheel %d, age %.3f)", static_cast<double>(behind), p.anchor, static_cast<double>(p.age));
    }
    CHECK(lo >= 0.22f && hi <= 0.52f && hi - lo > 0.1f, "brightness %.2f..%.2f", static_cast<double>(lo),
          static_cast<double>(hi));

    rig.state.retail.wheels[0].shownCompression = 0.0f; // In the air
    rig.Step(1);
    CHECK(rig.Trails(SkidTrail::State::Growing) == 3u, "a wheel in the air ends its trail");
    rig.Speed(0.0f);
    rig.Step(200);
    CHECK(rig.fx->particleCount == 0u, "standing raises nothing (%u)", rig.fx->particleCount);

    Rig far(SP_FLATSAND, 21.0f);
    far.Step(30);
    std::vector<SpecialEffectsVertex> v(kMaxEffectParticles * 4u);
    const Vec3f eye = {0.0f, 2.0f, far.state.position.z - 5.0f};
    const uint32_t quads = PackEffectParticles(*far.fx, eye, {0.0f, 0.0f, 1.0f}, v.data());
    CHECK(quads > 0u && quads <= far.fx->particleCount, "packed %u", quads);
    for (uint32_t q = 1u; q < quads; ++q)
        CHECK(v[q * 4u].positionRotation[2] <= v[q * 4u - 4u].positionRotation[2], "far to near");
    CHECK(PackEffectParticles(*far.fx, {0.0f, 2.0f, -100.0f}, {0.0f, 0.0f, -1.0f}, v.data()) == 0u, "nothing behind the camera");
}

void TestComputerVehicle()
{
    Rig rig(SP_FLATSAND, 21.0f, 3u);
    rig.Step(120);
    uint32_t smoke = 0u;
    for (uint32_t i = 0u; i < rig.fx->particleCount; ++i)
    {
        const EffectParticle& p = rig.fx->particles[i];
        CHECK(p.anchor < 0 && !p.player, "stays in the world");
        if (p.cell != EffectCell::Smoke)
            continue;
        ++smoke;
        CHECK(p.size == 1.0f && p.rgba[3] >= 0.3f && p.rgba[3] <= 0.6f && std::fabs(p.velocity.z - 4.2f) < 1.0e-3f,
              "smoke of others");
    }
    CHECK(smoke > 20u, "smoke of others: %u", smoke);
    // A full pool: the others go without
    rig.Speed(60.0f);
    for (int i = 0; i < 400; ++i)
        rig.Step();
    CHECK(rig.fx->particleCount <= kMaxEffectParticles, "pool");

    const uint32_t before = rig.fx->particleCount;
    StepVehicleEffects(rig.fx.get(), nullptr, 0u, rig.frame);
    CHECK(rig.fx->particleCount <= before && rig.Trails(SkidTrail::State::Growing) == 0u, "a vehicle that is gone");
}

// Performance: computer vehicles throw less with distance, and a picture's limits take from them, not from the player
void TestPerformanceLimits()
{
    // The rig keeps the camera 5 m behind its vehicle; `eyeBack` puts it farther away for the step
    const auto thrown = [](bool cheap) {
        Rig rig(SP_FLATSAND, 21.0f, 3u);
        rig.frame.cheap = cheap;
        rig.Step(120);
        return rig.fx->particleCount;
    };
    CHECK(thrown(true) == thrown(false), "nothing changes near the camera");

    Rig other(SP_FLATSAND, 21.0f, 3u), own(SP_FLATSAND, 21.0f);
    other.Step(60);
    own.Step(60);
    std::vector<SpecialEffectsVertex> v(kMaxEffectParticles * 4u);
    EffectDrawLimits limits;
    limits.screens = 0.01f;
    const Vec3f view = {0.0f, 0.0f, 1.0f};
    const Vec3f eye = {0.0f, 2.0f, other.state.position.z - 8.0f};
    const uint32_t all = PackEffectParticles(*other.fx, eye, view, v.data());
    const uint32_t limited = PackEffectParticles(*other.fx, eye, view, v.data(), nullptr, limits);
    CHECK(limited > 0u && limited < all, "others fade out beyond the limit: %u of %u", limited, all);
    const Vec3f ownEye = {0.0f, 2.0f, own.state.position.z - 8.0f};
    CHECK(PackEffectParticles(*own.fx, ownEye, view, v.data(), nullptr, limits) ==
              PackEffectParticles(*own.fx, ownEye, view, v.data()),
          "the player's pieces stay");

    // Octagons: the same pieces; only the dust puffs lose corners
    std::vector<SpecialEffectsVertex> o(kMaxEffectParticles * 8u);
    EffectDrawLimits round;
    round.corner = 0.5f;
    const uint32_t squares = PackEffectParticles(*own.fx, ownEye, view, v.data());
    CHECK(PackEffectParticles(*own.fx, ownEye, view, o.data(), nullptr, round) == squares, "as many octagons as squares");
    uint32_t cut = 0u, whole = 0u;
    for (uint32_t i = 0u; i < squares; ++i)
    {
        const SpecialEffectsVertex &a = v[i * 4u + 3u], &b = o[i * 8u + 3u], &c = o[i * 8u + 4u];
        CHECK(std::memcmp(a.positionRotation, b.positionRotation, sizeof(a.positionRotation)) == 0, "same place");
        const bool isWhole = std::memcmp(b.uvscale, c.uvscale, sizeof(b.uvscale)) == 0 &&
                             std::memcmp(a.uvscale, b.uvscale, sizeof(a.uvscale)) == 0;
        (isWhole ? whole : cut) += 1u;
    }
    CHECK(cut > 0u, "puffs are cut: %u, whole: %u", cut, whole);
}

// A stuck car rocks on the spot with spinning wheels: its marks do not pile up. One that weaves over the ground keeps all.
void TestTrailHeap()
{
    Rig stuck(SP_FLATSAND, 0.0f), driving(SP_FLATSAND, 0.0f);
    uint32_t most = 0u, live = 0u;
    for (int i = 0; i < 60 * 120; ++i)
    {
        const float swing = std::cos(static_cast<float>(i) * kDt * 6.0f);
        stuck.Speed(6.0f * swing);
        stuck.Slip(5.0f);
        stuck.Step();
        most = std::max(most, stuck.Trails(SkidTrail::State::Finished));
        live = std::max(live, stuck.fx->skids.liveCount);
        if (i < 60 * 20) // 160 m, so none is out of range yet
        {
            driving.Speed(8.0f + 4.0f * swing);
            driving.Slip(5.0f);
            driving.Step();
        }
    }
    CHECK(stuck.fx->skids.nextSerial > 80u, "the stuck car lays many marks: %u", stuck.fx->skids.nextSerial);
    CHECK(most <= 4u * 2u && most >= 4u, "a stuck car keeps two marks a wheel: %u", most);
    CHECK(live <= 4u * 6u, "with those that fade: %u", live);
    CHECK(driving.Trails(SkidTrail::State::Fading) == 0u && driving.fx->skids.liveCount + 1u == driving.fx->skids.nextSerial,
          "a driving car keeps its marks: %u of %u", driving.fx->skids.liveCount, driving.fx->skids.nextSerial - 1u);
}

void TestTrails()
{
    Rig rig(SP_FLATSAND, 21.0f);
    rig.Step(60);
    const SkidTrail* trail = nullptr;
    uint32_t index = 0u;
    for (uint32_t i = 0u; i < kMaxSkidTrails; ++i)
        if (rig.fx->skids.trails[i].state == SkidTrail::State::Finished && rig.fx->skids.trails[i].wheel == 0u)
        {
            trail = &rig.fx->skids.trails[i];
            index = i;
            break;
        }
    CHECK(trail && trail->count == kSkidTrailPoints, "a full trail has 32 points");
    if (!trail)
        return;
    const SkidTrailVertex* v = &rig.vertices[index * kSkidTrailVertices];
    for (uint32_t p = 0u; p + 1u < trail->count; ++p)
    {
        const float dz = v[p * 2u + 2u].positionTangent[2] - v[p * 2u].positionTangent[2];
        const bool last = p + 2u == trail->count;
        CHECK(last ? dz <= 0.51f : std::fabs(dz - 0.5f) < 1.0e-3f, "spacing %.3f", static_cast<double>(dz));
        CHECK(std::fabs(v[p * 2u].positionTangent[0] - v[p * 2u + 1u].positionTangent[0] - 0.4f) < 1.0e-4f, "width");
        CHECK(std::fabs(v[p * 2u].positionTangent[1]) < 1.0e-4f, "on the ground");
        CHECK(FromHalf(v[p * 2u].rgba[3]) == (p == 0u ? 0.0f : 1.0f), "alpha of point %u", p);
        CHECK(v[p * 2u].normalLift[3] == 0.0625f && v[p * 2u].deepnessTarmac[0] == 0.1f && v[p * 2u].deepnessTarmac[1] == 0.0f,
              "attributes");
        CHECK(std::fabs(FromHalf(v[p * 2u].uvTangent[1]) - 0.15f * static_cast<float>(p)) < 0.01f || last, "v of point %u", p);
        CHECK(v[p * 2u].positionTangent[3] < 0.0f, "the tangent points back");
    }
    CHECK(FromHalf(v[trail->count * 2u - 1u].rgba[3]) == 0.0f, "ends without an edge");

    std::vector<uint16_t> indices(kMaxSkidIndices);
    const uint32_t n = PackSkidTrailIndices(rig.fx->skids, rig.frame.eye, {0.0f, 0.0f, 1.0f}, indices.data());
    CHECK(n > 0u && n % 6u == 0u, "indices %u", n);
    // The player's marks stay in the full set; another vehicle's go to the flat one unless they touched tarmac
    const Vec3f ahead = {0.0f, 0.0f, 1.0f};
    CHECK(PackSkidTrailIndices(rig.fx->skids, rig.frame.eye, ahead, indices.data(), SkidTrailSet::Flat) == 0u, "own marks flat");
    SkidTrail& other = rig.fx->skids.trails[index];
    other.wheel = kRetailMaxWheels;
    const uint32_t flat = PackSkidTrailIndices(rig.fx->skids, rig.frame.eye, ahead, indices.data(), SkidTrailSet::Flat);
    const uint32_t full = PackSkidTrailIndices(rig.fx->skids, rig.frame.eye, ahead, indices.data(), SkidTrailSet::Full);
    CHECK(flat == 6u * (other.count - 1u) && flat + full == n, "other vehicle: flat %u full %u of %u", flat, full, n);
    other.tarmac = true;
    CHECK(PackSkidTrailIndices(rig.fx->skids, rig.frame.eye, ahead, indices.data(), SkidTrailSet::Flat) == 0u, "tarmac flat");
    other.tarmac = false;
    other.wheel = 0u;

    // 30 trails a wheel, older ones fade within 5 s; the camera follows, so distance ends some of them first
    rig.Speed(35.0f);
    rig.Step(60 * 40);
    uint32_t mine = 0u;
    for (const SkidTrail& t : rig.fx->skids.trails)
        mine += t.wheel == 0u && t.state != SkidTrail::State::Free && t.state != SkidTrail::State::Fading;
    CHECK(mine <= kMaxSkidTrailsPerWheel + 1u && mine >= 12u, "trails of a wheel: %u", mine);
    for (const SkidTrail& t : rig.fx->skids.trails)
        if (t.state == SkidTrail::State::Finished)
            CHECK(std::fabs(t.middle.z - rig.frame.eye.z) <= 200.1f, "far trails fade");
    rig.state.retail.position[2] += 5000.0f;
    for (RetailWheelState& wheel : rig.state.retail.wheels)
        wheel.centre[2] += 5000.0f;
    rig.Step(1);
    CHECK(rig.fx->particleCount == 0u || rig.Trails(SkidTrail::State::Growing) == 4u, "put somewhere else");
    rig.Speed(0.0f);
    rig.Step(60 * 6);
    CHECK(rig.Trails(SkidTrail::State::Fading) == 0u && rig.Trails(SkidTrail::State::Finished) <= 4u,
          "old trails are gone after 5 s (%u)", rig.fx->skids.liveCount);
}

} // namespace

// One pipe that points up and back, on a vehicle that rolls on tarmac
struct PipeRig : Rig
{
    VehicleExhaust pipe;
    explicit PipeRig(float speed) : Rig(SP_TARMAC, speed)
    {
        params[52] = 0.4f;
        params[324] = 7000.0f;
        params[325] = 1000.0f;
        params[619] = 180.0f; // Shown top speed 43.5 m/s
        params[645] = 0.15f;
        params[646] = -1500.0f;
        params[653] = params[654] = 0.5f;
        pipe.position = {0.3f, 1.0f, -1.5f};
        pipe.direction = {0.0f, 0.6f, -0.8f};
    }
    void StepPipe(int frames = 1)
    {
        for (int i = 0; i < frames; ++i)
        {
            RetailVehicleDynamics& d = state.retail;
            const float way = d.velocity[2] * kDt;
            d.position[2] += way;
            for (RetailWheelState& wheel : d.wheels)
                wheel.centre[2] += way;
            state.position = {0.0f, 0.0f, d.position[2]};
            frame.eye = {0.0f, 2.0f, d.position[2] - 5.0f};
            EffectVehicle v;
            v.state = &state;
            v.params = params.data();
            v.exhausts = &pipe;
            v.exhaustCount = 1u;
            v.chassis.m[0] = v.chassis.m[5] = v.chassis.m[10] = v.chassis.m[15] = 1.0f;
            v.chassis.m[14] = d.position[2];
            StepVehicleEffects(fx.get(), &v, 1u, frame);
        }
    }
};

void TestExhaustSmoke()
{
    PipeRig rig(0.0f);
    rig.StepPipe(60);
    // One puff every 0.05 to 0.1 s
    const uint32_t n = rig.Count(EffectCell::Exhaust);
    CHECK(n >= 6u && n <= 20u, "%u puffs after a second", n);
    CHECK(rig.fx->flameCount == 0u, "no flame while standing");
    for (uint32_t i = 0u; i < rig.fx->particleCount; ++i)
    {
        const EffectParticle& p = rig.fx->particles[i];
        if (p.size == 0.0f) // The very first one of a pipe has the values of a new emitter
            continue;
        CHECK(p.life >= 0.5f && p.life <= 1.0f && p.size >= 0.15f && p.size <= 0.3f, "life %.3f size %.3f", p.life, p.size);
        CHECK(std::fabs(p.rgba[3] - 0.6f) < 1.0e-5f && p.rgba[0] <= 0.1f, "colour");
        CHECK(std::fabs(p.velocity.y - 0.6f) < 1.0e-5f && std::fabs(p.accel.y + 0.6f) < 1.0e-5f, "along the pipe, slowing down");
    }
    std::vector<SpecialEffectsVertex> v(kMaxEffectQuads * 4u);
    uint32_t exhaust = 0u;
    const uint32_t quads = PackEffectParticles(*rig.fx, rig.frame.eye, {0.0f, 0.0f, 1.0f}, v.data(), &exhaust);
    CHECK(exhaust > 0u && exhaust == quads, "all of them have the exhaust picture (%u of %u)", exhaust, quads);

    PipeRig moving(7.5f);
    moving.state.retail.throttle = 1.0f;
    moving.StepPipe(60);
    CHECK(moving.Count(EffectCell::Exhaust) > 0u, "smokes at 7.5 m/s");
    for (uint32_t i = 0u; i < moving.fx->particleCount; ++i)
    {
        const EffectParticle& p = moving.fx->particles[i];
        if (p.size == 0.0f)
            continue;
        CHECK(std::fabs(p.rgba[3] - 0.3f) < 1.0e-5f && p.size >= 0.24f && p.size <= 0.48f, "alpha %.3f size %.3f", p.rgba[3], p.size);
        CHECK(std::fabs(p.velocity.z - (-0.8f - 0.12f * 7.5f)) < 1.0e-5f, "blown back");
    }
    PipeRig fast(16.0f);
    fast.StepPipe(60);
    CHECK(fast.Count(EffectCell::Exhaust) == 0u, "none above 15 m/s");
}

// A particle has the values that were drawn when the one before it was born
void TestDrawnAhead()
{
    PipeRig rig(0.0f);
    const auto next = [&rig]() -> const EffectParticle* {
        const uint32_t before = rig.fx->particleCount;
        for (int i = 0; i < 10 && rig.fx->particleCount <= before; ++i)
            rig.StepPipe();
        return rig.fx->particleCount > before ? &rig.fx->particles[rig.fx->particleCount - 1u] : nullptr;
    };
    const EffectParticle* p = next();
    CHECK(p && p->size == 0.0f && p->life == 1.0f, "the first one is not visible");
    rig.state.retail.throttle = 1.0f; // 1.6 times the size
    p = next();
    CHECK(p && p->size >= 0.15f && p->size <= 0.3f, "size from before the change");
    for (int i = 0; i < 4; ++i)
        p = next();
    CHECK(p && p->size >= 0.24f && p->size <= 0.48f, "size from after the change");
}

void TestFading()
{
    VehicleEffects fx;
    EffectParticle& p = fx.particles[0];
    fx.particleCount = 1u;
    p.age = 0.5f;
    p.size = 3.0f;
    p.rgba[3] = 1.0f;
    std::vector<SpecialEffectsVertex> v(kMaxEffectQuads * 4u);
    const auto alpha = [&](bool fades, float distance, float age) {
        p.fades = fades;
        p.age = age;
        const uint32_t n = PackEffectParticles(fx, {0.0f, 0.0f, -distance}, {0.0f, 0.0f, 1.0f}, v.data());
        return n ? FromHalf(v[0].rgba[3]) : -1.0f;
    };
    CHECK(alpha(false, 1.0f, 0.95f) == 1.0f && std::fabs(FromHalf(v[0].uvscale[2])) == 3.0f, "others stay as they are");
    CHECK(alpha(true, 10.0f, 0.5f) == 1.0f && std::fabs(FromHalf(v[0].uvscale[2])) == 2.5f, "limit of the size");
    CHECK(std::fabs(alpha(true, 1.625f, 0.5f) - 0.5f) < 1.0e-3f, "half gone 1.6 m from the camera");
    CHECK(std::fabs(alpha(true, 10.0f, 0.85f) - 0.5f) < 1.0e-3f, "half gone late in its life");
    CHECK(alpha(true, 1.2f, 0.5f) == -1.0f && alpha(true, 10.0f, 0.95f) == -1.0f, "nothing to draw");
}

void TestExhaustFlames()
{
    PipeRig top(43.5f);
    top.StepPipe(2);
    CHECK(top.fx->flameCount == 1u && top.fx->flames[0].topSpeed, "flame at top speed");
    CHECK(std::fabs(top.fx->flames[0].reach - 0.4f) < 0.01f && std::fabs(top.fx->flames[0].length - 0.5f) < 0.01f, "full size");
    std::vector<SpecialEffectsVertex> v(kMaxEffectQuads * 4u);
    CHECK(PackEffectParticles(*top.fx, top.frame.eye, {0.0f, 0.0f, 1.0f}, v.data()) == 3u, "three quads");
    for (int i = 0; i < 12; ++i)
    {
        const SpecialEffectsVertex& o = v[static_cast<size_t>(i)];
        CHECK(o.uvscale[2] == 0u && o.uvscale[3] == 0u && FromHalf(o.uvscale[0]) >= 0.75f && FromHalf(o.uvscale[1]) >= 0.75f,
              "stands in the world");
        const float dx = o.positionRotation[0] - 0.3f, dy = o.positionRotation[1] - 1.0f,
                    dz = o.positionRotation[2] - (top.state.retail.position[2] - 1.5f);
        CHECK(std::sqrt(dx * dx + dy * dy + dz * dz) < 0.75f, "at the pipe");
    }
    for (RetailWheelState& w : top.state.retail.wheels)
        w.shownCompression = 0.0f;
    top.StepPipe();
    CHECK(top.fx->flameCount == 0u, "none in the air");

    // Backfire: throttle closed, engine slows down quickly from high speed
    PipeRig shut(20.0f);
    shut.state.retail.displayRpm = 6500.0f;
    shut.StepPipe(30);
    CHECK(shut.fx->flameCount == 0u, "steady engine");
    shut.state.retail.displayRpm = 6400.0f;
    shut.StepPipe();
    CHECK(shut.fx->flameCount == 1u && !shut.fx->flames[0].topSpeed, "backfire");
    shut.StepPipe(30);
    CHECK(shut.fx->flameCount == 0u, "gone after half a second");
    shut.state.retail.throttle = 1.0f;
    shut.state.retail.displayRpm = 6300.0f;
    shut.StepPipe();
    CHECK(shut.fx->flameCount == 0u, "not with the throttle open");
}

int main()
{
    CHECK(std::fabs(EvalEffectCurve(EffectCurve::Bell, 0.2638f) - 1.0f) < 1.0e-3f, "top of the bell");
    TestSurfaces();
    TestWater();
    TestSlip();
    TestPlayerDust();
    TestComputerVehicle();
    TestPerformanceLimits();
    TestTrails();
    TestTrailHeap();
    TestExhaustSmoke();
    TestDrawnAhead();
    TestFading();
    TestExhaustFlames();
    std::printf("vehicle_effects_test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
