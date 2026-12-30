#pragma once
// Environment cube for reflections (sGlobalCube of the mesh, water and wet ground shaders).
//
// As retail: 128 x 128 x 6 RGBA16F around the camera, one face per frame in turn, with the sky dome (no sun) and the ground
// (no shadows, no water, no objects). The menu has no ground renderer; there the sky formula and a flat ground of average
// albedo are evaluated on the CPU for 32 x 32 x 6 texels, a quarter face per frame.
#include <stdint.h>

#include "fuelgx/retail_light.h"
#ifdef __vita__
#include "fuelgx/retail_ground_draw.h"
#include "fuelgx/weather_daylight.h"
#endif

namespace fuelgx
{

constexpr uint32_t kSkyCubeSize = 32u; // of the computed cube

// Direction through the centre of texel (x, y) of a face (+X, -X, +Y, -Y, +Z, -Z), not normalised.
Vec3f SkyCubeDirection(uint32_t face, uint32_t x, uint32_t y);
// Linear light arriving from `dir` at `eye`, with flat ground at groundY.
Vec3f SkyCubeRadiance(const RetailLight& light, const Vec3f& eye, float groundY, const Vec3f& dir);

#ifdef __vita__
// Menu: once per frame, shows the computed cube.
void UpdateSkyCube(Renderer* r, const RetailLight& light, const Vec3f& eye, float groundY);
// In game: once per frame, queues the next face and shows the drawn cube once all its faces are there. Between
// UploadRetailLight and the draws of the main view, whose matrices it sets again.
void EnqueueCubeFace(Renderer* r, RetailGroundRenderer* ground, GxmSkyDomePack* sky, const RetailLight& light,
                     const Vec3f& eye, const Mat4& cameraWorld, const Mat4& projection);
void ReleaseSkyCube(Renderer* r);
#endif

} // namespace fuelgx
