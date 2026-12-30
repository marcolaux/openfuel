#pragma once
// What the profile pages show, as MenuGameData carries it (docs/MENUS.md, "Profile"). The strings belong to the text
// table and to the career catalog; both outlive an open menu.

#include <cstdint>
#include <vector>

namespace fuelgx
{

enum class MenuList : uint8_t // Vehicles to Pilot: collection; Career, Challenges: completion
{
    Vehicles,
    Vista,
    Pilot,
    Career,
    Challenges,
    Trophies,
    Count,
};

constexpr uint8_t kLineBrightLeft = 1u, kLineBrightRight = 2u, kLineBrightBar = 4u;

struct MenuListLine
{
    const char* left = nullptr;  // null: "??????"
    const char* right = nullptr; // collection lines only; null: "??????"
    bool heading = false;        // a zone or a vehicle
    bool hasRight = false;
    uint8_t bright = 0u;         // kLine...; a heading uses kLineBrightLeft
    int8_t medal = 3;            // completion lines: 0 legend, 1 expert, 2 rookie, 3 none
};

struct MenuCount
{
    int32_t have = 0, of = 0;
};

struct MenuProfile
{
    uint32_t fuel = 0, playedSeconds = 0;
    MenuCount zones, racesFinished, racesGold, stars, challenges, vistas, gear, radars, mavericks, vehicles, liveries;
    const char* favourite = nullptr;
    float peakSpeedMps = 0.0f, longestJumpMeters = 0.0f, airSeconds = 0.0f;
    uint32_t totalMeters = 0, freeRideMeters = 0, raceMeters = 0, onRoadMeters = 0, offRoadMeters = 0;
    uint32_t heliportUses = 0, fuelDrums = 0;
    uint32_t vehicleTypes = 0, vehicleTypesAll = 0; // bit per type owned and there is (trophy "one of each type")
    std::vector<MenuListLine> lists[static_cast<int>(MenuList::Count)];
};

} // namespace fuelgx
