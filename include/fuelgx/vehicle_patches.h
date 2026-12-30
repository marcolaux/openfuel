// fuelgx/vehicle_patches.h
//
// The dark patches on the ground under other vehicles (FakeShadows_G): a large one under the whole vehicle (0x005D8420) and
// a small one under each wheel (0x005D86B0). The player's own vehicle has none in the original. docs/VEHICLE_EFFECTS.md
#pragma once

#include <stdint.h>

#include "fuelgx/vehicle_effects.h"

namespace fuelgx
{

constexpr uint32_t kMaxPatchVehicles = 32u, kPatchWheels = 4u;
constexpr uint32_t kMaxPatchQuads = 64u; // The whole vehicles come first
constexpr float kPatchReach = 200.0f, kWheelPatchReach = 20.0f; // Metres from the camera
constexpr uint32_t kPatchBitmapLinkId = 0x4E0FD356u;            // 128 x 128, material FAKESHADOW: black, only the opacity differs

struct PatchVehicle
{
    uint32_t slot = 0u; // Always the same for a vehicle, below kMaxPatchVehicles
    const VehicleState* state = nullptr;
    const VehicleModel* model = nullptr;
    const float* params = nullptr; // VehiclePP values by number
    bool simulated = false;        // Else it moves along its way with all wheels on the ground
};

struct VehiclePatches
{
    // Fading in, 0..1; 0 as soon as there is no patch
    float whole[kMaxPatchVehicles] = {};
    float wheel[kMaxPatchVehicles][kPatchWheels] = {};
};

struct PatchFrame
{
    Vec3f eye = {0.0f, 0.0f, 0.0f}, view = {0.0f, 0.0f, 1.0f};
    float fog = 0.0f;           // Of the weather, 0..1
    float dt = 0.0f;
    float reach = kPatchReach;  // Of the large patches; the small ones end at 20 m at the latest
};

// Fades the patches and writes four vertices (corners as FillQuadIndices has them) for each that may be seen; room for
// kMaxPatchQuads * 4. Returns the quads.
uint32_t PackVehiclePatches(VehiclePatches* patches, const PatchVehicle* vehicles, uint32_t count, const PatchFrame& frame,
                            SkidTrailVertex* out);

} // namespace fuelgx
