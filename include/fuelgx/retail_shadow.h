#pragma once
// The four sun shadow slices of the retail engine.
//
// Evidence: D3D9 trace of the first camp (seven frames; tests/retail_shadow_test.cpp has the numbers).
//   * Slice n covers the view frustum between the split distances 0.999 / 17.5 / 77.5 / 315 / 1600 m (0x00A05240). Its
//     rectangle is the bounding box of the eight frustum corners in light space; slices 1 - 3 are enlarged by 5 %.
//   * Depth: 1e-4 per metre towards the light, 0 lies 0.1 m below the lowest corner, larger = nearer to the light. The
//     light camera stands 10 km up the light direction.
//   * One atlas column, slice n at v = n / 4. Every frame redraws slice 0 and one of 1 - 3; the others keep the matrix
//     they were drawn with.
//   * SHADOWMAP_VERTEX_ADDBIAS per slice: 9.9, 36, 142.5 and 771 / 256 m for 1024 texels.
//   * Casters: ground, meshes, skinned meshes, near trees and bushes (slices 1 - 3), far tree cards (2, 3); no grass.
//
// Use by the drawing code of a frame (all casters before the main scene):
//     uint32_t mask = BeginRetailShadows(r, &shadows, cameraWorld, projection, light.lightDir, enabled);
//     for n in mask: { WorldCullView v = BeginRetailShadowSlice(r, &shadows, n, mainView);  <enqueue functions with v> }
//     EndRetailShadows(r, &shadows);
// Between Begin/End of a slice every queued draw becomes a caster: the queue replaces variant, target, sort and depth
// state and drops blended draws. An enqueue function therefore needs no shadow code, only a WorldCullView to cull with.
#include <math.h>
#include <stdint.h>

#include "fuelgx/renderer.h"
#ifdef __vita__
#include "fuelgx/gxm_targets.h"
#endif

