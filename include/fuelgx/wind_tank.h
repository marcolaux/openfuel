// fuelgx/wind_tank.h
//
// What strong wind carries along, as the original draws it: leaves (SpecialEffectsWindTank_G, 0x005E4560) and branches and rubbish
// (SpecialEffectsTornadoDebris_G, 0x005E71A0), each at fixed places of a box that wind.vhl wraps around a point ahead of the camera, and from
// 10 m/s on large puffs of dust that blow through the view (0x005E4D00). They go by the wind with its gusts (weather_wind.h) alone.
#pragma once

#include <stdint.h>

#include "fuelgx/renderer.h"
#ifdef __vita__
#include "fuelgx/gxm_targets.h"
#endif

namespace fuelgx
{

struct SpecialEffectsVertex;

constexpr uint32_t kWindLeaves = 256u, kWindDebris = 512u; // 0x005BB865, 0x005BB680
constexpr uint32_t kWindConstantVectors = 3u;              // C_USER0..C_USER2
constexpr float kWindBoxHalf = 70.0f;                      // Param 5273, 5503, metres
constexpr uint32_t kMaxWindDust = 48u;                     // puffs alive: at most 12 every .8 s, for 2 s
constexpr uint32_t kWindDustColumns = 5u, kWindDustRows = 4u; // pieces of a puff
constexpr uint32_t kMaxWindDustQuads = 320u; // in one picture; 240 are the most that 9,000 steps of a full wind showed
constexpr float kWindDustSoft = 50.0f; // sfx.phl:ph_soft_large: metres from a puff to what is behind it until it is as thick as it can be

struct WindTank
{
    Vec3f leaves = {0.0f, 0.0f, 0.0f}, debris = {0.0f, 0.0f, 0.0f}; // way so far, in half boxes
};

// The share of the leaves and of the debris that is drawn in a wind of `mps` (0x005BBCB0).
struct WindShares
{
    float leaves = 0.0f, debris = 0.0f;
};
WindShares WindSharesAt(float mps);

// Leaves thin out from 35 m above the ground on and are gone at 70 m (0x005E4906).
uint32_t WindLeafCount(float share, float metresAboveGround, uint32_t leaves);

struct WindDust
{
    struct Puff
    {
        Vec3f at = {0.0f, 0.0f, 0.0f}, velocity = {0.0f, 0.0f, 0.0f};
        float age = 0.0f, size = 0.0f, roll = 0.0f, alpha = 0.0f; // size: half a side, metres
    };
    Puff puffs[kMaxWindDust];
    uint32_t count = 0u; // the first ones are alive
    float wait = 0.0f;   // seconds to the next ones
    uint32_t random = 0x44555354u;
};

// One step of the game. `vehicleSpeed` of the player's vehicle, m/s: the original lets things fly faster while it drives faster.
void StepWindTank(WindTank* tank, const Vec3f& wind, float vehicleSpeed, float dt);

// `one`: one puff in place of so many of the original's, as much thicker; 1 the original's, 0 none.
void StepWindDust(WindDust* dust, const Vec3f& wind, const Vec3f& eye, const Vec3f& forward, uint32_t one, float dt);

// 4 vertices for each piece, the same ones in every run; one of the four pictures side by side for each.
void FillWindPieces(SpecialEffectsVertex* out, uint32_t pieces, uint32_t seed);

using WindGroundFn = float (*)(float x, float z, void* user); // height of the ground

// The puffs that can be before the camera, each cut into pieces of 4 vertices: from the ground up, thicker the farther the ground behind it is,
// as the original does with the depth of the picture (which is not in memory yet while the port draws). Where the puff meets the ground it is
// gone. At most `maxQuads`; returns how many.
uint32_t FillWindDust(const WindDust& dust, const Vec3f& eye, const Vec3f& forward, uint32_t one, WindGroundFn ground, void* user,
                      SpecialEffectsVertex* out, uint32_t maxQuads);

// C_USER0..C_USER2 of vh_wind and vh_debris; `forward` is the view direction, a unit vector.
void WindLeafConstants(const WindTank& tank, const Vec3f& eye, const Vec3f& forward, float out[kWindConstantVectors][4]);
void WindDebrisConstants(const WindTank& tank, const Vec3f& eye, const Vec3f& forward, float out[kWindConstantVectors][4]);

#ifdef __vita__

struct GxmVehicleEffects;

struct GxmWindTank
{
    VertexBuffer* pieces = nullptr; // the leaves, then the debris
    VertexBuffer* dust[kFrameSets] = {};
    IndexBuffer* indices = nullptr;
    EngineMesh leafMesh, debrisMesh, dustMesh[kFrameSets];
    uint32_t dustQuads = 0u; // room in each of `dust`
    bool failed = false;     // no memory for them
};

// The buffers come with the first wind. Returns the quads.
uint32_t DrawWindTank(Renderer* r, GxmWindTank* pack, const GxmVehicleEffects& effects, const WindTank& tank, const WindDust& dust,
                      const Vec3f& wind, WindGroundFn ground, void* user, const Vec3f& eye, const Vec3f& forward, bool receiveShadows);
uint32_t WindDustOne(); // the tunable `winddust`
void ReleaseGxmWindTank(Renderer* r, GxmWindTank* pack);

#endif // __vita__

} // namespace fuelgx
