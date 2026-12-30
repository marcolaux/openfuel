// The vehicle the player drives in a race that admits only some (AddMissionNeededVehicle). Asked of the table of the vehicles, so
// that only this one is loaded.
#pragma once

#include "fuelgx/ingame_hud_menu.h"
#include "fuelgx/menu_screens.h" // kDamoclesMesh

namespace fuelgx
{

// `own`: the player's vehicle, which stays when there is no rule, when it fits and when no other one does. Else the first of the
// player's that fits, else the first of all. `spec(i)`: the vehicle in the table or nullptr; `owned(i)`: it belongs to the player.
template <typename SpecOf, typename Owned>
uint32_t VehicleForRace(const MissionNeededVehicleInfo* needed, uint32_t own, uint32_t count, bool damoclesRace, const SpecOf& spec,
                        const Owned& owned)
{
    if (!needed || count == 0u)
        return own;
    const auto* const mine = spec(own);
    if (DoesVehicleMatchMissionRequirement(*needed, mine ? mine->vehClass.c_str() : "", mine ? mine->terrainType.c_str() : "",
                                           mine ? mine->meshId.c_str() : nullptr))
        return own;
    for (const bool onlyOwned : {true, false})
        for (uint32_t i = 0u; i < count; ++i)
        {
            if (onlyOwned && !owned(i))
                continue;
            const auto* const may = spec(i);
            if (may && (damoclesRace || ConstZounaNameId(may->meshId.c_str()) != kDamoclesMesh) &&
                DoesVehicleMatchMissionRequirement(*needed, may->vehClass.c_str(), may->terrainType.c_str(), may->meshId.c_str()))
                return i;
        }
    return own;
}

} // namespace fuelgx
