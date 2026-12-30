// src/world_particles.cpp
//
// Simulation (portable) and draw (Vita) of the placed Particles_Z effects, see world_particles.h.
#include "fuelgx/world_particles.h"

#include <float.h>
#include <math.h>
#include <string.h>

#include <algorithm>

#include "fuelgx/smoke_tone.h"
#include "fuelgx/weather_wind.h"
#include "fuelgx/world_lod.h"

#ifdef __vita__
#include "bitmap_adapt.h"
#include "gxm_internal.h"
#include "fuelgx/far_shade.h"
#include "fuelgx/formats.h"
#include "fuelgx/gxm_buffers.h"
#include "fuelgx/gxm_engine.h"
#include "fuelgx/gxm_postfx.h"
#include "fuelgx/perf_probe.h"
#include "fuelgx/retail_light.h"
#include "fuelgx/retail_shadow.h"
#include "fuelgx/tunable.h"
#endif

namespace fuelgx
{

namespace
{

constexpr float kPi = 3.14159265f;
constexpr float kMinSwirl = 0.01f; // 0x0099614C
Vec3f g_wind = {0.0f, 0.0f, 0.0f};  // of the weather, m/s

// 0..1
float Random01(uint32_t* state)
{
    *state = *state * 1664525u + 1013904223u;
    return static_cast<float>(*state >> 8) * (1.0f / 16777216.0f);
}

float RandomSigned(uint32_t* state) { return 2.0f * Random01(state) - 1.0f; }

float Length(const Vec3f& v) { return sqrtf(v.x * v.x + v.y * v.y + v.z * v.z); }

Vec3f Normalize(const Vec3f& v, const Vec3f& fallback)
{
    const float len = Length(v);
    return (len > 1e-6f) ? Vec3f{v.x / len, v.y / len, v.z / len} : fallback;
}

Vec3f Cross(const Vec3f& a, const Vec3f& b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

Vec3f Rotate(const Vec3f& v, const Mat4& m)
{
    return {v.x * m.m[0] + v.y * m.m[4] + v.z * m.m[8], v.x * m.m[1] + v.y * m.m[5] + v.z * m.m[9],
            v.x * m.m[2] + v.y * m.m[6] + v.z * m.m[10]};
}

Vec3f Transform(const Vec3f& v, const Mat4& m)
{
    const Vec3f r = Rotate(v, m);
    return {r.x + m.m[12], r.y + m.m[13], r.z + m.m[14]};
}

// Birth position and unit direction in node space. `wider`: the wind widens the cone.
void EmissionShape(const ParticleEmitterDef& def, float wider, uint32_t* random, Vec3f* pos, Vec3f* dir)
{
    *pos = {0.0f, 0.0f, 0.0f};
    if ((def.flags & kParticleFromBox) != 0u)
    {
        pos->x = def.shape[2] * RandomSigned(random);
        pos->z = def.shape[0] * RandomSigned(random);
        *dir = {0.0f, 1.0f, 0.0f};
    }
    else if ((def.flags & kParticleFromDisc) != 0u)
    {
        const float angle = kPi * RandomSigned(random);
        const float r = RandomSigned(random);
        pos->x = def.shape[0] * r * cosf(angle);
        pos->z = def.shape[0] * r * sinf(angle);
        *dir = Normalize({r * cosf(angle) * def.shape[2] - pos->x, def.shape[1], r * sinf(angle) * def.shape[2] - pos->z},
                         {0.0f, 1.0f, 0.0f});
    }
    else
    {
        const float tilt = def.shape[0] + RandomSigned(random) * def.shape[1] * wider;
        const float turn = def.shape[2] + RandomSigned(random) * def.shape[3];
        *dir = {cosf(turn) * sinf(-tilt), cosf(tilt), sinf(turn) * sinf(-tilt)};
    }
}

void Emit(WorldParticleInstance* instance, const ParticleEmitterDef& def, WorldEmitterState* state, float dt)
{
    const float t = (def.duration > 0.0f) ? state->time / def.duration : 0.0f;
    float overTime[4]; // scale, rotation speed, rate, gravity
    SampleParticleTrack(def.emitterTrack, t, overTime, 4u);
    const float perSecond = static_cast<float>(def.rate) * overTime[2];
    state->owed += perSecond * (((def.flags & kParticleBurst) != 0u && state->time == 0.0f) ? 1.0f : dt);
    if (state->owed <= 1.0f)
        return;
    const uint32_t count = static_cast<uint32_t>(state->owed);
    state->owed -= static_cast<float>(count);

    float birth[2]; // life, speed
    float color[3];
    SampleParticleTrack(def.birthTrack, t, birth, 2u);
    SampleParticleTrack(def.birthColorTrack, t, color, 3u);
    const float variation = 1.0f - def.variation + fabsf(RandomSigned(&instance->random)) * def.variation;
    const float stagger = ((def.flags & kParticleBurst) != 0u && state->time == 0.0f) ? 0.0f : dt / static_cast<float>(count);
    const bool local = (def.flags & kParticleLocalSpace) != 0u;
    Vec3f push = {0.0f, 0.0f, 0.0f};
    if ((def.flags & kParticleWind) != 0u && g_wind.x * g_wind.x + g_wind.z * g_wind.z > 1.0e-6f)
    {
        const wind::OnParticles bend = wind::Bend(g_wind, Random01(&instance->random));
        push = bend.push;
        state->windSpeed = wind::Approach(state->windSpeed, bend.faster, dt);
    }
    const float speed = def.speed * birth[1] * instance->nodeScale * state->windSpeed;

    for (uint32_t i = 0u; i < count && state->particles.size() < static_cast<size_t>(def.maxCount); ++i)
    {
        WorldParticle p;
        Vec3f dir;
        EmissionShape(def, state->windSpeed, &instance->random, &p.pos, &dir);
        if (!local)
        {
            p.pos = Transform(p.pos, instance->world);
            dir = Normalize(Rotate(dir, instance->world), {0.0f, 1.0f, 0.0f});
        }
        if (push.x != 0.0f || push.z != 0.0f)
            dir = Normalize({dir.x + push.x, dir.y + push.y, dir.z + push.z}, dir);
        p.velocity = {dir.x * speed, dir.y * speed, dir.z * speed};
        p.age = stagger * static_cast<float>(i);
        p.life = def.life * birth[0];
        p.scaleX = def.scaleX * overTime[0] * instance->nodeScale;
        p.scaleY = def.scaleY * overTime[0] * instance->nodeScale;
        p.rotationSpeed = def.rotationSpeed * overTime[1];
        p.gravity = def.gravity * overTime[3];
        p.birthColor = {color[0], color[1], color[2]};
        p.swirlAmplitude = def.swirlAmplitude * variation * instance->nodeScale;
        if (p.swirlAmplitude > 0.001f && def.swirlPeriod * variation > 0.0f)
        {
            p.swirlFrequency = 2.0f * kPi / (def.swirlPeriod * variation);
            const Vec3f side = Normalize({dir.z, 0.0f, -dir.x}, {1.0f, 0.0f, 0.0f});
            const Vec3f other = Cross(dir, side);
            p.swirl = {side.x + other.x, side.y + other.y, side.z + other.z};
        }
        if (p.life > 0.0f)
            state->particles.push_back(p);
    }
}

} // namespace

void SampleParticleTrack(const ParticleTrack& track, float t, float* out, uint32_t count)
{
    const std::vector<ParticleKey>& keys = track.keys;
    for (uint32_t c = 0u; c < count; ++c)
        out[c] = keys.empty() ? 1.0f : keys[0].value[c];
    if (keys.empty() || t <= keys[0].time)
        return;
    size_t k = 1u;
    while (k < keys.size() && keys[k].time <= t)
        ++k;
    const ParticleKey& a = keys[k - 1u];
    if (k == keys.size() || track.stepped)
    {
        for (uint32_t c = 0u; c < count; ++c)
            out[c] = a.value[c];
        return;
    }
    const ParticleKey& b = keys[k];
    const float f = (t - a.time) / (b.time - a.time);
    for (uint32_t c = 0u; c < count; ++c)
        out[c] = a.value[c] + (b.value[c] - a.value[c]) * f;
}

namespace
{
ParticleQuad PlaceParticle(const WorldParticleInstance& instance, const ParticleEmitterDef& def, const WorldParticle& p,
                           const float overLife[4]);
}

void SetWorldParticleWind(const Vec3f& metresPerSecond) { g_wind = metresPerSecond; }

void StepWorldParticles(WorldParticleInstance* instance, float dt)
{
    if (!instance->def || !(dt > 0.0f))
        return;
    const std::vector<ParticleEmitterDef>& defs = instance->def->emitters;
    instance->emitters.resize(defs.size());
    instance->live = 0u;
    bool first = true;
    for (size_t e = 0u; e < defs.size(); ++e)
    {
        const ParticleEmitterDef& def = defs[e];
        WorldEmitterState& state = instance->emitters[e];
        if (state.time > def.duration)
        {
            if ((def.flags & kParticleLoop) != 0u)
            {
                state.time = 0.0f;
                state.owed = 0.0f;
            }
            else
            {
                state.finished = true;
            }
        }
        if (!state.finished)
            Emit(instance, def, &state, dt);
        state.time += dt;

        for (size_t i = 0u; i < state.particles.size();)
        {
            WorldParticle& p = state.particles[i];
            if (p.age > p.life)
            {
                p = state.particles.back();
                state.particles.pop_back();
                continue;
            }
            const float u = p.age / p.life;
            float overLife[4]; // scale, rotation speed, velocity, alpha
            float gravity = 1.0f;
            SampleParticleTrack(def.lifeTrack, u, overLife, 4u);
            SampleParticleTrack(def.gravityTrack, u, &gravity, 1u);
            p.age += dt;
            p.pos.x += p.velocity.x * overLife[2] * dt;
            p.pos.y += p.velocity.y * overLife[2] * dt;
            p.pos.z += p.velocity.z * overLife[2] * dt;
            p.fallSpeed += p.gravity * gravity * dt;
            p.pos.y -= p.fallSpeed * dt;
            p.rotation += p.rotationSpeed * overLife[1] * dt;

            SampleParticleTrack(def.lifeTrack, p.age / p.life, overLife, 4u);
            const ParticleQuad q = PlaceParticle(*instance, def, p, overLife);
            const float reach = 0.7072f * fmaxf(fabsf(q.scaleX), fabsf(q.scaleY));
            const Vec3f lo = {q.center.x - reach, q.center.y - reach, q.center.z - reach};
            const Vec3f hi = {q.center.x + reach, q.center.y + reach, q.center.z + reach};
            instance->boundsMin = first ? lo : Vec3f{fminf(instance->boundsMin.x, lo.x), fminf(instance->boundsMin.y, lo.y),
                                                     fminf(instance->boundsMin.z, lo.z)};
            instance->boundsMax = first ? hi : Vec3f{fmaxf(instance->boundsMax.x, hi.x), fmaxf(instance->boundsMax.y, hi.y),
                                                     fmaxf(instance->boundsMax.z, hi.z)};
            first = false;
            ++instance->live;
            ++i;
        }
    }
}

// Not every effect in the same picture: the length of the step differs from one to the next.
static uint32_t StepUnseen(WorldParticleInstance* instance, float dt)
{
    const float share = static_cast<float>((instance->random >> 8) & 0xFFu) / 255.0f;
    instance->behind += dt;
    if (instance->behind < kParticleUnseenStep * (0.6f + 0.4f * share))
        return 0u;
    StepWorldParticles(instance, instance->behind);
    instance->behind = 0.0f;
    return 1u;
}

bool WorldParticlesNearView(const WorldParticleInstance& instance, const WorldCullView& view)
{
    const Vec3f &lo = instance.boundsMin, &hi = instance.boundsMax;
    return instance.live == 0u || SphereInView(view, {0.5f * (lo.x + hi.x), 0.5f * (lo.y + hi.y), 0.5f * (lo.z + hi.z)},
                                               0.55f * Distance(lo, hi) + 5.0f);
}

uint32_t StepWorldParticlesInSight(WorldParticleInstance* instance, float dt, const Vec3f& eye, float sight, int* catchUps,
                                   bool inView)
{
    constexpr float kCatchUpStep = kParticleUnseenStep;
    if (!(dt > 0.0f))
        return 0u;
    uint32_t steps = 0u;
    if (sight > 0.0f || instance->behind > 0.0f)
    {
        float distance = Distance({instance->world.m[12], instance->world.m[13], instance->world.m[14]}, eye);
        if (instance->live > 0u) // the draw goes by the middle of the smoke
            distance = fminf(distance, Distance({0.5f * (instance->boundsMin.x + instance->boundsMax.x),
                                                 0.5f * (instance->boundsMin.y + instance->boundsMax.y),
                                                 0.5f * (instance->boundsMin.z + instance->boundsMax.z)}, eye));
        if (sight > 0.0f && distance > sight + kParticleWakeMargin)
        {
            instance->behind = fminf(instance->behind + dt, kParticleMostBehind);
            return 0u;
        }
        if (!inView && instance->live > 0u && instance->behind < kParticleUnseenStep)
            return StepUnseen(instance, dt);
        const bool seen = sight <= 0.0f || distance < sight + kParticleSeenMargin; // after a jump: at once
        while (instance->behind > 0.0f && (seen || *catchUps > 0))
        {
            const float step = fminf(instance->behind, kCatchUpStep);
            StepWorldParticles(instance, step);
            instance->behind = instance->behind - step > 1e-4f ? instance->behind - step : 0.0f;
            --*catchUps;
            ++steps;
        }
        if (instance->behind > 0.0f)
        {
            instance->behind = fminf(instance->behind + dt, kParticleMostBehind);
            return steps;
        }
    }
    if (!inView && instance->live > 0u)
        return StepUnseen(instance, dt);
    StepWorldParticles(instance, dt);
    return steps + 1u;
}

namespace
{

// Place and size at the present age; `overLife`: the four values of the life track there.
ParticleQuad PlaceParticle(const WorldParticleInstance& instance, const ParticleEmitterDef& def, const WorldParticle& p,
                           const float overLife[4])
{
    float scaleY = 1.0f;
    SampleParticleTrack(def.scaleYTrack, p.age / p.life, &scaleY, 1u);
    ParticleQuad q;
    q.center = p.pos;
    if (p.swirlAmplitude > kMinSwirl)
    {
        const float s = sinf(p.swirlFrequency * p.age) * p.swirlAmplitude;
        q.center = {p.pos.x + p.swirl.x * s, p.pos.y + p.swirl.y * s, p.pos.z + p.swirl.z * s};
    }
    if ((def.flags & kParticleLocalSpace) != 0u)
        q.center = Transform(q.center, instance.world);
    q.scaleX = p.scaleX * overLife[0];
    q.scaleY = p.scaleY * scaleY;
    return q;
}

} // namespace

ParticleQuad EvaluateParticle(const WorldParticleInstance& instance, const ParticleEmitterDef& def,
                              const WorldParticle& p)
{
    const float u = p.age / p.life;
    float overLife[4];
    float color[3];
    SampleParticleTrack(def.lifeTrack, u, overLife, 4u);
    SampleParticleTrack(def.lifeColorTrack, u, color, 3u);
    ParticleQuad q = PlaceParticle(instance, def, p, overLife);
    q.color[0] = p.birthColor.x * color[0];
    q.color[1] = p.birthColor.y * color[1];
    q.color[2] = p.birthColor.z * color[2];
    q.color[3] = overLife[3];
    q.rotation = p.rotation;
    return q;
}

bool ParticleInPicture(const WorldCullView& view, const Vec3f& center, float scaleX, float scaleY)
{
    constexpr float kHalfDiagonal = 0.7072f, kSunDisc = 4300.0f / 42636.0f; // kSunSideMeters / kSunDistanceMeters
    const Vec3f d = {center.x - view.eye.x, center.y - view.eye.y, center.z - view.eye.z};
    const float size = std::max(fabsf(scaleX), fabsf(scaleY)), away = fabsf(d.x) + fabsf(d.y) + fabsf(d.z); // no less than the distance
    const float reach = kHalfDiagonal * size + kSunDisc * away;
    for (const Vec4f& p : view.planes)
        if (p.x * center.x + p.y * center.y + p.z * center.z + p.w < -reach)
            return false;
    return true;
}

// Whether the quad lies over that point, seen along `forward`
static bool QuadCovers(const ParticleQuad& quad, const Vec3f& at, const Vec3f& forward, float scale)
{
    const Vec3f d = {quad.center.x - at.x, quad.center.y - at.y, quad.center.z - at.z};
    const float along = d.x * forward.x + d.y * forward.y + d.z * forward.z;
    const float half = 0.25f * (fabsf(quad.scaleX) + fabsf(quad.scaleY)) * scale;
    return d.x * d.x + d.y * d.y + d.z * d.z - along * along <= half * half;
}

float ParticleLayers(const ParticleQuad* quads, uint32_t count, const Vec3f& forward, float scale, uint32_t most)
{
    const uint32_t looked = count < most ? count : most;
    uint32_t over = 0u;
    for (uint32_t i = 0u; i < looked; ++i)
    {
        const Vec3f& at = quads[i * count / looked].center;
        for (uint32_t k = 0u; k < count; ++k)
        {
            over += QuadCovers(quads[k], at, forward, scale) ? 1u : 0u;
        }
    }
    return over > looked ? static_cast<float>(over) / static_cast<float>(looked) : 1.0f;
}

float FitVehicleSmoke(float* puffs, uint32_t count, float most, float* area, float* layers)
{
    constexpr float kLeastShrink = 0.85f, kMostLayers = 3.0f;
    float all = 0.0f, largest = 0.0f;
    for (uint32_t i = 0u; i < count; ++i)
    {
        all += puffs[i];
        largest = fmaxf(largest, puffs[i]);
    }
    // Puffs up to `size` pixels stay, those of a third more are gone: a faint one costs as much as a dense one.
    const auto left = [](float pixels, float size) { return fminf(fmaxf(4.0f - 3.0f * pixels / size, 0.0f), 1.0f); };
    const auto sum = [&](float size) {
        float pixels = 0.0f;
        for (uint32_t i = 0u; i < count; ++i)
            pixels += puffs[i] * left(puffs[i], size);
        return pixels;
    };
    const float before = all;
    const float room = fmaxf(most, 1.0f) / (kLeastShrink * kLeastShrink);
    float size = fmaxf(largest, 1.0f);
    if (all > room)
    {
        float low = 0.0f;
        for (int step = 0; step < 12; ++step)
        {
            const float middle = 0.5f * (low + size);
            (sum(middle) > room ? size : low) = middle;
        }
        size = fmaxf(low, 1.0f);
        all = sum(size);
    }
    const float shrink = all > most ? fmaxf(sqrtf(fmaxf(most, 1.0f) / all), kLeastShrink) : 1.0f;
    *area = all * shrink * shrink;
    *layers = fminf(before / fmaxf(*area, 1.0f), kMostLayers);
    for (uint32_t i = 0u; i < count; ++i)
        puffs[i] = left(puffs[i], size);
    return shrink;
}

void SharePlaces(std::vector<ParticleClaim>* claims, uint32_t frame)
{
    const auto inViewBefore = [&](const ParticlePlace& p) { return p.frame + 1u == frame; };
    uint32_t draws = 0u, quads = 0u, drawnNow = 0u, quadsNow = 0u; // of all, then of those on the picture
    for (ParticleClaim& c : *claims)
    {
        if (!inViewBefore(*c.place))
            c.place->share = 0.0f;
        c.place->held = c.place->held && inViewBefore(*c.place);
        draws += c.draws;
        quads += c.quads;
        drawnNow += c.place->share > 0.0f ? c.draws : 0u;
        quadsNow += c.place->share > 0.0f ? c.quads : 0u;
    }
    if (draws > kMaxParticleDraws || quads > kSteadyParticleQuads)
        std::sort(claims->begin(), claims->end(), [](const ParticleClaim& a, const ParticleClaim& b)
                  { return a.size * (a.place->held ? kParticlePlaceKeeps : 1.0f) > b.size * (b.place->held ? kParticlePlaceKeeps : 1.0f); });
    draws = quads = 0u;
    for (ParticleClaim& c : *claims)
    {
        ParticlePlace& p = *c.place;
        draws += c.draws; // one that finds no place leaves none for the smaller ones either: they would change too often
        quads += c.quads;
        p.held = draws <= kMaxParticleDraws && quads <= kSteadyParticleQuads;
        if (!p.held)
            p.share = fmaxf(p.share - kParticlePlaceStep, 0.0f);
        else if (p.share > 0.0f)
            p.share = fminf(p.share + kParticlePlaceStep, 1.0f);
        else if (drawnNow + c.draws <= kParticleDrawSlots && quadsNow + c.quads <= kMaxParticleQuads) // else it waits
        {
            p.share = inViewBefore(p) ? kParticlePlaceStep : 1.0f;
            drawnNow += c.draws;
            quadsNow += c.quads;
        }
        p.frame = frame;
    }
}

#ifdef __vita__

namespace
{

constexpr uint16_t kShaderIdParticle = 13u;  // scat_part.vhl vh_base / scat_part.phl ph_base, declaration 8
constexpr uint32_t kUserConstantBlock = 9u;  // C_USER0..7 at +0x10
constexpr uint32_t kUserConstantBytes = 0x60u;
constexpr float kUserConstantRegister = 114.0f; // C_USER0 (VS_Const.h)

tune::Tunable gPartScale("partscale", 100); // percent of world particle (scat_part) quad count and size (0 = off)
tune::Tunable gPartDist("partdist", 0);     // > 0: metres beyond which world particles (scat_part) fade out
tune::Tunable gPartQuads("partquads", 0);   // > 0: at most so many quads of an emitter, larger and more opaque for it
tune::Tunable gPartArea("partarea", 0);     // > 0: thousands of pixels that all quads of a frame may cover: smaller, then faded
tune::Tunable gDamageArea("dmgarea", 0);    // > 0: thousands of pixels for the smoke of all damaged vehicles (FitVehicleSmoke)
tune::Tunable gPartSleep("partsleep", 1);   // 1: effects beyond partdist stand still until the camera comes near
// With directbb=1 smoke brighter than white blends after the tone curve as the original does before it. 1: colour and one alpha fitted
// (ToneSmoke), 2: each colour lets through its own share (ScreenSmoke)
tune::Tunable gSmokeTone("smoketone", 2);
// With directbb=1: 1: the quads of a dim additive glow get a larger share of light than those of a bright one (GlowGain), 2: the glow adds
// up as before the curve in each colour (ScreenGlow)
tune::Tunable gGlowTone("glowtone", 2);
// With directbb=1 the disc of the sun shines through the smoke in front of it (SunThroughSmoke). 1: as much of it as the smoke lets
// through, 2: thin smoke takes nothing from it (SunThroughThinSmoke), 3 and 4: the same two with the air before the disc reckoned right,
// 5: as 3, only as far as the disc differs from the sky on the display (SunStandsOut)
tune::Tunable gSunTone("suntone", 5);
// The shade of hills, large buildings and trees (far_shade.h) takes the sun from smoke too, as the shadow map does in scat_part.phl.
// Goes with `farshade`; 0: smoke is always in the sun
tune::Tunable gSmokeShade("smokeshade", 1);
tune::Tunable gPartView("partview", 0);     // 1: effects out of view go in steps of 0.2 s
// 1: quads outside the picture are neither fitted nor drawn, 0: all are, 2: all are, and each that 1 leaves out is looked at corner by
// corner, a line "FAIL partsave" when it can be seen, 3: as 2 with some left out that can be seen, that has to complain
tune::Tunable gPartSave("partsave", 1);
tune::Tunable gPartPlaces("partplaces", 1); // 1: the largest effects get the draws and quads (SharePlaces), 0: the first of the list
WorldParticleDrawStats g_lastParticleStats;
SunThroughSmoke g_sunThroughSmoke;
bool g_countPixels = false;

// Adds up what lies in front of the middle of the sun's disc.
struct SunSmoke
{
    Vec3f to = {};
    float through = 1.0f, weight = 0.0f, light[3] = {}, nearest = 0.0f;

