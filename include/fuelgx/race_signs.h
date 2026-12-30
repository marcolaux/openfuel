// fuelgx/race_signs.h
//
// The signs of a race: start signs in free ride, start and finish signs, checkpoint flags and lights during it
// (docs/WORLD_OBJECTS.md, "The objects at the gates of a race"). All are models of USA1.DPC, found by the names the original asks for.
#pragma once

#include <cstdint>
#include <vector>

#include "fuelgx/race_rtc.h"
#include "fuelgx/world_scene.h"

namespace fuelgx
{

enum class RaceSign : uint8_t // in the order of 0x004F8680
{
    StartMiddle,
    StartLeft,
    StartRight,
    FinishMiddle,
    FlagLeft,
    FlagRight,
    FlagLeft02,
    FlagRight02,
    Light,
    Count
};

constexpr uint32_t kRaceSignCount = static_cast<uint32_t>(RaceSign::Count);
const char* RaceSignName(RaceSign sign);

struct RaceSignModels // Lod_Z links, 0 = not in the archive
{
    uint32_t lod[kRaceSignCount] = {};
};

struct RaceSignWorld
{
    void* user = nullptr;
    // Height of the ground or of the object under a point
    float (*ground)(void* user, const Vec3f& at) = nullptr;
};

// Signs of a race that can be started here, seen in free ride (0x004F83D0). `halfWidth`: half the road, RaceGateHalfWidth.
void AddStartSigns(const RaceSignModels& models, const Vec3f& start, const Vec4f& rotation, float halfWidth,
                   const RaceSignWorld& world, std::vector<MovedObjects::Piece>* out);

// All signs of the race that is being driven (0x004F73B0). `startHalfWidth` as above.
void AddRaceSigns(const RaceSignModels& models, const RaceCourse& course, uint32_t nextGate, float startHalfWidth,
                  const RaceSignWorld& world, std::vector<MovedObjects::Piece>* out);

} // namespace fuelgx
