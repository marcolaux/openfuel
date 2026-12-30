#pragma once
// The darkening of the ground under the player's car: a box fixed to the chassis that keeps sky light away.
//
// Evidence: the constructor at 0x005CC410 spawns the light object OMBREVOITURES (Omni_Z in USA1.DPC) for the car and
// gives it the half sizes of the car's named box CAR_OCCLUSION, or of DURL + 0.75 m, or 0.75 m (0x005CC5AF). In the D3D9
// trace of the first camp the box of BUGGY_OFF_3 is 1.336 x 1.299 x 2.462 m = DURL (.586, .549, 1.712) + 0.75, centred on
// the chassis origin. `bOmni` of ground.phl and scat_mesh.phl: occlusion *= 1 - f(x) f(y) f(z), f = light texture along
// each box axis. Only the player's car has one in the trace.
#include <stdint.h>

#include "fuelgx/renderer.h"

namespace fuelgx
{

constexpr uint32_t kCarOcclusionBitmap = 0x5607EA53u; // light texture of OMBREVOITURES, 128 x 32

// The box as OMNI_0_WORLDTOLOCAL: three rows (axis, offset) that map a world position to -1 .. 1 inside.
struct CarOcclusionBox
{
    float rows[3][4] = {};
    Vec3f half = {0.0f, 0.0f, 0.0f}; // 0 = no box

    bool Touches(const Vec3f& boundsMin, const Vec3f& boundsMax) const; // may say yes next to a corner
};
CarOcclusionBox MakeCarOcclusionBox(const Mat4& chassisWorld, const Vec3f& half);

#ifdef __vita__
// Sets the box of this frame; `bitmap` is 0 while the light texture is not resident, then there is none.
void SetCarOcclusion(const CarOcclusionBox& box, uint32_t bitmap);
bool CarOcclusionTouches(const Vec3f& boundsMin, const Vec3f& boundsMax);
// Turns the box on or off for the following draws; switch it off after them. On releases the state blocks that share
// registers with the light, a bone palette for example.
void UseCarOcclusion(Renderer* r, bool on);
#endif

} // namespace fuelgx