    // `half`: half the size of the quad. It counts in full where it covers the disc, not at all a disc's width beyond its edge.
    void Add(const Vec3f& center, const Vec3f& eye, float half, const float lit[3], float alpha, float distance)
    {
        const Vec3f d = {center.x - eye.x, center.y - eye.y, center.z - eye.z};
        const float along = d.x * to.x + d.y * to.y + d.z * to.z;
        if (along <= 0.0f)
            return;
        const float aside = sqrtf(fmaxf(d.x * d.x + d.y * d.y + d.z * d.z - along * along, 0.0f));
        const float width = along * (kSunSideMeters / kSunDistanceMeters);
        const float covers = fminf(fmaxf(alpha, 0.0f), 1.0f) * fminf(fmaxf((half + 0.5f * width - aside) / width, 0.0f), 1.0f);
        if (!(covers > 0.0f))
            return;
        nearest = weight > 0.0f ? fminf(nearest, distance) : distance;
        through *= 1.0f - covers;
        weight += covers;
        for (int c = 0; c < 3; ++c)
            light[c] += covers * lit[c];
    }
};

// The sun on the quads of a node goes by its height over the node's own up axis (scat_part.vhl).
Vec3f SunOnNode(const WorldParticleInstance& instance)
{
    const RetailLight& l = CurrentRetailLight();
    const Vec3f up = Normalize({instance.world.m[4], instance.world.m[5], instance.world.m[6]}, {0.0f, 1.0f, 0.0f});
    const Vec3f to = Normalize(l.lightDir, {0.0f, 1.0f, 0.0f});
    const float sun = l.scatter[0][2] * fminf(fmaxf(to.x * up.x + to.y * up.y + to.z * up.z, 0.0f), 1.0f);
    return {l.sunColor.x * sun, l.sunColor.y * sun, l.sunColor.z * sun};
}

// What scat_part.vhl vh_base gives a quad of this material at this place: (colour x `gain` + `glow`) x texture + `haze`, times
// the exposure. The constants are read back from the material's state block.
struct SmokeLight
{
    float gain[3], glow[3], haze[3];
    float texture[3], opacity; // opacity: of the material and of the texture together

