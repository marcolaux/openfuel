#pragma once

// The notice above the minimap (GameTsc/Interface/boussole.tsc HUB_NAME / STATUS, HUD 0x004A54B0): the name of the
// region of the island the player is in, or "OUT OF AREA", over a line that says what is being played. It shows when
// either changes, stays for three seconds and fades for one; outside every region it stays.

#include "fuelgx/ingame_hud_menu.h"
#include "fuelgx/world_terrain.h"

namespace fuelgx {

constexpr uint32_t kTextOutOfArea = 998u;
constexpr uint32_t kTextInFreeRide = 958u;
constexpr uint32_t kTextInCareerRace = 960u;
constexpr uint32_t kTextInChallenge = 5988u;
constexpr uint32_t kTextInEditedRace = 5996u;

// Region of GenWorld_Z (the original's zone table, 0x004A7F40) that holds the point; -1 when none does.
int WorldRegionAt(const GenWorldInfo& gen, float x, float z);

// Text id of the region's name: the hub of hubinfos.tsc with the same name. kTextOutOfArea for -1 or no such hub.
// The hub of `career` a region bears the name of, or -1.
int32_t WorldRegionHub(const GenWorldInfo& gen, int region, const CareerCatalog& career);
uint32_t WorldRegionNameTt(const GenWorldInfo& gen, int region, const CareerCatalog& career);

// Text id of the second line. `race`: a course is being driven.
uint32_t ZoneNoticeStatusTt(bool race, bool challenge, bool edited);

struct ZoneNotice
{
    int region = -2; // the one shown last; -2 before the first
};

// One frame of the notice. `startSec` is the time it was last (re)started, `nowSec` the clock. During a race's count
// the notice is hidden and its three seconds pass, as the original's timer runs from the start of the count: at the
// start signal only the one second of fading is left. Returns the alpha.
float StepZoneNotice(ZoneNotice* notice, int region, bool raceCountdown, float nowSec, float* startSec);

} // namespace fuelgx
