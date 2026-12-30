// The haze of RetailScatter for a whole object at once: an affine function of the place in the world, worked out once per object
// and picture, in place of the formula in every vertex (about 100 of the 190 to 220 instructions of a vehicle's vertex). All parts of an
// object share the function, so there are no seams between them. In thick fog and near the camera the haze is far from affine:
// there the object keeps the formula (HazeFit::error against the limit).
#pragma once

#include <stdint.h>

#include "fuelgx/retail_light.h"

namespace fuelgx
{

struct HazeBox
{
    Vec3f at;      // the middle, in the world
    Vec3f half[3]; // from there to three of its sides
};

struct HazeFit
{
    // Rows 0 - 2 extinction, 3 - 5 inscatter: dot(row, {x, y, z, 1}) of a place in the world
    float rows[6][4];
    float error; // most that a corner of the box can be off, in steps of 255 on the screen
};
void FitHaze(const RetailLight& light, const Vec3f& eye, float exposure, const HazeBox& box, HazeFit* out);

// The picture that is being queued. `exposure`: what the light is multiplied by before the tone curve (postfx::ShownExposure).
void BeginObjectHaze(const RetailLight& light, const Vec3f& eye, float exposure);
void EndObjectHaze();
// `carhaze`: the largest error in steps with which vehicles and riders take it, 0: never.
int VehicleHazeLimit();
inline bool ObjectHazeWanted() { return VehicleHazeLimit() > 0; }

// The rows for the draws that are queued now, or null. They stay until the picture after next is begun.
const float* CurrentObjectHaze();

// The draws queued while it lives belong to one object. An equal box shares the rows of the one before it (a rider and its vehicle).
// `who` is the object from picture to picture: one that has the formula takes the rows only below kHazeMargin of the limit and then keeps
// them up to the limit, so it does not go to and fro.
constexpr float kHazeMargin = 0.75f;
class HazeScope
{
public:
    HazeScope(const HazeBox& box, int limit, const void* who);
    explicit HazeScope(decltype(nullptr)); // a part that is not where its object is
    ~HazeScope();
    HazeScope(const HazeScope&) = delete;
    HazeScope& operator=(const HazeScope&) = delete;

private:
    const float* before_;
};

struct ObjectHazeCounts
{
    uint32_t taken = 0u, refused = 0u; // objects
    uint32_t changed = 0u;             // from one to the other since the picture before
    float worst = 0.0f;                // error of those taken
};
ObjectHazeCounts TakeObjectHazeCounts();

} // namespace fuelgx
