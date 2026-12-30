// Host test of the Particles_Z parser (world_scene.h) and simulation (world_particles.h), synthetic data only.
// Expected values are worked out by hand from the rules in world_particles.h.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include <vector>

#include "fuelgx/formats.h"
#include "fuelgx/retail_decals.h"
#include "fuelgx/smoke_tone.h"
#include "fuelgx/weather_wind.h"
#include "fuelgx/world_particles.h"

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
static float Length3(const Vec3f& v) { return sqrtf(v.x * v.x + v.y * v.y + v.z * v.z); }
static bool Near(float a, float b, float eps = 1e-3f) { return fabsf(a - b) < eps; }

// The fit of ToneSmoke by trying thirteen alphas, with twice the error for what comes out too bright: slow, to compare with.
static TonedSmoke SearchedSmoke(const Vec3f& lit, float alpha, float layers)
{
    const float brightest = fmaxf(lit.x, fmaxf(lit.y, lit.z));
    if (!(brightest > 1.0f) || !(alpha > 0.0f) || alpha >= 1.0f)
        return {lit, alpha};
    layers = fmaxf(layers, 1.0f);
    const float x[3] = {lit.x, lit.y, lit.z}, seen[3] = {0.3f, 0.59f, 0.11f};
    const float pile = 1.0f - powf(1.0f - alpha, layers);
    float back[kSmokeBacks], wanted[3][kSmokeBacks];
    for (int b = 0; b < kSmokeBacks; ++b)
    {
        back[b] = DisplayCurve(kSmokeBack[b]);
        for (int c = 0; c < 3; ++c)
            wanted[c][b] = DisplayCurve(pile * x[c] + (1.0f - pile) * kSmokeBack[b]);
    }
    constexpr int kSteps = 12;
    float leastError = INFINITY, bestPile = pile, best[3] = {1.0f, 1.0f, 1.0f};
    for (int n = 0; n <= kSteps; ++n)
    {
        const float a = pile + (1.0f - pile) * static_cast<float>(n) / static_cast<float>(kSteps);
        float error = 0.0f, shown[3];
        for (int c = 0; c < 3; ++c)
        {
            float sum = 0.0f, weights = 0.0f;
            for (int b = 0; b < kSmokeBacks; ++b)
            {
                sum += kSmokeBackWeight[b] * (wanted[c][b] - (1.0f - a) * back[b]);
                weights += kSmokeBackWeight[b];
            }
            shown[c] = fminf(fmaxf(sum / (weights * a), 0.0f), 1.0f);
            for (int b = 0; b < kSmokeBacks; ++b)
            {
                const float off = a * shown[c] + (1.0f - a) * back[b] - wanted[c][b];
                error += seen[c] * kSmokeBackWeight[b] * off * off * (off > 0.0f ? 2.0f : 1.0f);
            }
        }
        if (error < leastError)
        {
            leastError = error;
            bestPile = a;
            for (int c = 0; c < 3; ++c)
                best[c] = shown[c];
        }
    }
    const float in = fminf(4.0f * (brightest - 1.0f), 1.0f);
    float t[3];
    for (int c = 0; c < 3; ++c)
        t[c] = fminf(x[c], 1.0f) + in * (InverseDisplayCurve(best[c]) - fminf(x[c], 1.0f));
    const float each = 1.0f - powf(1.0f - fminf(bestPile, 0.98f), 1.0f / layers);
    return {{t[0], t[1], t[2]}, alpha + in * (fmaxf(each, alpha) - alpha)};
}

struct Writer
{
    std::vector<uint8_t> bytes;
    void raw(const void* p, size_t n)
    {
        const uint8_t* b = static_cast<const uint8_t*>(p);
        bytes.insert(bytes.end(), b, b + n);
    }
    void u16(uint16_t v) { raw(&v, 2u); }
    void u32(uint32_t v) { raw(&v, 4u); }
    void f32(float v) { raw(&v, 4u); }
    void track(uint8_t type, uint32_t components, std::vector<float> values)
    {
        const uint8_t t[2] = {type, 0u};
        raw(t, 2u);
        u32(static_cast<uint32_t>(values.size() / (components + 1u)));
        for (float v : values)
            f32(v);
    }
};

