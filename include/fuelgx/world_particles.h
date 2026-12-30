// include/fuelgx/world_particles.h
//
// The placed particle effects of the world (Particles_Z: camp smoke, fire, sparks, dust), simulated as the retail
// executable does: emission 0x007D2FA0, step 0x007D2560, draw 0x00841660 with scat_part.vhl / scat_part.phl.
// The data records and their parser are in world_scene.h (ParticlesDef).
#pragma once

#include <math.h>
#include <stdint.h>

#include <vector>

#include "fuelgx/world_scene.h"
#ifdef __vita__
#include "fuelgx/gxm_targets.h"
#include "fuelgx/gxm_backend.h"
#endif

namespace fuelgx
{

struct WorldParticle
{
    Vec3f pos = {0.0f, 0.0f, 0.0f};      // world space, node space with kParticleLocalSpace; without the fall
    Vec3f velocity = {0.0f, 0.0f, 0.0f};
    Vec3f swirl = {0.0f, 0.0f, 0.0f};    // direction of the sine offset, across the velocity
    float swirlAmplitude = 0.0f;
    float swirlFrequency = 0.0f;         // rad/s
    float age = 0.0f;
    float life = 1.0f;
    float scaleX = 1.0f;
    float scaleY = 1.0f;
    float rotation = 0.0f;
    float rotationSpeed = 0.0f;
    float gravity = 0.0f;
    float fallSpeed = 0.0f;
    Vec3f birthColor = {1.0f, 1.0f, 1.0f};
};

struct WorldEmitterState
{
    float time = 0.0f;
    float owed = 0.0f; // particles to emit, fraction carried over
    bool finished = false;
    float windSpeed = 1.0f; // times the speed, from the wind (kParticleWind)
    std::vector<WorldParticle> particles;
};

constexpr uint32_t kVehicleSmokeNode = 0xFFFFFF00u; // nodeLinkId of a damaged vehicle's smoke: + number * 2 + stage - 1, no node of the map

constexpr uint32_t kMaxParticleDraws = 48u;  // per frame, while the picture stands still
constexpr uint32_t kParticleDrawSlots = 64u; // and for the moment after many came into view
constexpr uint32_t kMaxParticleQuads = 512u;
constexpr uint32_t kSteadyParticleQuads = 448u; // the same for kMaxParticleQuads

// Which effects are drawn when more are in view than kMaxParticleDraws: the largest on the picture. The original draws them all
// (one pool of up to 32,000 particles, 0x007D39C0). The first ones of the list were taken before, and at the CRATER OF THE MOON
// camp the small smokes of the burnt forest left nothing for its fire.
constexpr float kParticlePlaceStep = 0.125f;  // eight frames from nothing to full, so that nothing pops
constexpr float kParticlePlaceKeeps = 1.25f;  // one without a place must be this much larger to take it

struct ParticlePlace
{
    float share = 0.0f; // of its opacity
    uint32_t frame = UINT32_MAX; // when it was last in view
    bool held = false;   // has a place, else it fades out or is gone
};

struct ParticleClaim // of an effect in view
{
    ParticlePlace* place;
    float size;
    uint32_t draws, quads;
};

// Moves the shares by one frame; `frame` grows by 1 from call to call and starts at 1. Changes the order of the claims. An effect
// that was not in view a frame before starts with its full share if it has a place: it comes in at the edge of the picture.
void SharePlaces(std::vector<ParticleClaim>* claims, uint32_t frame);

// One node with a Particles_Z object.
struct WorldParticleInstance
{
    uint32_t nodeLinkId = 0;
    const ParticlesDef* def = nullptr;
    Mat4 world = {};
    float nodeScale = 1.0f;
    float alpha = 1.0f;
    int16_t shownInRace = 0;
    uint32_t random = 1u;
    std::vector<WorldEmitterState> emitters; // as many as the def has
    Vec3f boundsMin = {0.0f, 0.0f, 0.0f};    // of the live particles with their size
    Vec3f boundsMax = {0.0f, 0.0f, 0.0f};
    uint32_t live = 0;
    float behind = 0.0f; // seconds not simulated while it was out of sight
    mutable ParticlePlace place;
};

// What the draw needs of one particle at its present age.
struct ParticleQuad
{
    Vec3f center = {0.0f, 0.0f, 0.0f}; // world space
    float color[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    float scaleX = 0.0f;
    float scaleY = 0.0f;
    float rotation = 0.0f;
};

// VertexParticle_Z (declaration 8).
struct ParticleVertex
{
    float pos[3];
    float color[4];
    float scaleXyRotation[3];
    float corner; // vertex constant register with the quad corner and its uv
};
static_assert(sizeof(ParticleVertex) == 44u, "VertexParticle_Z layout");

// Linear interpolation between the keys around `t`, the first or last key outside of them.
void SampleParticleTrack(const ParticleTrack& track, float t, float* out, uint32_t count);

// The wind of the weather for effects with kParticleWind, for the steps from now on.
void SetWorldParticleWind(const Vec3f& metresPerSecond);
void StepWorldParticles(WorldParticleInstance* instance, float dt);

// The same for an effect that nobody sees from `eye` beyond `sight` metres (0: seen from everywhere). Far outside it stands
// still; coming near it makes up for the time in coarse steps, spread over the pictures by `catchUps` (steps left for this
// picture), before it can be seen. Returns the steps made.
// `inView` false: the smoke is beside the picture or behind the camera. It then goes in steps of up to kParticleUnseenStep in
// place of one a picture, and makes up for the rest in the picture that shows it again.
uint32_t StepWorldParticlesInSight(WorldParticleInstance* instance, float dt, const Vec3f& eye, float sight, int* catchUps,
                                   bool inView = true);
constexpr float kParticleUnseenStep = 0.2f; // seconds, as the steps that make up for lost time
// Can `view` show the smoke before its next step out of view? True for one without particles.
bool WorldParticlesNearView(const WorldParticleInstance& instance, const WorldCullView& view);
constexpr float kParticleWakeMargin = 40.0f;    // metres beyond `sight` where it wakes
constexpr float kParticleSeenMargin = 5.0f;    // metres beyond `sight` where it is complete: the camera moves on before the draw
constexpr float kParticleMostBehind = 10.0f;    // seconds; a new effect starts with as many
constexpr int kParticleCatchUps = 12;           // steps a picture, of all effects
// `partdist` when effects beyond it need no simulation (`partsleep`), else 0.
float WorldParticleSight();
bool WorldParticleViewSteps(); // the tunable `partview`: effects out of view go in larger steps
// Whether a quad of this size can show in the picture or lie over a part of the sun's disc in it, however it is turned.
bool ParticleInPicture(const WorldCullView& view, const Vec3f& center, float scaleX, float scaleY);
ParticleQuad EvaluateParticle(const WorldParticleInstance& instance, const ParticleEmitterDef& def,
                              const WorldParticle& particle);

// Fits the smoke of one damaged vehicle into `most` pixels. `puffs`: the pixels of each quad, then how much is left of it (0 to 1).
// Returns the scale for all of them. Puffs right in front of the camera go first: a few of them cost more than the whole plume.
// `layers`: each puff stands for so many, for those that are missing (at least 1).
float FitVehicleSmoke(float* puffs, uint32_t count, float most, float* area, float* layers);

// How many of the quads lie over each other in the middle of one, on average, seen along `forward`; at least 1. Looks at up to
// `most` of them. `scale`: times the size of the quads.
float ParticleLayers(const ParticleQuad* quads, uint32_t count, const Vec3f& forward, float scale, uint32_t most = 8u);

// Quad draw budget for `partscale` (0..100 %): returns how many of `count` quads to draw and sets `quadScale`
// (0.5 + 0.005 * pct, so 100 % = full count and size, 50 % = half count at 0.75x size, 0 % = none).
inline uint32_t WorldParticleBudget(uint32_t count, int scalePct, float* quadScale)
{
    if (scalePct <= 0 || count == 0u)
    {
        if (quadScale)
            *quadScale = 0.0f;
        return 0u;
    }
    if (scalePct >= 100)
    {
        if (quadScale)
            *quadScale = 1.0f;
        return count;
    }
    if (quadScale)
        *quadScale = 0.5f + 0.005f * static_cast<float>(scalePct);
    const uint32_t kept = (count * static_cast<uint32_t>(scalePct) + 99u) / 100u;
    return kept > count ? count : kept;
}

// Few and large quads in place of many small ones (`partquads`): `kept` of `count`, each `scale` times as wide and high.
struct ParticleMerge
{
    uint32_t kept = 0u;
    float scale = 1.0f;
    float layers = 1.0f; // of the old quads over a place of the new ones, for each of these