namespace fuelgx
{

struct WorldCullView;

constexpr uint32_t kShadowSliceCount = 4u;
constexpr float kShadowSplits[kShadowSliceCount + 1u] = {0.999f, 17.5f, 77.5f, 315.0f, 1600.0f};
// Retail uses 1024 for a 1800 x 1169 picture; 512 gives the same number of shadow texels per pixel at 960 x 544.
constexpr uint32_t kShadowSliceTexels = 512u;
constexpr uint32_t kRetailShadowSliceTexels = 1024u;
constexpr float kShadowDepthPerMeter = 1e-4f;

struct RetailShadowSlice
{
    bool valid = false;
    Vec3f eye = {0.0f, 0.0f, 0.0f}; // main camera it was fitted for; the numbers below are relative to it
    Vec3f right = {1.0f, 0.0f, 0.0f}, up = {0.0f, 1.0f, 0.0f}, toLight = {0.0f, 0.0f, 1.0f};
    float minX = 0.0f, maxY = 0.0f; // upper left corner in light space, metres
    float width = 1.0f, height = 1.0f;
    float minDepth = 0.0f;          // light space depth stored as 0
    uint32_t rows = kShadowSliceTexels; // of the atlas; more than a quarter only when the slices below are not in use
};

// Fits slice `index` to the camera. `cameraWorld`: rows right, up, forward, eye; `projection`: m[0], m[5] = 1 / tan.
void FitRetailShadowSlice(uint32_t index, const Mat4& cameraWorld, const Mat4& projection, const Vec3f& toLight,
                          RetailShadowSlice* out);

// Texels that lie still on the ground while the camera moves and turns, so that the edges of shadows do not swim.
struct RetailShadowGrid
{
    bool valid = false;
    Vec3f anchor = {0.0f, 0.0f, 0.0f}; // corner of a texel, not far from the camera: the light turns about it with the clock
    float texelX = 0.0f, texelY = 0.0f;
};
// Lays a fitted slice on the grid. `groundTexel`: metres of level ground per texel, in both directions: a low sun stretches a
// texel along its light, so the slice takes more rows then, `maxRows` at most. Larger only where the slice does not fit otherwise.
void SnapRetailShadowSlice(RetailShadowSlice* slice, RetailShadowGrid* grid, float groundTexel, uint32_t maxRows);

// gShadowMatrices.Slices[index].Mat: three rows (u, v, depth) times (camera space position, 1).
void RetailShadowViewToAtlas(const RetailShadowSlice& slice, uint32_t index, const Mat4& cameraWorld, float rows[3][4]);

// Depth in the atlas (plane[0] * u + plane[1] * v + plane[2]; u, v: 0 to 1 over the slice's columns and over 2 * kShadowSliceTexels rows)
// 3 m below the ground, which is taken as the plane through `at` (world, under the player's car) with `normal`. What a caster
// leaves lower than that is no object, but a face edge-on to the light that its bias has pushed away. plane[3]: how much more
// depth the ground itself has. plane[4], [5]: u and v of `at`, [6], [7]: metres per u and v; near the car the plane is the
// ground, so there nothing below it counts (kHdrShadowSoft).
void RetailShadowFloor(const RetailShadowSlice& slice, const Vec3f& at, const Vec3f& normal, float plane[8]);
// The third row of RetailShadowViewToAtlas for the blurred copy: metres above that ground, towards the light.
void RetailShadowSoftRow(const float rows[3][4], const float plane[4], float out[4]);

// What of slice 0 the camera can see: the outline of its view up to the end of the slice, with the margin of the blur and of the
// filtered read, as a convex polygon in u and v (as for RetailShadowFloor), a few texels beyond the slice where the view ends at its
// edge. About three fifths of the slice. Returns the number of corners.
constexpr uint32_t kMaxShadowOutline = 16u;
constexpr uint32_t kMaxShadowMask = 32u;
uint32_t RetailShadowOutline(const RetailShadowSlice& slice, const Mat4& cameraWorld, const Mat4& projection, float out[kMaxShadowOutline][2]);

// The same of what can lie in the shadow (`shadowmask`): the camera's view above the height `lowest`, for below the lowest ground near by nothing
// is seen. Wider by what the blur reads. In CR2 two fifths of the slice, and what the trees draw beside it is a half of all they draw.
// -INFINITY: the whole view. Corners along x of the slice to the right first; 0: no outline.
uint32_t RetailShadowMask(const RetailShadowSlice& slice, const Mat4& cameraWorld, const Mat4& projection, float lowest,
                          float out[kMaxShadowMask][2]);
// Planes along the light through its edges for `view`, so that casters are left out whose shadow falls beside it. `view` of slice 0.
void AddShadowMaskPlanes(const RetailShadowSlice& slice, const float (*mask)[2], uint32_t count, WorldCullView* view);

// Camera and projection of the caster pass. Depth is prepared for the clip fix-up z' = 2z - w (ZClip::MinusWToW), after
// which the shader writes the retail depth.
void RetailShadowCamera(const RetailShadowSlice& slice, Mat4* cameraWorld, Mat4* projection);

// SHADOWMAP_VERTEX_ADDBIAS, scaled to the texel size used here.
float RetailShadowAddBias(uint32_t index);

// The tunable "shadowslices" (1 - 4) is the number of slices in use; shadows end at kShadowSplits[count].
// gShadowSliceDist for it: the split distances, and for fewer than four slices a fade over the last quarter of the
// range. Slices not in use get the matrix of the last one in use, so the shader needs no other change.
void RetailShadowSliceDistances(uint32_t count, float out[4]);

struct RetailShadows
{
    RetailShadowSlice slices[kShadowSliceCount];
    uint32_t next = 1u; // slice 1 - 3 to redraw in this frame
    uint32_t frame = 0u;
    RetailShadowGrid grid; // of slice 0
    float lowest = -INFINITY; // height below which nothing is seen near the camera (RetailShadowMask)
    float mask[kMaxShadowMask][2] = {};
    uint32_t maskCorners = 0u;
    Vec3f groundAt = {0.0f, 0.0f, 0.0f}, groundNormal = {0.0f, 0.0f, 0.0f}; // under the player's car; no normal: from the camera
#ifdef __vita__
    TargetDescriptor targets[kShadowSliceCount] = {};
    Mat4 cameraWorld = {};
    Mat4 projection = {};
    bool active = false;
#endif
};

// Chooses and fits the slices of this frame: slice 0, and in every `every`th frame the next of slices 1 to count - 1.
// Slices never drawn before are all included, slices from `count` on are neither fitted nor drawn.
uint32_t StepRetailShadows(RetailShadows* s, const Mat4& cameraWorld, const Mat4& projection, const Vec3f& toLight,
                           uint32_t count = kShadowSliceCount, uint32_t every = 1u);

// Of `mask`: the slices that plants or ground are drawn into. In the original (0x00A05280) the same kinds cast in slices 0 and 1, all kinds
// of slices 2 and 3 among them: `near` false leaves slice 0 out all the same, `farSlice` leaves only that one.
constexpr uint32_t ShadowSlicesWithLand(uint32_t mask, bool near, bool farSlice)
{
    return mask & (near ? ~0u : ~1u) & (farSlice ? 1u : ~0u);
}

#ifdef __vita__
// Fits the slices, uploads the receiver constants (state blocks 5 and 6) and switches the shadow map on or off. Returns
// the mask of slices to draw, 0 when disabled.
uint32_t BeginRetailShadows(Renderer* r, RetailShadows* s, const Mat4& cameraWorld, const Mat4& projection,
                            const Vec3f& toLight, bool enabled);
bool ShadowMaskOn(); // tunable shadowmask: RetailShadows::lowest is wanted before BeginRetailShadows
// Of `mask`: the slices that the plants and the ground are drawn into (`landnear` for slice 0; `farslice` leaves them out of slice 1).
uint32_t RetailShadowPlantMask(uint32_t mask);
uint32_t RetailShadowGroundMask(uint32_t mask);
WorldCullView BeginRetailShadowSlice(Renderer* r, RetailShadows* s, uint32_t index, const WorldCullView& mainView);
// Pure CPU computation of a slice's WorldCullView without mutating Renderer state (safe before parallel dispatch).
WorldCullView ComputeRetailShadowSliceView(const RetailShadows& s, uint32_t index, const WorldCullView& mainView);
// Re-activates an already-cleared shadow slice on the renderer without queuing a duplicate atlas clear.
void ResumeRetailShadowSlice(Renderer* r, RetailShadows* s, uint32_t index);
// Retail ADDBIAS (`carbias` percent of it) for the following casters of the slice. The bias grows with 1 / cos^2: scaled to the larger
// texels it pushes parts as thin as an exhaust or a crossbar out of their own shadow. Only for vehicles in slice 0.
void UseThinCasterBias(Renderer* r, uint32_t index);
void EndRetailShadows(Renderer* r, RetailShadows* s);
#endif

} // namespace fuelgx