    void Set(Renderer* r, const WorldParticleInstance& instance, const Vec3f& center, const Vec3f& eye, const uint8_t mean[4],
             float exposure)
    {
        const RetailLight& l = CurrentRetailLight();
        const Vec3f sun = SunOnNode(instance);
        Vec3f extinction, inscatter;
        RetailScatter(l, eye, center, &extinction, &inscatter);
        float material[8] = {}; // diffuse and w, emissive and opacity
        if (const uint8_t* block = static_cast<const uint8_t*>(r->AcquireStateBlock(13u)))
            memcpy(material, block + 0x30u, sizeof(material));
        const float light[3] = {l.skyColor.x + sun.x, l.skyColor.y + sun.y, l.skyColor.z + sun.z};
        const float through[3] = {extinction.x, extinction.y, extinction.z}, added[3] = {inscatter.x, inscatter.y, inscatter.z};
        for (int c = 0; c < 3; ++c)
        {
            texture[c] = fmaxf(static_cast<float>(mean[c]) / 255.0f, 0.01f);
            gain[c] = light[c] * material[c] * through[c] * exposure;
            glow[c] = material[4 + c] * l.skyColorW * through[c] * exposure;
            haze[c] = added[c] * material[3] * exposure;
        }
        opacity = material[7] * static_cast<float>(mean[3]) / 255.0f;
    }

