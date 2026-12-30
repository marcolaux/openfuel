// fuelgx/snow_tank.h
//
// Falling snow as the original draws it (SpecialEffectsSnowTank_G, 0x005DFBD0): 12,000 flakes at fixed places of a box that the vertex
// program snow.vhl:vh_snow wraps around a point ahead of the camera, so that nothing is moved here but the way they have fallen.
// It falls wherever the camera is while the weather has snow; the original knows no roof, tunnel or menu that stops it.
#pragma once

#include <stdint.h>

#include "fuelgx/renderer.h"
#ifdef __vita__
#include "fuelgx/gxm_targets.h"
#endif

namespace fuelgx
{

struct SpecialEffectsVertex;

constexpr uint32_t kSnowFlakes = 12000u;      // 0x005BBBBC; the share of the amount of snow is drawn (0x005DE850)
constexpr uint32_t kSnowConstantVectors = 7u; // C_USER0..C_USER6
constexpr float kSnowBoxHalf = 17.0f;         // Param 5009, metres

struct SnowTank
{
    Vec3f fallen = {0.0f, 0.0f, 0.0f}; // way so far, in half boxes
};

// `wind` in m/s, `amount` 0..1.
void StepSnowTank(SnowTank* tank, float amount, const Vec3f& wind, float dt);

// Flakes to draw of `flakes` at this amount.
uint32_t SnowFlakeCount(float amount, uint32_t flakes);

// 4 vertices for each flake, the same ones in every run.
constexpr uint32_t kSnowFlakeSeed = 0x534E4F57u;
// Returns the seed for the flakes behind these.
uint32_t FillSnowFlakes(SpecialEffectsVertex* out, uint32_t flakes, uint32_t seed = kSnowFlakeSeed);

// C_USER0..C_USER6 of vh_snow; `forward` is the view direction, a unit vector.
void SnowConstants(const SnowTank& tank, const Vec3f& wind, const Vec3f& eye, const Vec3f& forward, float out[kSnowConstantVectors][4]);

#ifdef __vita__

struct GxmVehicleEffects;

struct GxmSnowTank
{
    VertexBuffer* vertices = nullptr;
    IndexBuffer* indices = nullptr;
    EngineMesh mesh;
    uint32_t flakes = 0u, ready = 0u, seed = kSnowFlakeSeed; // filled over some pictures
    bool failed = false; // no memory for them
};

// With the atlas of the vehicles' effects, which has the flake. The buffers come with the first snow. Returns the flakes.
uint32_t DrawSnowTank(Renderer* r, GxmSnowTank* pack, const GxmVehicleEffects& effects, const SnowTank& tank, float amount,
                      const Vec3f& wind, const Vec3f& eye, const Vec3f& forward, bool receiveShadows);
void ReleaseGxmSnowTank(Renderer* r, GxmSnowTank* pack);

#endif // __vita__

} // namespace fuelgx
