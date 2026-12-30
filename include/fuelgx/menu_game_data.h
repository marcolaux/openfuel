#pragma once
// What the original's menus show about the game: races, camps, vehicles, rider. Built from the retail scripts (hubinfos,
// VehiclesDef, VehiclesUnlock), the course list and the saved profile. Rules and their addresses: docs/MENUS.md.

#include "fuelgx/ai_traffic.h"
#include "fuelgx/race_results.h"
#include "fuelgx/ingame_hud_menu.h"
#include "fuelgx/menu_screens.h"
#include "fuelgx/vehicle_specs.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace fuelgx
{

// The texts of trtext/tt0N.pc as they are in the file, with their colour and line marks.
class MenuTexts
{
public:
    uint32_t Load(std::string&& file); // `TT <id> "<text>"` per line; takes the file over
    const char* Get(int32_t id) const; // null when there is none
    size_t count() const { return entries_.size(); }
    size_t bytes() const { return data_.capacity() + entries_.capacity() * sizeof(Entry); }

private:
    struct Entry
    {
        int32_t id;
        uint32_t offset;
    };
    std::string data_;
    std::vector<Entry> entries_; // sorted by id
};

struct MenuGameSources
{
    const CareerCatalog* career = nullptr;
    const PlayerProfileSave* profile = nullptr;
    const VehicleSpecDatabase* specs = nullptr;
    const MenuTexts* texts = nullptr;
    const std::vector<PlayableEvent>* events = nullptr;
    const std::vector<RaceCourse>* careerCourses = nullptr;
    const std::vector<RaceCourse>* challengeCourses = nullptr;
    const std::vector<RaceCourse>* worldCourses = nullptr; // stored in WORLD/USA1.DPC: CR1 and the circuits
    const std::vector<int32_t>* playableOfSpec = nullptr; // vehicle number per spec entry, -1 when there is no model
    const RaceCourse* running = nullptr; // the race that runs, for its gates on the map
    uint32_t nextGate = 0u;
};

// What winning a race for the first time opens. `starsBefore` is the count before this race was recorded, the profile has
// the new one. `bonusSpecs`: the vehicles the race gives and the player does not own yet; the caller hands them over.
struct RaceUnlockQuery
{
    uint32_t raceNameCrc = 0u;
    uint32_t starsBefore = 0u;
    bool won = false;
    bool firstWin = false; // won now, never before
    bool career = false;   // only career races bring out Doppler trucks and Mavericks
};
void ListRaceUnlocks(const MenuGameSources& src, const RaceUnlockQuery& query, RaceResultData* out,
                     std::vector<int32_t>* bonusSpecs);

constexpr uint32_t kMenuStartTexts = 938u; // camp names, in the order of SetHubTargetInfos

// The MAP tab (menu_map_data.cpp); the player and the GPS target are added by the game.
void BuildMenuMapData(const MenuGameSources& src, MenuMapData* out);

// Zone `hub` is an index into CareerCatalog::hubs.
void BuildMenuGameData(const MenuGameSources& src, MenuMode mode, uint32_t hub, uint32_t vehicle, MenuGameData* out);

// menu_profile_data.cpp; `data` as far as built (vehicles, driver, bonus codes).
void BuildMenuProfile(const MenuGameSources& src, const MenuGameData& data, MenuProfile* out);

// menu_profile_data.cpp; the statistic `which` (0..6) of the screen of the jumps in the game (0x005011B0).
constexpr uint32_t kLoadingStatistics = 7u;
std::string LoadingStatistic(const MenuGameSources& src, uint32_t which, bool miles);

// 0x004FE2D0: 0..12.
int32_t MenuRaceType(const RaceCourse& course);
int32_t MenuCareerTypeText(int32_t type);    // 0x00480560
int32_t MenuChallengeTypeText(int32_t type); // 0x00480EE0

// The camp of a zone is entered: it is visited, and the first three challenges of the zone are known (0x00481CD0). The others
// show up on the compass (compass_marks.h).
void VisitCamp(const CareerCatalog& career, uint32_t hub, PlayerProfileSave* profile);

// A caught challenge truck makes every challenge of its zone known (0x0057A1D0). Returns how many are new.
uint32_t RevealHubChallenges(const CareerCatalog& career, uint32_t hubNameCrc, PlayerProfileSave* profile);

// The same for whatever a truck of this kind gives: challenges, or the vista points (0x0057A060) or field liveries (0x0057A390)
// of the zone as spotted. Found they are only when the player gets there.
void RevealByTruck(const CareerCatalog& career, HubSpecialVehicleKind kind, uint32_t hubNameCrc, PlayerProfileSave* profile);

// Known to the map: found, spotted, or revealed by a truck caught (also in a profile from before "spotted" was kept). `vista` counts the "vp" points in file order, `livery` indexes CareerCatalog::vehicleLiveries.
bool IsVistaKnown(const CareerCatalog& career, const PlayerProfileSave& profile, uint32_t vista);
bool IsLiveryKnown(const CareerCatalog& career, const PlayerProfileSave& profile, uint32_t livery);

// Listed in the garage: the zone of its unlock rule is open, or it is a starter, or it is already owned.
bool IsVehicleListed(const VehicleSpecEntry& spec, const CareerCatalog& career, uint32_t stars, bool owned);

MenuOptions MenuOptionsOf(const GameOptionsState& options);
void StoreMenuOptions(const MenuOptions& menu, GameOptionsState* options);

// What the bonus code number `index` of MenuGameData::bonuses gives.
void UnlockBonus(const MenuGameSources& src, uint32_t index, PlayerProfileSave* profile);

// A new profile owns the vehicles with the rule ALWAYS that are in the garage list, and nothing else.
void GiveStarterVehicles(const MenuGameSources& src, PlayerProfileSave* profile);

// Rows of the vehicle list: spec indices in the order of the texts 3401 to 3475 (0x0047A7D0).
void ListGarageVehicles(const MenuTexts& texts, const VehicleSpecDatabase& specs, std::vector<int32_t>* out);

} // namespace fuelgx