    // For the quads of one additive glow. One factor for all colours, from the brightest: with one for each the weak colours of a
    // bright red glow came out too strong, and it turned white.
    void Glow(ParticleQuad* quads, uint32_t count, float layers) const
    {
        float brightest = 0.0f;
        for (int c = 0; c < 3; ++c)
        {
            float sum = 0.0f;
            for (uint32_t p = 0u; p < count; ++p)
                sum += fminf((quads[p].color[c] * gain[c] + glow[c]) * texture[c], 1.0f) * quads[p].color[3];
            brightest = fmaxf(brightest, sum / static_cast<float>(count) * layers * opacity);
        }
        const float more = GlowGain(brightest) - 1.0f;
        if (!(more > 0.0f))
            return;
        for (int c = 0; c < 3; ++c)
            if (gain[c] > 1.0e-5f)
                for (uint32_t p = 0u; p < count; ++p) // the emissive part has no vertex colour of its own
                    quads[p].color[c] += (quads[p].color[c] + glow[c] / gain[c]) * more;
    }

    // The vertex colour with which the shader shows `want` (times the exposure) at the mean of the texture
    void Show(float color[4], const float want[3]) const
    {
        for (int c = 0; c < 3; ++c)
            color[c] = gain[c] > 1.0e-5f ? fmaxf(((want[c] - haze[c]) / texture[c] - glow[c]) / gain[c], 0.0f) : color[c];
    }