// One emitter: 10 particles/s, straight up at 2 m/s, 2 s life, 4 m wide, alpha 1 -> 0 over the life.
static std::vector<uint8_t> EmitterBody()
{
    Writer w;
    w.u32(1u);
    w.u16(100u);
    w.u16(10u);
    const float fixed[17] = {5.0f, 2.0f, 0.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 2.0f, 4.0f, 3.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    w.raw(fixed, sizeof(fixed)); // +0x04 duration .. +0x44
    w.u32(kParticleLoop);        // +0x48
    w.track(2u, 2u, {0.0f, 1.0f, 1.0f});
    w.track(2u, 4u, {0.0f, 1.0f, 1.0f, 1.0f, 1.0f});
    w.track(2u, 4u, {0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.0f});
    w.track(2u, 1u, {0.0f, 1.0f});
    w.track(2u, 3u, {0.0f, 0.5f, 1.0f, 1.0f});
    w.track(2u, 3u, {0.0f, 1.0f, 0.5f, 1.0f});
    w.track(2u, 1u, {0.0f, 1.0f});
    w.u32(0xABCDu);
    w.u32(0u);   // boxes
    w.f32(0.0f);
    w.u16(100u);
    return w.bytes;
}

static void TestParser()
{
    const std::vector<uint8_t> body = EmitterBody();
    ParticlesDef def;
    CHECK(ParseParticlesPayload(body.data(), body.size(), &def));
    CHECK(def.emitters.size() == 1u);
    if (def.emitters.size() != 1u)
        return;
    const ParticleEmitterDef& e = def.emitters[0];
    CHECK(e.maxCount == 100 && e.rate == 10 && e.flags == kParticleLoop && e.materialLinkId == 0xABCDu);
    CHECK(Near(e.duration, 5.0f) && Near(e.speed, 2.0f) && Near(e.rotationSpeed, 0.5f));
    CHECK(Near(e.life, 2.0f) && Near(e.scaleX, 4.0f) && Near(e.scaleY, 3.0f));
    CHECK(e.lifeTrack.keys.size() == 2u && !e.lifeTrack.stepped);
    ParticlesDef broken;
    for (size_t cut = 0u; cut < body.size(); ++cut)
        CHECK(!ParseParticlesPayload(body.data(), cut, &broken));
}

static void TestTrack()
{
    ParticleTrack t;
    float v = 0.0f;
    SampleParticleTrack(t, 0.5f, &v, 1u);
    CHECK(Near(v, 1.0f)); // no keys: neutral factor
    t.keys.resize(2u);
    t.keys[0].time = 0.25f;
    t.keys[0].value[0] = 2.0f;
    t.keys[1].time = 0.75f;
    t.keys[1].value[0] = 4.0f;
    const float in[4] = {0.0f, 0.25f, 0.5f, 1.0f};
    const float linear[4] = {2.0f, 2.0f, 3.0f, 4.0f};
    const float stepped[4] = {2.0f, 2.0f, 2.0f, 4.0f};
    for (int i = 0; i < 4; ++i)
    {
        t.stepped = false;
        SampleParticleTrack(t, in[i], &v, 1u);
        CHECK(Near(v, linear[i]));
        t.stepped = true;
        SampleParticleTrack(t, in[i], &v, 1u);
        CHECK(Near(v, stepped[i]));
    }
}

static void TestSimulation()
{
    const std::vector<uint8_t> body = EmitterBody();
    ParticlesDef def;
    if (!ParseParticlesPayload(body.data(), body.size(), &def))
        return;
    WorldParticleInstance inst;
    inst.def = &def;
    inst.world.m[0] = inst.world.m[5] = inst.world.m[10] = inst.world.m[15] = 1.0f;
    inst.world.m[12] = 100.0f;
    inst.world.m[13] = 50.0f;
    for (int i = 0; i < 600; ++i)
        StepWorldParticles(&inst, 1.0f / 60.0f);
    // Steady state: rate * life = 20 particles.
    CHECK(inst.live >= 18u && inst.live <= 21u);
    const std::vector<WorldParticle>& ps = inst.emitters[0].particles;
    for (const WorldParticle& p : ps)
    {
        const ParticleQuad q = EvaluateParticle(inst, def.emitters[0], p);
        CHECK(Near(q.center.x, 100.0f) && Near(q.center.y, 50.0f + 2.0f * p.age, 0.1f));
        CHECK(Near(q.color[3], 1.0f - p.age / 2.0f, 0.02f));
        CHECK(Near(q.color[0], 0.5f) && Near(q.color[1], 0.5f) && Near(q.color[2], 1.0f));
        CHECK(Near(q.scaleX, 4.0f) && Near(q.scaleY, 3.0f));
        CHECK(q.center.y >= inst.boundsMin.y && q.center.y <= inst.boundsMax.y);
    }

    // Without the loop flag the effect ends after the duration and one life.
    def.emitters[0].flags = 0u;
    for (int i = 0; i < 600; ++i)
        StepWorldParticles(&inst, 1.0f / 60.0f);
    CHECK(inst.live == 0u && inst.emitters[0].finished);

    // The burst puts out one second worth of particles in the first step; the maximum count is kept.
    def.emitters[0].flags = kParticleBurst;
    WorldParticleInstance burst = inst;
    burst.emitters.clear();
    StepWorldParticles(&burst, 1.0f / 60.0f);
    CHECK(burst.live == 10u);
    def.emitters[0].maxCount = 6;
    burst.emitters.clear();
    StepWorldParticles(&burst, 1.0f / 60.0f);
    CHECK(burst.live == 6u);

    // Local space follows the node.
    def.emitters[0].flags = kParticleBurst | kParticleLocalSpace;
    burst.emitters.clear();
    StepWorldParticles(&burst, 1.0f / 60.0f);
    burst.world.m[12] = 300.0f;
    CHECK(Near(EvaluateParticle(burst, def.emitters[0], burst.emitters[0].particles[0]).center.x, 300.0f));
}

// Effects out of sight stand still and are complete again before they can be seen.
static void TestSleep()
{
    const std::vector<uint8_t> body = EmitterBody();
    ParticlesDef def; // 20 particles at the same time
    if (!ParseParticlesPayload(body.data(), body.size(), &def))
        return;
    const float dt = 1.0f / 30.0f, sight = 80.0f;
    auto fresh = [&](float x) {
        WorldParticleInstance i;
        i.def = &def;
        i.world.m[0] = i.world.m[5] = i.world.m[10] = i.world.m[15] = 1.0f;
        i.world.m[12] = x;
        i.random = 7u;
        i.behind = kParticleMostBehind;
        return i;
    };
    const Vec3f eye = {0.0f, 0.0f, 0.0f};

    // Far away: no step, and no more than the most is owed.
    WorldParticleInstance far = fresh(300.0f);
    int left = kParticleCatchUps;
    for (int i = 0; i < 1000; ++i)
        CHECK(StepWorldParticlesInSight(&far, dt, eye, sight, &left) == 0u);
    CHECK(far.live == 0u && left == kParticleCatchUps && Near(far.behind, kParticleMostBehind));

    // Driving up at 60 m/s: spread over the pictures, complete before the distance of the draw.
    uint32_t most = 0u;
    float completeAt = 0.0f;
    for (float x = 300.0f; x > 0.0f; x -= 2.0f)
    {
        far.world.m[12] = x;
        left = kParticleCatchUps;
        most = std::max(most, StepWorldParticlesInSight(&far, dt, eye, sight, &left));
        if (far.behind == 0.0f && completeAt == 0.0f)
            completeAt = x;
        CHECK(x >= sight || far.live >= 18u);
    }
    CHECK(most <= static_cast<uint32_t>(kParticleCatchUps) + 1u && completeAt > sight + kParticleSeenMargin);

    // Teleport, race restart: an effect that slept, or a new one after a sector change, is complete in the same picture,
    // also when others have used up the steps.
    WorldParticleInstance slept = fresh(20.0f);
    left = 0;
    CHECK(StepWorldParticlesInSight(&slept, dt, eye, sight, &left) > 1u && slept.live >= 18u && slept.behind == 0.0f);
    const uint32_t steady = slept.live;
    left = kParticleCatchUps;
    for (int i = 0; i < 300; ++i) // away for ten seconds ...
        StepWorldParticlesInSight(&slept, dt, {5000.0f, 0.0f, 0.0f}, sight, &left);
    CHECK(slept.live == steady && slept.behind > 9.0f);
    left = 0;
    StepWorldParticlesInSight(&slept, dt, eye, sight, &left); // ... and back
    CHECK(slept.behind == 0.0f && slept.live + 2u >= steady && slept.live <= steady + 2u);

    // Behind the camera: fewer steps, the same smoke, and up to date in the picture that shows it again.
    {
        WorldParticleInstance shown = fresh(20.0f), hidden = fresh(20.0f);
        uint32_t steps = 0u, together = 0u;
        for (int i = 0; i < 300; ++i)
        {
            left = kParticleCatchUps;
            StepWorldParticlesInSight(&shown, dt, eye, 0.0f, &left);
            const uint32_t made = StepWorldParticlesInSight(&hidden, dt, eye, 0.0f, &left, i < 10);
            if (i >= 10)
                steps += made, together = std::max(together, made);
            CHECK(hidden.behind < kParticleUnseenStep);
        }
        CHECK(together == 1u && steps < 300u / 3u && steps > 300u / 8u);
        CHECK(hidden.live + 2u >= shown.live && hidden.live <= shown.live + 2u);
        CHECK(fabsf(hidden.boundsMax.y - shown.boundsMax.y) < 0.25f * (shown.boundsMax.y - shown.boundsMin.y) + 0.5f);
        StepWorldParticlesInSight(&hidden, dt, eye, 0.0f, &left, true);
        CHECK(hidden.behind == 0.0f);
        // The view decides with a margin; a new effect counts as seen.
        WorldCullView view = {};
        view.planes[0] = {1.0f, 0.0f, 0.0f, 0.0f}; // x >= 0
        for (int p = 1; p < 4; ++p)
            view.planes[p] = {0.0f, 0.0f, 0.0f, 1.0f};
        WorldParticleInstance at = fresh(0.0f);
        CHECK(WorldParticlesNearView(at, view));
        at.live = 1u;
        at.boundsMin = {-12.0f, 0.0f, 0.0f};
        at.boundsMax = {-10.0f, 2.0f, 2.0f};
        CHECK(!WorldParticlesNearView(at, view));
        at.boundsMin.x = -6.0f;
        at.boundsMax.x = -4.0f;
        CHECK(WorldParticlesNearView(at, view)); // 4 m beside it
    }

    // In sight, and with the switch off, it goes exactly like StepWorldParticles.
    for (const float s : {sight, 0.0f})
    {
        WorldParticleInstance a = fresh(s > 0.0f ? 30.0f : 3000.0f), b = a;
        a.behind = b.behind = 0.0f;
        for (int i = 0; i < 90; ++i)
        {
            CHECK(StepWorldParticlesInSight(&a, dt, eye, s, &left) == 1u);
            StepWorldParticles(&b, dt);
        }
        CHECK(a.live == b.live && a.live > 0u && a.random == b.random && Near(a.boundsMax.x, b.boundsMax.x));
    }
}

int main()
{
    TestParser();
    TestTrack();
    TestSimulation();
    TestSleep();
    CHECK(!MaterialIsDrawn(kMaterialNotDrawn) && !MaterialIsDrawn(0x80A0u) && MaterialIsDrawn(0u) && MaterialIsDrawn(0x9020u));
    // WorldParticleBudget: 100% keeps exact count and size, 0% disables, intermediate scales count and size.
    float qs = -1.0f;
    CHECK(WorldParticleBudget(40u, 100, &qs) == 40u && Near(qs, 1.0f));
    CHECK(WorldParticleBudget(40u, 150, &qs) == 40u && Near(qs, 1.0f));
    CHECK(WorldParticleBudget(40u, 50, &qs) == 20u && Near(qs, 0.75f));
    CHECK(WorldParticleBudget(40u, 25, &qs) == 10u && Near(qs, 0.625f));
    CHECK(WorldParticleBudget(1u, 1, &qs) == 1u && Near(qs, 0.505f));
    CHECK(WorldParticleBudget(40u, 0, &qs) == 0u && Near(qs, 0.0f));
    CHECK(WorldParticleBudget(40u, -5, &qs) == 0u && Near(qs, 0.0f));
    CHECK(WorldParticleBudget(0u, 100, &qs) == 0u && Near(qs, 0.0f));
    // SharePlaces: everything up to the limit, beyond it the largest in whatever order they come.
    {
        const auto size = [](uint32_t i) { return 0.001f * static_cast<float>(1u + i * 37u % 100u); };
        ParticlePlace places[100];
        std::vector<ParticleClaim> claims;
        for (uint32_t i = 0u; i < kMaxParticleDraws; ++i)
            claims.push_back({&places[i], 0.01f, 1u, 9u});
        SharePlaces(&claims, 1u);
        for (uint32_t i = 0u; i < kMaxParticleDraws; ++i)
            CHECK(places[i].share == 1.0f); // the first picture is complete at once
        for (uint32_t frame = 2u; frame < 40u; ++frame)
        {
            claims.clear();
            for (uint32_t i = 0u; i < 100u; ++i)
                claims.push_back({&places[i], size(i), 1u, 4u});
            SharePlaces(&claims, frame);
        }
        for (uint32_t i = 0u; i < 100u; ++i)
            CHECK(size(i) > 0.075f ? places[i].share == 1.0f : size(i) > 0.035f || places[i].share == 0.0f);
        for (uint32_t frame = 40u; frame < 60u; ++frame) // fewer again: all are there
        {
            claims.resize(kMaxParticleDraws);
            SharePlaces(&claims, frame);
        }
        for (const ParticleClaim& c : claims)
            CHECK(c.place->share == 1.0f);
    }
    // A drive through 400 effects at 100 km/h, 30 frames a second, while the camera turns to and fro: none of those that stay in
    // view gets much stronger or weaker from one frame to the next, and there is always room for all that are drawn.
    {
        ParticlePlace places[400];
        std::vector<float> before(400u, -1.0f);
        std::vector<ParticleClaim> claims;
        float worst = 0.0f;
        uint32_t mostDraws = 0u, mostQuads = 0u, mostInView = 0u, changes = 0u;
        for (uint32_t frame = 1u; frame < 3600u; ++frame)
        {
            const float z = static_cast<float>(frame) * 27.8f / 30.0f, turn = 1.2f * sinf(static_cast<float>(frame) * 0.05f);
            claims.clear();
            for (uint32_t i = 0u; i < 400u; ++i)
            {
                const float dx = static_cast<float>(i * 53u % 400u) - 200.0f, dz = static_cast<float>(i) * 8.0f - z;
                const float distance = sqrtf(dx * dx + dz * dz);
                if (distance < 600.0f && fabsf(atan2f(dx, dz) - turn) < 0.6f)
                    claims.push_back({&places[i], (2.0f + static_cast<float>(i % 7u)) / distance, 1u + i % 3u, 4u + i % 5u * 4u});
            }
            SharePlaces(&claims, frame);
            uint32_t draws = 0u, quads = 0u;
            std::vector<float> now(400u, -1.0f);
            for (const ParticleClaim& c : claims)
            {
                const size_t i = static_cast<size_t>(c.place - places);
                now[i] = c.place->share;
                draws += now[i] > 0.0f ? c.draws : 0u;
                quads += now[i] > 0.0f ? c.quads : 0u;
                if (before[i] >= 0.0f)
                {
                    worst = fmaxf(worst, fabsf(now[i] - before[i]));
                    changes += now[i] != before[i] ? 1u : 0u;
                }
            }
            before.swap(now);
            mostDraws = draws > mostDraws ? draws : mostDraws;
            mostQuads = quads > mostQuads ? quads : mostQuads;
            mostInView = claims.size() > mostInView ? static_cast<uint32_t>(claims.size()) : mostInView;
        }
        printf("  effects at the limit: %u in view, largest change of opacity in a frame %.3f, %u changes, %u draws, %u quads\n",
               mostInView, worst, changes, mostDraws, mostQuads);
        CHECK(worst <= kParticlePlaceStep && changes > 0u);
        CHECK(mostDraws <= kParticleDrawSlots && mostQuads <= kMaxParticleQuads && mostInView > kMaxParticleDraws);
    }
    // MergeParticles: nothing changes up to the limit; beyond it the new quads cover and hide as much as the old ones.
    ParticleMerge merge = MergeParticles(12u, 12u);
    CHECK(merge.kept == 12u && Near(merge.scale, 1.0f) && Near(merge.Alpha(0.3f), 0.3f));
    merge = MergeParticles(12u, UINT32_MAX);
    CHECK(merge.kept == 12u && Near(merge.layers, 1.0f));
    CHECK(MergeParticles(0u, 4u).kept == 0u && MergeParticles(5u, 0u).kept == 0u);
    merge = MergeParticles(15u, 10u); // larger is enough
    CHECK(merge.kept == 10u && Near(merge.scale * merge.scale, 1.5f) && Near(merge.Alpha(0.3f), 0.3f));
    merge = MergeParticles(40u, 4u); // 10 to 1: 1.35 times as large, the rest by opacity
    CHECK(merge.kept == 4u && Near(merge.scale, 1.35f) && Near(merge.layers, 10.0f / (1.35f * 1.35f)));
    CHECK(Near(merge.Alpha(0.1f), 1.0f - powf(0.9f, merge.layers)) && Near(merge.Alpha(0.0f), 0.0f) && Near(merge.Alpha(1.0f), 1.0f));
    // WorldParticleDistanceFade: disabled at <= 0, 1 up to 75%, linear fade to 0 at maxDist.
    CHECK(Near(WorldParticleDistanceFade(500.0f, 0.0f), 1.0f));
    CHECK(Near(WorldParticleDistanceFade(150.0f, 200.0f), 1.0f));
    CHECK(Near(WorldParticleDistanceFade(175.0f, 200.0f), 0.5f));
    CHECK(Near(WorldParticleDistanceFade(200.0f, 200.0f), 0.0f));
    CHECK(Near(WorldParticleDistanceFade(300.0f, 200.0f), 0.0f));
    // RotShapeQuadLimit: 0 = all quads, 1 = 1 per set, >= 2 = none.
    CHECK(RotShapeQuadLimit(4u, 0) == 4u && RotShapeQuadLimit(4u, -1) == 4u);
    CHECK(RotShapeQuadLimit(4u, 1) == 1u && RotShapeQuadLimit(0u, 1) == 0u);
    CHECK(RotShapeQuadLimit(4u, 2) == 0u && RotShapeQuadLimit(4u, 3) == 0u);
    // ParticleLayers: quads behind each other along the view count, those beside it do not.
    ParticleQuad pile[4] = {};
    for (int i = 0; i < 4; ++i)
    {
        pile[i].scaleX = pile[i].scaleY = 2.0f;
        pile[i].center = {0.0f, 0.0f, 3.0f * static_cast<float>(i)};
    }
    CHECK(Near(ParticleLayers(pile, 4u, {0.0f, 0.0f, 1.0f}, 1.0f), 4.0f));
    CHECK(Near(ParticleLayers(pile, 4u, {1.0f, 0.0f, 0.0f}, 1.0f), 1.0f));
    CHECK(Near(ParticleLayers(pile, 0u, {1.0f, 0.0f, 0.0f}, 1.0f), 1.0f));
    // ToneSmoke: smoke no brighter than white stays as it is; brighter smoke, blended after the curve, comes close to what the
    // original blends before it, for one quad and for a pile of them.
    CHECK(Near(InverseDisplayCurve(DisplayCurve(0.4f)), 0.4f) && Near(InverseDisplayCurve(1.0f), 1.0f));
    TonedSmoke toned = ToneSmoke({0.9f, 0.5f, 0.2f}, 0.2f, 10.0f);
    CHECK(Near(toned.colour.x, 0.9f) && Near(toned.colour.z, 0.2f) && Near(toned.alpha, 0.2f));
    const float lit[3] = {4.0f, 1.6f, 1.2f};
    for (int layers = 1; layers <= 20; layers += 19)
        for (int b = 0; b < kSmokeBacks; ++b)
        {
            const float alpha = layers == 1 ? 0.3f : 0.03f;
            toned = ToneSmoke({lit[0], lit[1], lit[2]}, alpha, static_cast<float>(layers));
            CHECK(toned.alpha >= alpha && toned.alpha < 1.0f);
            const float colour[3] = {toned.colour.x, toned.colour.y, toned.colour.z};
            const float weight[3] = {0.3f, 0.59f, 0.11f};
            float offNew = 0.0f, offOld = 0.0f;
            for (int c = 0; c < 3; ++c)
            {
                float hdr = kSmokeBack[b], shown = DisplayCurve(kSmokeBack[b]), old = shown;
                for (int n = 0; n < layers; ++n)
                {
                    hdr += alpha * (lit[c] - hdr);
                    shown += toned.alpha * (DisplayCurve(colour[c]) - shown);
                    old += alpha * (DisplayCurve(lit[c]) - old);
                }
                offNew += weight[c] * fabsf(shown - DisplayCurve(hdr));
                offOld += weight[c] * fabsf(old - DisplayCurve(hdr));
            }
            // Before the bright sky (the last one) everything is white either way; there it may only lose a little.
            CHECK(b == kSmokeBacks - 1 ? offNew < 0.05f : offNew < offOld && offNew < 0.12f);
        }
    // The closed form against the search, as a pile over the backgrounds of the fit
    float largest = 0.0f, sum = 0.0f;
    uint32_t seed = 1u, compared = 0u;
    const auto between = [&](float a, float b) {
        seed = seed * 1664525u + 1013904223u;
        return a + (b - a) * static_cast<float>(seed >> 16) / 65535.0f;
    };
    for (int i = 0; i < 5000; ++i)
    {
        const float red = between(1.0f, 6.0f), alpha = between(0.004f, 0.4f);
        const Vec3f light = {red, red * between(0.15f, 1.0f), red * between(0.05f, 0.9f)};
        const int layers = 1 + static_cast<int>(between(0.0f, 19.99f));
        const TonedSmoke fits[2] = {ToneSmoke(light, alpha, static_cast<float>(layers)), SearchedSmoke(light, alpha, static_cast<float>(layers))};
        for (int b = 0; b < kSmokeBacks; ++b)
            for (int c = 0; c < 3; ++c)
            {
                float shown[2];
                for (int k = 0; k < 2; ++k)
                {
                    const float colour[3] = {fits[k].colour.x, fits[k].colour.y, fits[k].colour.z};
                    const float through = powf(1.0f - fits[k].alpha, static_cast<float>(layers));
                    shown[k] = through * DisplayCurve(kSmokeBack[b]) + (1.0f - through) * DisplayCurve(colour[c]);
                }
                largest = fmaxf(largest, fabsf(shown[0] - shown[1]));
                sum += fabsf(shown[0] - shown[1]);
                ++compared;
            }
    }
    printf("  ToneSmoke against the search: mean %.4f, largest %.3f of 1\n", sum / static_cast<float>(compared), largest);
    CHECK(largest < 0.1f && sum < 0.005f * static_cast<float>(compared));
    // GlowGain: a dim pile over the usual background shows what adding before the curve gives, a bright one stays as it was; never
    // below 1, and the light of a brighter pile never comes out weaker.
    CHECK(Near(GlowGain(0.0f), GlowGain(0.0002f), 2e-3f) && GlowGain(0.0f) > 2.5f && Near(GlowGain(3.0f), 1.0f));
    float light = 0.0f;
    for (float pile = 0.02f; pile < 4.0f; pile += 0.02f)
    {
        const float gained = GlowGain(pile), added = kGlowShaderShare * pile * gained;
        CHECK(gained >= 1.0f && added >= light - 1e-5f);
        light = added;
        if (gained > 1.0f)
            CHECK(Near(added, DisplayCurve(kGlowBack + pile) - DisplayCurve(kGlowBack), 1e-3f));
    }
    // ScreenSmoke: a pile of quads over the background with BlendMode::Smoke, against blending before the curve. Better than one alpha
    // for smoke brighter than white, and with `full` 0 near plain alpha blending, so that nothing jumps where it sets in.
    const auto inRange = [](float v) { return fminf(fmaxf(v, 0.0f), 1.0f); };
    const Vec3f skies[3] = {{0.6f, 0.65f, 0.7f}, {0.95f, 0.7f, 0.15f}, {0.3f, 0.35f, 0.4f}};
    const Vec3f lights[3] = {{3.8f, 2.2f, 0.9f}, {1.6f, 0.8f, 0.25f}, {2.0f, 1.3f, 0.7f}};
    for (int k = 0; k < 3; ++k)
    {
        const SmokeBehind behind(skies[k]);
        const float sky[3] = {skies[k].x, skies[k].y, skies[k].z};
        float offNew = 0.0f, offOld = 0.0f, offPlain = 0.0f;
        int parts = 0;
        for (float alpha : {0.03f, 0.1f, 0.3f})
            for (int layers : {1, 6, 14})
            {
                const Vec3f& x = lights[k];
                const float light3[3] = {x.x, x.y, x.z};
                const ScreenedSmoke s = ScreenSmoke(x, alpha, static_cast<float>(layers), behind, 1.0f);
                const ScreenedSmoke p = ScreenSmoke(x, alpha, static_cast<float>(layers), behind, 0.0f);
                const TonedSmoke t = ToneSmoke(x, alpha, static_cast<float>(layers));
                CHECK(s.cover >= 0.0f && s.cover <= 1.0f && PackSmokeCover(s.cover, alpha) < 0.5f);
                const float screened[3] = {s.light.x, s.light.y, s.light.z}, plain[3] = {p.light.x, p.light.y, p.light.z};
                const float one[3] = {t.colour.x, t.colour.y, t.colour.z};
                for (int c = 0; c < 3; ++c)
                    for (float share : {0.05f, 0.3f, 1.0f})
                    {
                        CHECK(screened[c] >= 0.0f && screened[c] <= 1.0f);
                        float hdr = share * sky[c], a = DisplayCurve(hdr), b = a, d = a, e = a;
                        for (int n = 0; n < layers; ++n)
                        {
                            hdr += alpha * (light3[c] - hdr);
                            a = inRange(screened[c] * (1.0f - a) + a * (1.0f - s.cover));
                            b += t.alpha * (DisplayCurve(one[c]) - b);
                            d = inRange(plain[c] * (1.0f - d) + d * (1.0f - p.cover));
                            e += alpha * (DisplayCurve(light3[c]) - e);
                        }
                        offNew += fabsf(a - DisplayCurve(hdr));
                        offOld += fabsf(b - DisplayCurve(hdr));
                        offPlain += fabsf(d - e);
                        ++parts;
                    }
            }
        printf("  ScreenSmoke, light %d: mean error %.3f (ToneSmoke %.3f), beside plain blending %.3f\n", k, offNew / parts, offOld / parts,
               offPlain / parts);
        CHECK(offNew < 0.75f * offOld && offNew < 0.05f * parts && offPlain < 0.06f * parts);
    }
    // FitVehicleSmoke: what fits stays; of too much the largest puffs go first, the rest stays within the pixels, and nothing jumps.
    {
        float few[3] = {1000.0f, 2000.0f, 3000.0f}, area = 0.0f, layers = 0.0f;
        CHECK(FitVehicleSmoke(few, 3u, 90000.0f, &area, &layers) == 1.0f && layers == 1.0f && Near(area, 6000.0f, 1.0f) && few[0] == 1.0f && few[2] == 1.0f);
        float before[12] = {}, areaBefore = 0.0f;
        for (int step = 0; step < 400; ++step) // the camera comes nearer
        {
            float puffs[12];
            for (int i = 0; i < 12; ++i)
                puffs[i] = 1500.0f * static_cast<float>(1 + i) * powf(1.01f, static_cast<float>(step));
            const float shrink = FitVehicleSmoke(puffs, 12u, 90000.0f, &area, &layers);
            CHECK(shrink >= 0.85f && layers >= 1.0f && layers <= 3.0f && shrink <= 1.0f && area <= 90100.0f && area > (step ? 0.8f * areaBefore : 0.0f));
            for (int i = 0; i < 12; ++i)
            {
                CHECK(puffs[i] >= 0.0f && puffs[i] <= 1.0f && (i == 0 || puffs[i] <= puffs[i - 1]));
                CHECK(step == 0 || fabsf(puffs[i] - before[i]) < 0.15f);
                before[i] = puffs[i];
            }
            areaBefore = area;
        }
    }
    // Dark smoke in front of a sky brighter than white (the evening sky): with `bright` nearer to blending before the curve than plain
    // blending after it, both over the sky and over the ground, and it keeps the colour of the sky.
    {
        const float sky[3] = {2.6f, 2.1f, 1.1f}, dark[3] = {0.10f, 0.10f, 0.12f};
        const SmokeBehind behind({sky[0], sky[1], sky[2]}, true);
        float offNew = 0.0f, offPlain = 0.0f;
        for (float alpha : {0.05f, 0.15f, 0.3f})
            for (int layers : {1, 3, 8})
            {
                const ScreenedSmoke s = ScreenSmoke({dark[0], dark[1], dark[2]}, alpha, static_cast<float>(layers), behind, 1.0f);
                const float light[3] = {s.light.x, s.light.y, s.light.z};
                for (int c = 0; c < 3; ++c)
                    for (float back : {0.05f, 0.3f, sky[c]})
                    {
                        float hdr = back, a = DisplayCurve(back), b = a;
                        for (int n = 0; n < layers; ++n)
                        {
                            hdr += alpha * (dark[c] - hdr);
                            a = inRange(light[c] * (1.0f - a) + a * (1.0f - s.cover));
                            b += alpha * (DisplayCurve(dark[c]) - b);
                        }
                        offNew += fabsf(a - DisplayCurve(hdr));
                        offPlain += fabsf(b - DisplayCurve(hdr));
                    }
            }
        printf("  ScreenSmoke, dark smoke, bright sky: mean error %.3f (plain blending %.3f)\n", offNew / 81.0f, offPlain / 81.0f);
        CHECK(offNew < 0.75f * offPlain);
    }
    const ScreenedSmoke none = ScreenSmoke({2.0f, 1.0f, 0.5f}, 0.0f, 3.0f, SmokeBehind({0.5f, 0.5f, 0.5f}), 1.0f);
    CHECK(none.light.x == 0.0f && none.cover == 0.0f && PackSmokeCover(1.0f, 0.0f) == 0.0f);
    // GlowRate, ScreenGlow: quads that add up to `pile` show the curve of the sum over a dim background, and more light never shows less.
    for (float pile : {0.05f, 0.2f, 0.4f, 0.7f, 1.5f})
        for (int quads : {5, 20})
        {
            float shown = DisplayCurve(0.1f);
            for (int n = 0; n < quads; ++n)
                shown += ScreenGlow(pile / static_cast<float>(quads), GlowRate(pile)) * (1.0f - shown);
            CHECK(fabsf(shown - DisplayCurve(0.1f + pile)) < 0.02f);
        }
    for (float x = 0.0f, last = -1.0f; x < 12.0f; x += 0.05f)
    {
        const float now = ScreenGlow(x, 1.0f);
        CHECK(now > last || now == 1.0f);
        CHECK(now <= 1.0f && fabsf(now - (1.0f - expf(-x))) < 0.05f);
        last = now;
    }
    CHECK(SunThroughThinSmoke(0.7f, 0.23f) > 0.99f && SunThroughThinSmoke(1.0f, 0.23f) < 1.0f &&
          Near(SunThroughThinSmoke(0.4f, 0.75f), 0.6f) && Near(SunThroughThinSmoke(0.4f, 0.05f), 0.46f) &&
          SunThroughThinSmoke(0.0f, 0.2f) == 0.0f);
    {
        const Vec3f sky = {0.2f, 0.3f, 0.4f}, sun = {2.0f, 1.0f, 0.0f}, open = LightLeftInShade(sky, sun, 1.0f), dark = LightLeftInShade(sky, sun, 0.0f);
        CHECK(open.x == 1.0f && open.y == 1.0f && open.z == 1.0f && dark.z == 1.0f);
        CHECK(Near(dark.x * 2.2f, 0.4f) && Near(dark.y * 1.3f, 0.4f)); // the sky and a tenth of the sun
        const Vec3f none = LightLeftInShade({0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, 0.0f);
        CHECK(none.x == 1.0f);
    }
    {
        // The wind: the same direction at a corner from every side, no jump along a drive, also west of the middle of the world
        const Vec3f corner = wind::WayAt(-3000.0f, 2000.0f), west = wind::WayAt(-3000.5f, 2000.0f);
        CHECK(Near(corner.x, west.x, 0.01f) && Near(corner.z, west.z, 0.01f) && Near(Length3(corner), 1.0f));
        float jump = 0.0f, turned = 0.0f;
        Vec3f last = wind::WayAt(-9000.0f, 21000.0f - 2700.0f), first = last;
        for (float x = -9000.0f; x < 9000.0f; x += 1.0f)
        {
            const Vec3f w = wind::WayAt(x, 21000.0f + 0.3f * x);
            jump = fmaxf(jump, fabsf(w.x - last.x) + fabsf(w.z - last.z));
            turned = fmaxf(turned, fabsf(w.x - first.x) + fabsf(w.z - first.z));
            last = w;
        }
        CHECK(turned > 1.0f && jump < 0.03f);
        CHECK(fabsf(wind::CornerAngle(3, 7) - wind::CornerAngle(7, 3)) < 1e-6f && fabsf(wind::CornerAngle(-41, 12)) <= 3.1416f);
        // srand(1), rand() of Microsoft's library: 41
        CHECK(Near(wind::CornerAngle(1, 1), (2.0f * 0.041f - 1.0f) * 3.14159265f));

        wind::State s;
        int blowing = 0;
        float most = 0.0f, least = 1.0e9f;
        for (int i = 0; i < 60 * 600; ++i)
        {
            wind::Step(&s, {0.0f, 0.0f, 0.0f}, nullptr, 1.0f / 60.0f);
            blowing += s.gustSeconds > 0.0f;
            const float mps = Length3(wind::Now(s, 20.0f));
            most = fmaxf(most, mps), least = fminf(least, mps);
        }
        CHECK(blowing > 60 * 600 * 0.25f && blowing < 60 * 600 * 0.6f); // 3 s of every 7
        CHECK(most <= 27.001f && most > 26.0f && least < 12.0f);
        const Vec3f storm = {1500.0f, 0.0f, 0.0f};
        s = wind::State();
        wind::Step(&s, {0.0f, 0.0f, 0.0f}, &storm, 1.0f / 60.0f);
        s.gust = 1.0f;
        const Vec3f calm = wind::Now(s, 0.0f);
        CHECK(Near(calm.z, -1.35f) && Near(calm.x, 0.0f)); // a tenth of 13.5 m/s around it
        CHECK(Length3(wind::Now(wind::State(), 0.0f)) == 0.0f);

        // A light breeze leaves smoke alone, a storm lays it down and drives it
        CHECK(Length3(wind::Bend({1.5f, 0.0f, 0.0f}, 0.5f).push) == 0.0f && wind::Bend({1.5f, 0.0f, 0.0f}, 0.5f).faster == 1.0f);
        const wind::OnParticles bend = wind::Bend({0.0f, 0.0f, 27.0f}, 0.7f);
        CHECK(Near(bend.push.z, 14.0f) && Near(bend.faster, 1.0f + 14.0f / 9.0f));
        float faster = 1.0f;
        for (int i = 0; i < 120; ++i)
            faster = wind::Approach(faster, 2.0f, 1.0f / 60.0f);
        CHECK(faster > 1.99f && faster <= 2.0f);

        ParticlesDef smoke;
        smoke.emitters.resize(1);
        ParticleEmitterDef& e = smoke.emitters[0];
        e.maxCount = 100, e.rate = 20, e.duration = 10.0f, e.speed = 2.0f, e.life = 3.0f, e.scaleX = e.scaleY = 1.0f;
        for (const uint32_t flag : {0u, kParticleWind})
        {
            e.flags = flag | kParticleLoop;
            WorldParticleInstance it;
            it.def = &smoke;
            for (int k = 0; k < 4; ++k)
                it.world.m[k * 5] = 1.0f;
            SetWorldParticleWind({10.0f, 0.0f, 0.0f});
            for (int k = 0; k < 120; ++k)
                StepWorldParticles(&it, 1.0f / 60.0f);
            CHECK(!it.emitters[0].particles.empty() && (it.boundsMax.x > 2.0f) == (flag != 0u));
        }
        SetWorldParticleWind({0.0f, 0.0f, 0.0f});
    }
    { // ParticleInPicture: no quad with a point in the picture is left out, however it is turned, and most of the others are
        Mat4 camera = {};
        camera.m[0] = camera.m[5] = camera.m[10] = camera.m[15] = 1.0f; // looks along +z
        camera.m[12] = 500.0f, camera.m[13] = 40.0f, camera.m[14] = -900.0f;
        Mat4 projection = {};
        projection.m[0] = 1.2f, projection.m[5] = 1.2f * 960.0f / 544.0f, projection.m[10] = 1.0f, projection.m[11] = 1.0f, projection.m[14] = -0.1f;
        const WorldCullView view = MakeWorldCullView(camera, projection, 544.0f);
        uint32_t random = 7u;
        const auto any = [&](float lo, float hi) {
            random = random * 1664525u + 1013904223u;
            return lo + (hi - lo) * static_cast<float>(random >> 8) / 16777216.0f;
        };
        int shown = 0, wrong = 0, outside = 0, left = 0;
        for (int i = 0; i < 40000; ++i)
        {
            const Vec3f d = {any(-120.0f, 120.0f), any(-60.0f, 60.0f), any(-60.0f, 120.0f)};
            const float sx = any(0.1f, 15.0f), sy = any(0.1f, 15.0f), turn = any(-7.0f, 7.0f), c = cosf(turn), n = sinf(turn);
            bool in = false;
            for (int k = 0; k < 121; ++k)
            {
                const float u = (static_cast<float>(k % 11) / 10.0f - 0.5f) * sx, v = (static_cast<float>(k / 11) / 10.0f - 0.5f) * sy;
                in |= d.z > 0.1f && fabsf((d.x + u * c - v * n) * projection.m[0]) < d.z && fabsf((d.y + u * n + v * c) * projection.m[5]) < d.z;
            }
            const bool kept = ParticleInPicture(view, {500.0f + d.x, 40.0f + d.y, -900.0f + d.z}, sx, -sy);
            shown += in, outside += !in, wrong += in && !kept, left += !in && !kept;
        }
        printf("  ParticleInPicture: %d of %d quads show, %d of the others are left out\n", shown, shown + outside, left);
        CHECK(wrong == 0 && shown > 5000 && left > outside / 2);
    }
    printf("world_particles_test: %d checks, %d failures\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}
