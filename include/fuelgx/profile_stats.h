#pragma once
// What the profile pages of the original count while the game runs (docs/MENUS.md, "Profile"). Kept in the profile from
// save version 6; an older save starts at zero. Total distance, longest jump and air time were saved before and stay
// in PlayerProfileSave.

#include <cstddef>
#include <cstdint>

namespace fuelgx
{

constexpr uint32_t kProfileVehicleSlots = 128u;
constexpr size_t kProfileStatsBytes = 7u * 4u + kProfileVehicleSlots * 4u;

struct ProfileStats
{
    uint32_t playedSeconds = 0u;
    uint32_t freeRideMeters = 0u, raceMeters = 0u; // races and challenges
    uint32_t onRoadMeters = 0u, offRoadMeters = 0u;
    float peakSpeedMps = 0.0f;
    uint32_t heliportUses = 0u;
    uint32_t vehicleMeters[kProfileVehicleSlots] = {}; // by vehicle number: the favourite vehicle

    // Not saved: what has not made a whole second or metre yet.
    float restSeconds = 0.0f, restFree = 0.0f, restRace = 0.0f, restOn = 0.0f, restOff = 0.0f, restVehicle = 0.0f;
};

// Time the game has run.
void CountPlayedTime(ProfileStats& s, float seconds);
// One simulation step of driving: `meters` is what the odometer added in it.
void CountDriving(ProfileStats& s, float meters, float speedMps, uint32_t vehicle, bool inRace, bool onRoad);

void WriteProfileStats(const ProfileStats& s, uint8_t* out); // kProfileStatsBytes
void ReadProfileStats(const uint8_t* in, ProfileStats* out);

} // namespace fuelgx