    // The quads of one additive glow for BlendMode::Smoke. How steep the curve is goes by the light that lies over each other
    // round a quad: with one value for the whole emitter the thin upper end of a fire came out as bright as its foot.
    // Only the quads with `seen` are changed.
    void ScreenGlow(ParticleQuad* quads, uint32_t count, const Vec3f& forward, float scale, const bool* seen) const
    {
        constexpr uint32_t kMostLooked = 32u; // particles stand in the order of their age, so neighbours in it are near each other
        const uint32_t looked = count < kMostLooked ? count : kMostLooked;
        float rate[kMostLooked][3];
        bool used[kMostLooked] = {};
        for (uint32_t p = 0u; p < count; ++p)
            used[p * looked / count] |= seen[p];
        for (uint32_t i = 0u; i < looked; ++i)
        {
            if (!used[i])
                continue;
            const Vec3f& at = quads[i * count / looked].center;
            float sum[3] = {};
            for (uint32_t k = 0u; k < count; ++k)
            {
                if (!QuadCovers(quads[k], at, forward, scale))
                    continue;
                for (int c = 0; c < 3; ++c)
                    sum[c] += (quads[k].color[c] * gain[c] + glow[c]) * quads[k].color[3];
            }
            for (int c = 0; c < 3; ++c)
                rate[i][c] = GlowRate(sum[c] * texture[c] * opacity);
        }
        for (uint32_t p = 0u; p < count; ++p)
        {
            const float alpha = quads[p].color[3] * opacity;
            if (!seen[p] || !(alpha > 1.0e-5f))
                continue;
            const float* steep = rate[p * looked / count];
            float want[3];
            for (int c = 0; c < 3; ++c)
                want[c] = fuelgx::ScreenGlow((quads[p].color[c] * gain[c] + glow[c]) * texture[c] * alpha, steep[c]) / alpha;
            Show(quads[p].color, want);
        }
    }

    // One quad of smoke for BlendMode::Smoke. Returns what is added to the corner's register.
    float Screen(float color[4], float layers, const SmokeBehind& behind, float full) const
    {
        float lit[3];
        Lit(color, lit);
        const float alpha = color[3] * opacity;
        if (!(alpha > 1.0e-5f))
            return 0.0f;
        const ScreenedSmoke s = ScreenSmoke({lit[0], lit[1], lit[2]}, alpha, layers, behind, full);
        const float want[3] = {s.light.x / alpha, s.light.y / alpha, s.light.z / alpha};
        Show(color, want);
        return PackSmokeCover(s.cover, alpha);
    }

    void Lit(const float color[4], float lit[3]) const
    {
        for (int c = 0; c < 3; ++c)
            lit[c] = (color[c] * gain[c] + glow[c]) * texture[c] + haze[c];
    }

    // Whether the quad was brighter than white and changed.
    bool Tone(float color[4], float layers) const
    {
        float lit[3];
        Lit(color, lit);
        const float alpha = color[3] * opacity;
        const TonedSmoke toned = ToneSmoke({lit[0], lit[1], lit[2]}, alpha, layers);
        if (toned.alpha == alpha)
            return false;
        const float want[3] = {toned.colour.x, toned.colour.y, toned.colour.z};
        Show(color, want);
        color[3] *= toned.alpha / alpha;
        return true;
    }
};

// The sky or the thickest haze behind a place, times the exposure
Vec3f SkyBehind(const Vec3f& place, const Vec3f& eye, float exposure)
{
    constexpr float kFar = 20000.0f;
    const Vec3f d = Normalize({place.x - eye.x, fmaxf(place.y - eye.y, 0.0f), place.z - eye.z}, {0.0f, 1.0f, 0.0f});
    Vec3f extinction, inscatter;
    RetailScatter(CurrentRetailLight(), eye, {eye.x + d.x * kFar, eye.y + d.y * kFar, eye.z + d.z * kFar}, &extinction, &inscatter);
    return {inscatter.x * exposure, inscatter.y * exposure, inscatter.z * exposure};
}

bool CreateParticlePack(Renderer* r, GxmParticlePack* pack)
{
    constexpr uint32_t kQuads = kMaxParticleQuads * kParticleFrameSlots;
    pack->vb = r->CreateVertexBuffer(kQuads * 4u * static_cast<uint32_t>(sizeof(ParticleVertex)), BufferWriteOnly);
    pack->ib = r->CreateIndexBuffer(kQuads * 6u, BufferPoolManaged | BufferWriteOnly);
    uint16_t* idx = pack->ib ? static_cast<uint16_t*>(gxm::LockIndexBuffer(pack->ib, 0u, 0u, 0u)) : nullptr;
    if (!pack->vb || !idx)
    {
        ReleaseParticlePack(r, pack);
        return false;
    }
    static_assert(kQuads * 4u <= 65536u, "16 bit indices");
    for (uint32_t q = 0u; q < kQuads; ++q)
    {
        static constexpr uint16_t kCorners[6] = {0u, 1u, 2u, 0u, 2u, 3u};
        for (uint32_t k = 0u; k < 6u; ++k)
            idx[q * 6u + k] = static_cast<uint16_t>(q * 4u + kCorners[k]);
    }
    gxm::UnlockIndexBuffer(pack->ib);
    return true;
}

// Smallest share of its size that `partarea` leaves a quad. A glow goes much further: close up it stays as a small lamp.
constexpr float kMinParticleShrink = 0.4f;
constexpr float kMinGlowShrink = 0.1f;

// Alpha of one quad that stands for `layers` of them.
float Denser(float alpha, float layers)
{
    return layers == 1.0f ? alpha : 1.0f - powf(1.0f - fminf(fmaxf(alpha, 0.0f), 1.0f), layers);
}

// Pixels of the 960x544 picture that a quad covers: its rectangle, cut at the edges (the camera does not roll).
struct ParticleScreen
{
    Vec3f eye, forward, right, up;
    float pixelsPerUnit;

    explicit ParticleScreen(const WorldCullView& view)
        : eye(view.eye), forward(view.forward),
          right(Normalize(Cross(view.forward, {0.0f, 1.0f, 0.0f}), {1.0f, 0.0f, 0.0f})), up(Cross(right, view.forward)),
          pixelsPerUnit(view.pixelsPerUnit)
    {
    }

