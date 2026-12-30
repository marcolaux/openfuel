// fuelgx/vehicle_sparks.h
//
// Sparks where the player's vehicle slides along something hard (0x005D07F0) and from the exhaust pipes at a change of gear
// and near the top speed (0x005CF2D0). Portable logic; vehicle_effects_gxm.cpp draws them. docs/VEHICLE_EFFECTS.md
#pragma once

#include <stdint.h>

#include "fuelgx/dpc_mesh.h"
#include "fuelgx/vehicle_effects.h"

namespace fuelgx
{

constexpr uint32_t kMaxSparks = 256u; // All vehicles together

struct Spark
{
    Vec3f origin = {0.0f, 0.0f, 0.0f}, velocity = origin;
    float age = 0.0f, life = 0.0f;
    float length = 0.0f;    // Of the streak behind it, metres
    float halfWidth = 0.0f; // Metres
    bool rides = false;     // Along with the player's vehicle
    bool pipe = false;      // From an exhaust: thinner, longer alive, other colour
};

struct VehicleSparks
{
    Spark sparks[kMaxSparks];
    uint32_t count = 0u; // The first ones are alive
    uint32_t peak = 0u;
    uint32_t random = 0x53504B31u;
    uint32_t seenContact = 0u; // RetailVehicleDynamics::sparkSerial
    float owed = 0.0f;         // Part of a spark that the last frame left over
    int8_t gears[kMaxEffectVehicles] = {};
};

void ResetVehicleSparks(VehicleSparks* s);

// One frame. `perBurst`: sparks for each 1/60 s of a contact, 20 in the original; 0 = none, from the pipes neither.
// A pipe throws one at a time.
// `most`: alive at once, at most kMaxSparks.
void StepVehicleSparks(VehicleSparks* s, const EffectVehicle* vehicles, uint32_t count, const EffectFrame& frame,
                       uint32_t perBurst, uint32_t most);

// Four vertices per spark in view, a streak that turns its side to the eye. Returns the quads; room for kMaxSparks. `doubled`: every corner
// twice, for the index buffer of octagons.
uint32_t PackVehicleSparks(const VehicleSparks& s, const Vec3f& eye, const Vec3f& view, SpecialEffectsVertex* out,
                           bool doubled);

} // namespace fuelgx