    float Alpha(float alpha) const // as opaque as the quads they replace
    {
        const float a = alpha < 0.0f ? 0.0f : alpha > 1.0f ? 1.0f : alpha;
        return layers == 1.0f ? alpha : 1.0f - powf(1.0f - a, layers);
    }
};
inline ParticleMerge MergeParticles(uint32_t count, uint32_t most)
{
    ParticleMerge m;
    m.kept = count < most ? count : most;
    if (m.kept == 0u || m.kept == count)
        return m;
    const float ratio = static_cast<float>(count) / static_cast<float>(m.kept);
    m.scale = fminf(sqrtf(ratio), 1.35f);
    m.layers = ratio / (m.scale * m.scale);
    return m;
}

// Extra fade multiplier for `partdist` (0 = retail, > 0 = metres max distance with a 25% smooth fade band).
inline float WorldParticleDistanceFade(float distance, float maxDist)
{
    if (maxDist <= 0.0f)
        return 1.0f;
    if (distance >= maxDist)
        return 0.0f;
    const float start = 0.75f * maxDist;
    if (distance <= start)
        return 1.0f;
    return (maxDist - distance) / (maxDist - start);
}


#ifdef __vita__
class Renderer;
struct EngineMaterial;

constexpr uint32_t kParticleFrameSlots = FUELGX_DISPLAY_BUFFERS + 1u;

struct GxmParticlePack
{
    VertexBuffer* vb = nullptr; // kParticleFrameSlots regions, used in turn
    IndexBuffer* ib = nullptr;
    uint32_t frameSlot = 0;
    EngineMesh meshes[kParticleFrameSlots][kParticleDrawSlots]; // the queue keeps pointers until the frame is drawn
};

// nullptr = not loaded. `mean`: BitmapMean of its diffuse map, null when it is not known.
using ParticleMaterialFn = const EngineMaterial* (*)(void* user, uint32_t materialLinkId, const uint8_t** mean);

struct WorldParticleDrawStats
{
    uint32_t draws = 0u;
    uint32_t quads = 0u;
    uint32_t approxPixels = 0u;
    uint32_t left = 0u; // effects in view that found no place (SharePlaces)
};

// One draw per emitter in view. Returns the number of draws.
uint32_t EnqueueWorldParticleDraws(Renderer* r, GxmParticlePack* pack,
                                   const std::vector<WorldParticleInstance>& instances, const WorldCullView& view,
                                   int32_t activeCareerRace, ParticleMaterialFn materialFn, void* materialUser);
const WorldParticleDrawStats& LastWorldParticleStats();
void CountParticlePixels(bool on); // `approxPixels` of the next pictures: only a measurement asks for it

// The smoke in front of the sun's disc, of the last EnqueueWorldParticleDraws with directbb=1.
struct SunThroughSmoke
{
    float through = 1.0f; // of the disc's light; 1 = no smoke there
    Vec3f smoke = {};     // colour of the smoke, times the exposure
    float distance = 0.0f; // depth key of the nearest smoke there
    bool withAir = true, asSeen = true; // see SunColorThroughSmoke
};
const SunThroughSmoke& LastSunThroughSmoke();
void ReleaseParticlePack(Renderer* r, GxmParticlePack* pack);
#endif

} // namespace fuelgx