    float Pixels(const ParticleQuad& q, float scale) const
    {
        const Vec3f d = {q.center.x - eye.x, q.center.y - eye.y, q.center.z - eye.z};
        const float perUnit = pixelsPerUnit / fmaxf(d.x * forward.x + d.y * forward.y + d.z * forward.z, 0.5f);
        const float x = 480.0f + (d.x * right.x + d.y * right.y + d.z * right.z) * perUnit;
        const float y = 272.0f - (d.x * up.x + d.y * up.y + d.z * up.z) * perUnit;
        const float halfW = 0.5f * fabsf(q.scaleX) * scale * perUnit, halfH = 0.5f * fabsf(q.scaleY) * scale * perUnit;
        return fmaxf(fminf(x + halfW, 960.0f) - fmaxf(x - halfW, 0.0f), 0.0f) *
               fmaxf(fminf(y + halfH, 544.0f) - fmaxf(y - halfH, 0.0f), 0.0f);
    }

    // Whether all four corners lie beyond the same edge of the picture (the check of `partsave`).
    bool Outside(const ParticleQuad& q, float scale) const
    {
        const Vec3f d = {q.center.x - eye.x, q.center.y - eye.y, q.center.z - eye.z};
        const float along = d.x * forward.x + d.y * forward.y + d.z * forward.z;
        const float s = sinf(q.rotation), c = cosf(q.rotation);
        bool beyond[4] = {true, true, true, true};
        for (int k = 0; k < 4; ++k)
        {
            const float w = (k & 1 ? 0.5f : -0.5f) * q.scaleX * scale, h = (k & 2 ? 0.5f : -0.5f) * q.scaleY * scale;
            const float x = (d.x * right.x + d.y * right.y + d.z * right.z + w * c - h * s) * pixelsPerUnit;
            const float y = (d.x * up.x + d.y * up.y + d.z * up.z + w * s + h * c) * pixelsPerUnit;
            beyond[0] &= x < -480.0f * along;
            beyond[1] &= x > 480.0f * along;
            beyond[2] &= y < -272.0f * along;
            beyond[3] &= y > 272.0f * along;
        }
        return along <= 0.0f || beyond[0] || beyond[1] || beyond[2] || beyond[3];
    }
};

// `partsave` 2 and 3
void CheckLeftOut(bool kept, const ParticleQuad& q, float scale, const ParticleScreen& screen)
{
    static uint32_t looked = 0u, left = 0u, said = 0u;
    ++looked;
    left += kept ? 0u : 1u;
    if (!kept && said < 5u && !screen.Outside(q, scale))
    {
        ++said;
        FUELGX_LOG("FAIL partsave: a quad of %.1f m at %.1f %.1f %.1f would be left out, seen from %.1f %.1f %.1f\n",
                   static_cast<double>(q.scaleX * scale), static_cast<double>(q.center.x), static_cast<double>(q.center.y),
                   static_cast<double>(q.center.z), static_cast<double>(screen.eye.x), static_cast<double>(screen.eye.y),
                   static_cast<double>(screen.eye.z));
    }
    if (looked == 50000u)
    {
        FUELGX_LOG("PERFNOTE partsave: of %u quads %u are outside the picture\n", static_cast<unsigned>(looked), static_cast<unsigned>(left));
        looked = left = 0u;
    }
}

} // namespace

void ReleaseParticlePack(Renderer* r, GxmParticlePack* pack)
{
    if (r && pack->vb)
        r->DestroyVertexBuffer(pack->vb);
    if (r && pack->ib)
        r->DestroyIndexBuffer(pack->ib);
    pack->vb = nullptr;
    pack->ib = nullptr;
}

float WorldParticleSight() { return gPartSleep.get() > 0 && gPartDist.get() > 0 ? static_cast<float>(gPartDist.get()) : 0.0f; }

bool WorldParticleViewSteps() { return gPartView.get() > 0; }

const WorldParticleDrawStats& LastWorldParticleStats() { return g_lastParticleStats; }
void CountParticlePixels(bool on) { g_countPixels = on; }
const SunThroughSmoke& LastSunThroughSmoke() { return g_sunThroughSmoke; }

uint32_t EnqueueWorldParticleDraws(Renderer* r, GxmParticlePack* pack,
                                   const std::vector<WorldParticleInstance>& instances, const WorldCullView& view,
                                   int32_t activeCareerRace, ParticleMaterialFn materialFn, void* materialUser)
{
    g_lastParticleStats = WorldParticleDrawStats();
    g_sunThroughSmoke = SunThroughSmoke();
    const int partScale = gPartScale.get();
    const float maxPartDist = static_cast<float>(gPartDist.get() > 0 ? gPartDist.get() : 0);
    if (partScale <= 0)
        return 0u;
    ParticleVertex* vertices = nullptr;
    uint32_t quads = 0u;
    uint32_t draws = 0u;
    uint32_t approxPixels = 0u;
    const uint32_t mostQuads = gPartQuads.get() > 0 ? static_cast<uint32_t>(gPartQuads.get()) : UINT32_MAX;
    // The smoke of damaged vehicles has an area of its own: it is near, and took everything from the smoke of the camps.
    float worldAreaLeft = 1000.0f * static_cast<float>(gPartArea.get()), vehicleAreaLeft = 1000.0f * static_cast<float>(gDamageArea.get());
    const ParticleScreen screen(view);
    const float exposure = postfx::DirectBackBufferEnabled() ? postfx::ShownExposure() : 0.0f;
    const bool limitVehicles = gDamageArea.get() > 0;
    const RetailLight& now = CurrentRetailLight();
    const bool sunShines = exposure > 0.0f && gSunTone.get() > 0 && now.blueShift.w > 1.0f; // not the moon
    const FarShade* shade = gSmokeShade.get() > 0 ? gxm::CurrentFarShade() : nullptr;
    SunSmoke sunSmoke;
    sunSmoke.to = {now.scatter[10][0], now.scatter[10][1], now.scatter[10][2]};
    uint8_t savedUser[kUserConstantBytes] = {};
    QueueItem& cur = CurrentQueueItem();
    const uint8_t savedSort[3] = {cur.sortA(), cur.sortB(), cur.sortC()};
    const uint8_t savedKind = cur.kind();
    const uint8_t savedVariant = cur.variant();
    const uint16_t savedFlags = cur.renderFlags();
    const uint16_t savedMaskOr = cur.featureMaskOr();
    const uint16_t savedMaskAnd = cur.featureMaskAnd();
    const float savedDepthKey = cur.depthKey();

    struct Sight
    {
        const WorldParticleInstance* instance;
        Vec3f center;
        float distance, fade;
    };
    static std::vector<Sight> inView; // keep their memory
    static std::vector<ParticleClaim> claims;
    static uint32_t frame = 0u;
    inView.clear();
    claims.clear();
    for (const WorldParticleInstance& instance : instances)
    {
        if (instance.live == 0u || !NodeIsShown(instance.shownInRace, activeCareerRace))
            continue;
        const Vec3f pivot = {instance.world.m[12], instance.world.m[13], instance.world.m[14]};
        const Vec3f center = {0.5f * (instance.boundsMin.x + instance.boundsMax.x),
                              0.5f * (instance.boundsMin.y + instance.boundsMax.y),
                              0.5f * (instance.boundsMin.z + instance.boundsMax.z)};
        const float radius = 0.5f * Distance(instance.boundsMin, instance.boundsMax);
        const float distance = Distance(center, view.eye);
        const float fade = ObjectFade(instance.def->header.fadeDistance, DpcDrawRange(), instance.nodeScale,
                                      Distance(pivot, view.eye), instance.alpha) *
                           WorldParticleDistanceFade(distance, maxPartDist);
        if (fade < kMinVisibleFade || !SphereInView(view, center, radius) || SphereTooSmall(view, radius, distance))
            continue;
        const bool ofVehicle = instance.nodeLinkId >= kVehicleSmokeNode; // always has its place
        ParticleClaim claim = {&instance.place, ofVehicle ? FLT_MAX : radius / fmaxf(distance, radius), 0u, 0u};
        for (const WorldEmitterState& emitter : instance.emitters)
        {
            const uint32_t count = static_cast<uint32_t>(emitter.particles.size());
            claim.draws += count > 0u ? 1u : 0u;
            claim.quads += ofVehicle || count < mostQuads ? count : mostQuads;
        }
        inView.push_back({&instance, center, distance, fade});
        claims.push_back(claim);
    }
    const bool places = gPartPlaces.get() != 0;
    if (places)
        SharePlaces(&claims, ++frame);
    const uint32_t mostDraws = places ? kParticleDrawSlots : kMaxParticleDraws;

    uint32_t left = 0u; // effects without a place
    for (const Sight& sight : inView)
    {
        const WorldParticleInstance& instance = *sight.instance;
        const float fade = sight.fade * (places ? instance.place.share : 1.0f);
        if (fade < kMinVisibleFade)
        {
            ++left;
            continue;
        }
        const bool ofVehicle = instance.nodeLinkId >= kVehicleSmokeNode;
        float& areaLeft = ofVehicle ? vehicleAreaLeft : worldAreaLeft;
        const Vec3f center = sight.center;
        const float distance = sight.distance;

        for (size_t e = 0u; e < instance.emitters.size(); ++e)
        {
            const std::vector<WorldParticle>& particles = instance.emitters[e].particles;
            const ParticleEmitterDef& def = instance.def->emitters[e];
            const uint32_t totalCount = static_cast<uint32_t>(particles.size());
            const uint8_t* mean = nullptr;
            const EngineMaterial* material = (totalCount > 0u) ? materialFn(materialUser, def.materialLinkId, &mean) : nullptr;
            // An additive glow (the red lamp of a signal smoke) is as bright as its quads are many, and it is small on the
            // picture: it keeps all of them.
            uint32_t materialFlags = 0u;
            if (material)
                memcpy(&materialFlags, reinterpret_cast<const uint8_t*>(material) + bitmap::kMatOffFlags, 4u);
            const bool glow = (materialFlags & 0x1000u) != 0u;
            float quadScale = 1.0f;
            const ParticleMerge merge = MergeParticles(WorldParticleBudget(totalCount, glow ? 100 : partScale, &quadScale),
                                                       glow || ofVehicle ? UINT32_MAX : mostQuads);
            const uint32_t count = merge.kept;
            quadScale *= merge.scale;
            if (!material || quads + count > kMaxParticleQuads || draws >= mostDraws)
                continue;
            if (!vertices)
            {
                if (!pack->vb && !CreateParticlePack(r, pack))
                    return 0u;
                pack->frameSlot = (pack->frameSlot + 1u) % kParticleFrameSlots;
                vertices = static_cast<ParticleVertex*>(gxm::LockVertexBuffer(pack->vb, 0u, 0u, gxm::kLockNoOverwrite));
                uint8_t* user = static_cast<uint8_t*>(r->AcquireStateBlock(kUserConstantBlock));
                if (!vertices || !user)
                {
                    if (vertices)
                        gxm::UnlockVertexBuffer(pack->vb);
                    return 0u;
                }
                memcpy(savedUser, user + 0x10u, sizeof(savedUser));
                // Four quad corners with their uv, then the view space axes of the quad.
                static const float kUser[6][4] = {{-0.5f, 0.5f, 0.0f, 0.0f}, {0.5f, 0.5f, 1.0f, 0.0f},
                                                  {0.5f, -0.5f, 1.0f, 1.0f}, {-0.5f, -0.5f, 0.0f, 1.0f},
                                                  {1.0f, 0.0f, 0.0f, 0.0f},  {0.0f, 1.0f, 0.0f, 0.0f}};
                static_assert(sizeof(kUser) == kUserConstantBytes, "C_USER0..5");
                memcpy(user + 0x10u, kUser, sizeof(kUser));
            }

            static ParticleQuad drawn[kMaxParticleQuads];
            for (uint32_t p = 0u; p < count; ++p)
                drawn[p] = EvaluateParticle(instance, def, particles[(count == totalCount) ? p : (p * totalCount) / count]);
            static float puffs[kMaxParticleQuads]; // pixels of a vehicle's puffs, then how much is left of each
            float shown = fade;
            float alphaLayers = 1.0f;
            if (ofVehicle && limitVehicles)
            {
                for (uint32_t p = 0u; p < count; ++p)
                    puffs[p] = screen.Pixels(drawn[p], quadScale);
                float area = 0.0f;
                const float shrink = FitVehicleSmoke(puffs, count, areaLeft, &area, &alphaLayers);
                quadScale *= shrink;
                areaLeft = fmaxf(areaLeft - area, 0.0f);
                if (area <= 0.0f)
                    continue;
            }
            else if (!ofVehicle && gPartArea.get() > 0)
            {
                float area = 0.0f;
                for (uint32_t p = 0u; p < count; ++p)
                    area += screen.Pixels(drawn[p], quadScale);
                // What does not fit is drawn smaller and denser. What still does not fit at the smallest size fades out, up to
                // twice the pixels that are left, so that nothing jumps on the way through the smoke.
                const float shrink = fminf(fmaxf(sqrtf(fmaxf(areaLeft, 1.0f) / fmaxf(area, 1.0f)),
                                                 glow ? kMinGlowShrink : kMinParticleShrink), 1.0f);
                quadScale *= shrink;
                alphaLayers = 1.0f / shrink;
                area *= shrink * shrink;
                shown *= fminf(fmaxf(2.0f - area / fmaxf(areaLeft, 1.0f), 0.0f), 1.0f);
                if (shown < kMinVisibleFade)
                    continue;
                areaLeft -= area;
            }

            static bool seen[kMaxParticleQuads];
            const int save = gPartSave.get();
            uint32_t inPicture = count;
            if (save > 0)
            {
                const float reach = save == 3 ? 0.0f : quadScale;
                inPicture = 0u;
                for (uint32_t p = 0u; p < count; ++p)
                {
                    seen[p] = ParticleInPicture(view, drawn[p].center, drawn[p].scaleX * reach, drawn[p].scaleY * reach);
                    inPicture += seen[p] ? 1u : 0u;
                }
            }
            if (save != 1)
            {
                for (uint32_t p = 0u; save > 1 && p < count; ++p)
                    CheckLeftOut(seen[p], drawn[p], quadScale, screen);
                memset(seen, 1, count * sizeof(seen[0]));
                inPicture = count;
            }
            if (inPicture == 0u)
                continue;

            // The vertices are in world space; the shader takes the matrix only for the light: the sun shines on the quads by
            // its height over the node's own up axis. The tilted red glow at the first camp gets no sun at all.
            // The renderer turns DLIGHT_DIR/DSKY_DIR into that space at submit (LocalizeLight): do not turn them here too.
            r->SetObjectMatrix(instance.world);
            r->SetMaterial(material);
            const bool toned = exposure > 0.0f && !glow && mean && gSmokeTone.get() > 0;
            const bool glowToned = exposure > 0.0f && glow && mean && gGlowTone.get() > 0;
            SmokeLight light;
            if (toned || glowToned)
                light.Set(r, instance, center, view.eye, mean, exposure);

            const uint32_t firstQuad = pack->frameSlot * kMaxParticleQuads + quads;
            ParticleVertex* v = vertices + firstQuad * 4u;
            if (shade)
            {
                const Vec3f sun = SunOnNode(instance);
                for (uint32_t p = 0u; p < count; ++p)
                {
                    const Vec3f& at = drawn[p].center;
                    const float depth = (at.x - view.eye.x) * view.forward.x + (at.y - view.eye.y) * view.forward.y +
                                        (at.z - view.eye.z) * view.forward.z;
                    const Vec3f left = LightLeftInShade(now.skyColor, sun, shade->Lit(at, depth));
                    drawn[p].color[0] *= left.x;
                    drawn[p].color[1] *= left.y;
                    drawn[p].color[2] *= left.z;
                }
            }
            for (uint32_t p = 0u; p < count; ++p)
            {
                drawn[p].color[3] = Denser(merge.Alpha(drawn[p].color[3]), alphaLayers) * shown;
                if (ofVehicle && limitVehicles)
                {
                    drawn[p].color[3] *= puffs[p];
                    if (puffs[p] <= 0.0f)
                        drawn[p].scaleX = drawn[p].scaleY = 0.0f; // covers nothing
                }
            }
            bool screened = glowToned && gGlowTone.get() > 1; // BlendMode::Smoke
            if (glowToned && count > 0u)
            {
                if (screened)
                    light.ScreenGlow(drawn, count, view.forward, quadScale, seen);
                else
                    light.Glow(drawn, count, ParticleLayers(drawn, count, view.forward, quadScale, 32u));
            }
            const float layers = toned ? ParticleLayers(drawn, count, view.forward, quadScale) : 1.0f;
            float full = 0.0f; // of an emitter with smoke brighter than white, so that its quads need only one blending
            if (toned && gSmokeTone.get() > 1)
            {
                for (uint32_t p = 0u; p < count; ++p)
                {
                    float lit[3];
                    light.Lit(drawn[p].color, lit);
                    full = fmaxf(full, 4.0f * (fmaxf(lit[0], fmaxf(lit[1], lit[2])) - 1.0f));
                }
                full = fminf(full, 1.0f);
                screened = full > 0.0f;
            }
            Vec3f sky = {0.0f, 0.0f, 0.0f};
            if (toned && gSmokeTone.get() > 1 && (screened || ofVehicle))
            {
                sky = SkyBehind(center, view.eye, exposure);
                if (ofVehicle) // dark smoke in front of a sky brighter than white: see SmokeBehind
                    full = fmaxf(full, fminf(fmaxf(4.0f * (fmaxf(sky.x, fmaxf(sky.y, sky.z)) - 1.0f), 0.0f), 1.0f));
                screened = full > 0.0f;
            }
            const SmokeBehind behind(sky, ofVehicle);
            for (uint32_t p = 0u; p < count; ++p)
            {
                if (!seen[p])
                    continue;
                ParticleQuad& q = drawn[p];
                const float sx = q.scaleX * quadScale;
                const float sy = q.scaleY * quadScale;
                if (toned && sunShines)
                {
                    float lit[3];
                    light.Lit(q.color, lit);
                    sunSmoke.Add(q.center, view.eye, 0.5f * fmaxf(fabsf(sx), fabsf(sy)), lit, q.color[3] * light.opacity, distance);
                }
                float cover = 0.0f;
                if (toned && screened)
                    cover = light.Screen(q.color, layers, behind, full);
                if (toned && (screened || light.Tone(q.color, layers)))
                    perf::Count(perf::kCntSmokeToned);
                if (g_countPixels)
                    approxPixels += static_cast<uint32_t>(screen.Pixels(q, quadScale));
                for (uint32_t k = 0u; k < 4u; ++k, ++v)
                    *v = {{q.center.x, q.center.y, q.center.z},
                          {q.color[0], q.color[1], q.color[2], q.color[3]},
                          {sx, sy, q.rotation},
                          kUserConstantRegister + static_cast<float>(k) + cover};
            }
            quads += inPicture;

            EngineMesh& mesh = pack->meshes[pack->frameSlot][draws];
            mesh = EngineMesh();
            mesh.stream0 = pack->vb;
            mesh.indices = pack->ib;
            mesh.primType = PrimitiveTriangleList;
            mesh.shaderId = kShaderIdParticle;
            mesh.minVertexIndex = static_cast<uint16_t>(firstQuad * 4u);
            mesh.numVertices = inPicture * 4u;
            mesh.startIndex = firstQuad * 6u;
            mesh.primCount = inPicture * 2u;
            mesh.stride = static_cast<uint16_t>(sizeof(ParticleVertex));
            mesh.smokeBlend = screened ? 1u : 0u;

            cur.setKind(1u);
            cur.setVariant(RetailSceneVariant());
            cur.setSort(2u, 0u, 0u);
            cur.setDepthKey(distance);
            cur.setFeatureMaskOr(1u);
            cur.setFeatureMaskAnd(1u);
            cur.setRenderFlags(static_cast<uint16_t>(flag::kDepthTest | flag::kColorRGB | flag::kColorAlpha | flag::kBlend |
                                                     flag::kAlphaTestOff));
            if (r->EnqueueDrawItem(&mesh, 0u) >= 0)
                ++draws;
        }
    }
    if (vertices)
    {
        gxm::UnlockVertexBuffer(pack->vb);
        if (uint8_t* user = static_cast<uint8_t*>(r->AcquireStateBlock(kUserConstantBlock)))
            memcpy(user + 0x10u, savedUser, sizeof(savedUser));
    }
    cur.setKind(savedKind);
    cur.setVariant(savedVariant);
    cur.setSort(savedSort[0], savedSort[1], savedSort[2]);
    cur.setDepthKey(savedDepthKey);
    cur.setFeatureMaskOr(savedMaskOr);
    cur.setFeatureMaskAnd(savedMaskAnd);
    cur.setRenderFlags(savedFlags);
    g_lastParticleStats = {draws, quads, approxPixels, left};
    if (sunSmoke.weight > 0.0f)
        g_sunThroughSmoke = {gSunTone.get() == 2 || gSunTone.get() == 4 ? SunThroughThinSmoke(sunSmoke.through, SunGreenToRed(now, view.eye)) : sunSmoke.through,
                             {sunSmoke.light[0] / sunSmoke.weight, sunSmoke.light[1] / sunSmoke.weight, sunSmoke.light[2] / sunSmoke.weight},
                             sunSmoke.nearest, gSunTone.get() > 2, gSunTone.get() > 4};
    return draws;
}

#else

float WorldParticleSight() { return 0.0f; }
bool WorldParticleViewSteps() { return false; }

#endif // __vita__

} // namespace fuelgx
