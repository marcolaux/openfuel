// fuelgx/ingame_hud_menu.h
//
// Stage E5c: Career/Hub Event Catalog (hubinfos.tsc & poi.tsc parsers), PlayableEventList builder,
// binary PlayerProfileSave persistence with IEEE CRC32 integrity check, interactive Main/Pause menu
// controller, portable player-up MapHUD radar projector with strict box clipping, and PS Vita 2D
// HUD/menu draw helpers compatible with tools/check_fuel_ingame.py visual probes.
//
// Compiles cleanly with -std=c++17 -Wall -Wextra -O2 -fno-exceptions -fno-rtti on both 64-bit host
// and 32-bit PS Vita (__vita__). Zero retail game asset bytes or strings embedded beyond event IDs
// requested by the Stage E5c specification.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "fuelgx/language.h"
#include "fuelgx/music_choice.h"
#include "fuelgx/profile_stats.h"
#include "fuelgx/dpc_loader.h"
#include "fuelgx/ingame_vehicle.h"
#include "fuelgx/physic_collision.h"
#include "fuelgx/race_rtc.h"
#include "fuelgx/renderer.h"
#include "fuelgx/vita_platform.h"
#include "fuelgx/world_terrain.h"

namespace fuelgx
{

class SharedArchiveCatalog;

// ---------------------------------------------------------------------------------------------------------
// 1. Retail Hub, Career Race, Mission Time/Fuel, Param, VehicleReq, Livery, Trophy & POI Catalog
// ---------------------------------------------------------------------------------------------------------

enum class CareerDifficulty : uint8_t
{
    Rookie      = 0, // 1 Star for 1st-place Career Race victory
    Experienced = 1, // 2 Stars for 1st-place Career Race victory
    Legend      = 2, // 3 Stars for 1st-place Career Race victory
    Count       = 3,
};

inline uint32_t CareerDifficultyStars(CareerDifficulty d)
{
    switch (d)
    {
        case CareerDifficulty::Legend:      return 3u;
        case CareerDifficulty::Experienced: return 2u;
        case CareerDifficulty::Rookie:
        default:                            return 1u;
    }
}

inline const char* CareerDifficultyLabel(CareerDifficulty d)
{
    switch (d)
    {
        case CareerDifficulty::Legend:      return "LEGEND";
        case CareerDifficulty::Experienced: return "EXPERIENCED";
        case CareerDifficulty::Rookie:
        default:                            return "ROOKIE";
    }
}

struct HubInfo
{
    std::string name;
    uint32_t nameCrc = 0;
    uint32_t index = 0;
    uint32_t uid = 0;
    uint32_t tier = 0;
    uint32_t starsOrFlag = 0;
    std::string unlockRef;
    Vec3f campPos = {0.0f, 0.0f, 0.0f};
    bool hasCampPos = false;
    std::vector<Vec3f> campRing; // driving into it opens the camp
};

struct CareerRaceInfo
{
    std::string hubName;
    uint32_t hubNameCrc = 0;
    std::string raceName;
    uint32_t raceNameCrc = 0;
    uint32_t fuelReward = 0;
    uint32_t param = 0;
    std::string unlockTag;
    bool isChallenge = false;
    // Stage R1c: exact retail tt01.pc localization IDs (token 3 on Career/Challenge, token 4 on Challenge).
    uint32_t titleTtId = 0u;
    uint32_t ruleDescTtId = 0u;
    // AddMissionSurfaceType: what the race list says about the ground and the vehicles.
    uint32_t surfaceTtId = 0u;
    uint32_t vehicleTtId = 0u;
};

struct MissionTimeInfo
{
    std::string raceName;
    uint32_t raceNameCrc = 0;
    float goldSec = 0.0f;
    float silverSec = 0.0f;
    float bronzeSec = 0.0f;
    float extraSec = 0.0f; // The time limit, 0 for "NONE"
};

struct MissionFuelInfo
{
    std::string raceName;
    uint32_t raceNameCrc = 0;
    uint32_t goldFuel = 0;
    uint32_t silverFuel = 0;
    uint32_t bronzeFuel = 0;
};

struct MissionParamInfo
{
    std::string raceName;
    uint32_t raceNameCrc = 0;
    std::vector<uint32_t> aiVehicleIds;
    // "NONE" is -1. How they are read: race_weather.h
    float startHour = -1.0f;
    float endHour = -1.0f;
    std::string weatherStr1; // at the start, with the fog
    float weatherVal1 = -1.0f;
    std::string weatherStr2; // at the finish
    float weatherVal2 = -1.0f;
};

struct MissionNeededVehicleInfo
{
    std::string raceName;
    uint32_t raceNameCrc = 0;
    std::string exactMeshId;   // Empty when "NONE"
    std::string terrainFilter; // "OFF", "ROAD", "OFF_ALL" (OFF or ALL), "ROAD_ALL", "ALL", or empty when "NONE"
    std::string classFilter;   // "BIKE", "BUGGY", "QUAD", "TRUCK", "MUSCLE_SUV", etc., or empty when "NONE"
};

struct VehicleLiveryInfo
{
    std::string meshId;
    uint32_t meshIdCrc = 0;
    uint32_t slot = 0;
    std::string hubName;
    uint32_t hubNameCrc = 0;
    uint32_t titleTtId = 0; // name of the livery (3000...)
    bool isPoi = false;
    Vec3f worldPos = {0.0f, 0.0f, 0.0f};
    std::string unlockTag; // "ALWAYS", "POI", "CHEAT", etc.
    std::string code;      // CHEAT: bonus code, empty for NONE
};

struct PilotLiveryInfo
{
    std::string partName;
    uint32_t slot = 0;
    uint32_t titleTtId = 0;
    std::string unlockTag;
    std::string code; // bonus code, empty for NONE
};

struct HubTrafficVehicleInfo
{
    std::string hubName;
    uint32_t hubNameCrc = 0;
    std::string kind; // "Radar_VistaPoint", "Radar_VehicleLivery", "Radar_Challenge", "Vehicle" (Maverick)
    std::string meshId;
    float minX = 0.0f;
    float maxX = 0.0f;
    float minZ = 0.0f;
    float maxZ = 0.0f;
    std::string triggerRaceName;
};

struct TrophyInfo
{
    uint32_t id = 0;         // 1..45 from Trophy.tsc
    std::string grade;       // "Bronze", "Silver", "Gold"
    uint32_t gamerScore = 0; // 15, 30, 90
    bool hidden = false;
    bool isOffline = true;   // token 5 == "TRUE" (42 offline + 3 online = 45 total)
    std::string action;      // "GOTO", "WON", "FIND", "OWN", "CREATE", "RIDE", "JUMP", "FALL", "USE", "TRICK"
    std::string target;      // "Stars", "Vistapoint", "Challenge", "Vehicle", "Vehiclelivery", "Hub", etc.
    std::string arg1;
    std::string arg2;
};

struct PoiInfo
{
    std::string type;
    uint32_t id = 0;
    Vec3f pos = {0.0f, 0.0f, 0.0f};
    std::string name;
    std::string hubName;
    uint32_t hubNameCrc = 0;
};

struct CareerCatalog
{
    std::vector<HubInfo> hubs;
    std::vector<CareerRaceInfo> careerRaces;
    std::vector<CareerRaceInfo> challengeRaces;
    std::vector<MissionTimeInfo> missionTimes;
    std::vector<MissionFuelInfo> missionFuels;
    std::vector<MissionParamInfo> missionParams;
    std::vector<MissionNeededVehicleInfo> missionNeededVehicles;
    std::vector<VehicleLiveryInfo> vehicleLiveries;
    std::vector<PilotLiveryInfo> pilotLiveries;
    std::vector<HubTrafficVehicleInfo> hubTrafficVehicles;
    std::vector<TrophyInfo> trophies;
    std::vector<PoiInfo> pois;

    const HubInfo* FindHubByCrc(uint32_t crc) const;
    const HubInfo* FindHubByName(const char* name) const;
    const CareerRaceInfo* FindRaceByCrc(uint32_t crc) const;
    const MissionTimeInfo* FindMissionTimeByCrc(uint32_t crc) const;
    const MissionFuelInfo* FindMissionFuelByCrc(uint32_t crc) const;
    const MissionParamInfo* FindMissionParamByCrc(uint32_t crc) const;
    const MissionNeededVehicleInfo* FindMissionNeededVehicleByCrc(uint32_t crc) const;
    uint32_t CountOfflineTrophies() const;
    uint32_t CountRadarTrucks() const;
    uint32_t CountMavericks() const;
};

inline bool IsHubUnlocked(const HubInfo& hub, uint32_t playerStars)
{
    return playerStars >= hub.starsOrFlag;
}

bool DoesVehicleMatchMissionRequirement(const MissionNeededVehicleInfo& needed,
                                        const char* vehClass,
                                        const char* terrainType,
                                        const char* meshId = nullptr);

void SetHubCampPosition(CareerCatalog* catalog, const char* hubName, const Vec3f& campPos);
void SetHubCampRing(CareerCatalog* catalog, const char* hubName, const std::vector<Vec3f>& ring);

// ---------------------------------------------------------------------------------------------------------
// 1b. Retail trtext/tt01.pc Localization Catalog & Vehicle TT IDs (Stage E9c)
// ---------------------------------------------------------------------------------------------------------

// Sanitizes UTF-8 retail punctuation (TM/R/C symbols, smart quotes, dashes, Latin-1 accents, '²' button
// separators, and '^ddd' inline tags) into clean printable ASCII / Fonts_Z-safe text.
std::string SanitizeTrTextString(const std::string& utf8);
std::string Latin1ToUtf8(const char* text);   // back from what SanitizeTrTextString made

struct TrTextCatalog
{
    std::unordered_map<uint32_t, std::string> entries;
    std::unordered_map<uint32_t, uint32_t> vehicleNameTtIds; // ConstZounaNameId(meshId) -> TT id (15000+)

    size_t Count() const { return entries.size(); }
    bool Empty() const { return entries.empty(); }
    const char* GetText(uint32_t ttId, const char* fallback = "") const;

    // Semantic retail label helpers mapped to verified tt01.pc IDs.
    const char* GetProfileLabel() const    { return GetText(100u, "PROFILE"); }
    const char* GetGarageLabel() const     { return GetText(101u, "GARAGE"); }
    const char* GetDriverLabel() const     { return GetText(102u, "DRIVER"); }
    const char* GetMapLabel() const        { return GetText(103u, "MAP"); }
    const char* GetOptionsLabel() const    { return GetText(105u, "OPTIONS"); }
    const char* GetShopLabel() const       { return GetText(109u, "SHOP"); }
    const char* GetCareerLabel() const     { return GetText(110u, "CAREER"); }
    const char* GetChallengesLabel() const { return GetText(111u, "CHALLENGES"); }
    const char* GetVistaPointLabel() const { return GetText(123u, "VISTA POINT"); }
    const char* GetHeliportLabel() const   { return GetText(126u, "HELIPORT"); }
    const char* GetRaceEditorLabel() const { return GetText(150u, "RACE EDITOR"); }
    const char* GetPauseLabel() const      { return GetText(259u, "PAUSE"); }
    const char* GetOwnedLabel() const      { return GetText(405u, "OWNED"); }
    const char* GetLockedLabel() const     { return GetText(406u, "LOCKED"); }
    const char* GetWhatNextLabel() const   { return GetText(902u, "WHAT'S NEXT?"); }

    const char* GetHubDisplayName(const HubInfo& hub) const;
    const char* GetHubDisplayNameByIndex(const CareerCatalog& career, uint32_t hubIdx) const;
    const char* GetRuleModeDisplayName(ChallengeRuleMode mode) const;
    const char* GetVehicleDisplayName(const char* meshIdOrKey, const char* fallback = "") const;
};

// Parses FreeLanguage / `TT <int_id> "<utf8_text>"` files (e.g. trtext/tt01.pc).
// Returns total TT entries parsed and sanitized.
uint32_t LoadTrTextCatalogFromMemory(const char* text, size_t textLen, TrTextCatalog* outCatalog);
bool LoadTrTextCatalogFromFile(const char* filePath, TrTextCatalog* outCatalog);

// Optional parser for GameTsc/Story/VehiclesDef.tsc `AddVehicleInfo` lines to bind vehicle mesh IDs to TT IDs.
uint32_t ParseVehicleDefTtIdsFromTscText(const char* text, size_t textLen, TrTextCatalog* outCatalog);
bool ParseVehicleDefTtIdsFromFile(const char* filePath, TrTextCatalog* outCatalog);

// Parses GameTsc/Story/hubinfos.tsc commands (SetHubTargetInfos, AddHubCareerRaces, AddHubCHallengeRaces,
// AddMissionTime, AddMissionFuel) into *outCatalog. Returns total recognized command lines parsed.
uint32_t ParseHubInfosFromTscText(const char* text, size_t textLen, CareerCatalog* outCatalog);
// Gives the courses what AddMissionTime says about them (0x005761E0).
void ApplyMissionTimes(const CareerCatalog& catalog, std::vector<RaceCourse>* courses);
bool ParseHubInfosFromVfs(platform::Vfs* vfs, CareerCatalog* outCatalog,
                          const char* virtualPath = "GameTsc/Story/hubinfos.tsc");

// Parses GameTsc/Story/poi.tsc AddTypePointOfInterest commands into *outCatalog.
// Supports both retail 6-arg ("<type>" <id> <x> <z> "<name>" "<hub>") and 7-arg ("<type>" <x> <y> <z> "<hub>" "<name>")
// variations gracefully. Returns total recognized POI lines parsed.
uint32_t ParsePoiFromTscText(const char* text, size_t textLen, CareerCatalog* outCatalog);
bool ParsePoiFromVfs(platform::Vfs* vfs, CareerCatalog* outCatalog,
                     const char* virtualPath = "GameTsc/Story/poi.tsc");

// Parses GameTsc/Story/Trophy.tsc AddNewTROPHY / AddConditionTROPHY commands (45 total, 42 offline).
uint32_t ParseTrophiesFromTscText(const char* text, size_t textLen, CareerCatalog* outCatalog);
bool ParseTrophiesFromVfs(platform::Vfs* vfs, CareerCatalog* outCatalog,
                          const char* virtualPath = "GameTsc/Story/Trophy.tsc");

// ---------------------------------------------------------------------------------------------------------
// 2. Unified Selectable PlayableEvent List
// ---------------------------------------------------------------------------------------------------------

enum class PlayableWorldKind : uint8_t
{
    Chalge1       = 0,
    Usa1Continent = 1,
};

enum class PlayableEventMode : uint8_t
{
    RoadRace          = 0,
    FreeRideHub       = 1,
    Usa1MissionCourse = 2,
    EmdCareerRace     = 3,
    EmdChallengeRace  = 4,
};

struct PlayableEvent
{
    std::string idName;
    std::string hubName;
    uint32_t nameCrc = 0;
    PlayableWorldKind worldKind = PlayableWorldKind::Chalge1;
    PlayableEventMode mode = PlayableEventMode::RoadRace;
    ChallengeRuleMode ruleMode = ChallengeRuleMode::CareerCheckpoint;
    bool isChallenge = false;
    Vec3f spawnPos = {0.0f, 0.0f, 0.0f};
    float spawnYawRad = 0.0f;
    int32_t sourceCourseIndex = -1; // Index into usa1Courses, emdCareerCourses, or emdChallengeCourses
    float goldSec = 0.0f;
    float silverSec = 0.0f;
    float bronzeSec = 0.0f;
    uint32_t fuelReward = 1500u;
    // Stage R1c additive metadata resolved from hubinfos.tsc:
    uint32_t titleTtId = 0u;
    uint32_t ruleDescTtId = 0u;
    std::string requiredVehicleClass{};
    std::string requiredTerrainType{};
    std::string requiredExactMeshId{};
};

// Builds the ordered playable event list:
//   [0] CHALGE1 HIGHWAY (RoadRace showcase default)
//   [1..H] All Hub Camp Free-Roam entries from career.hubs (or 3 legacy presets if career.hubs is empty)
//   [...] all usa1Courses (Usa1MissionCourse)
//   [...] all emdCourses (EmdCareerRace) — uncapped (all 72 retail Career Races!)
void BuildPlayableEventList(const CareerCatalog& career,
                            const std::vector<RaceCourse>& usa1Courses,
                            const std::vector<RaceCourse>& emdCourses,
                            std::vector<PlayableEvent>* outEvents);

// Resolves a localized display title for `ev` using TrTextCatalog::GetText(ev.titleTtId) when available.
const char* GetEventDisplayTitle(const PlayableEvent& ev, const TrTextCatalog* trText = nullptr);

// Same as BuildPlayableEventList, plus appends all emdChallengeCourses (EmdChallengeRace)
// with sourceCourseIndex indexing into emdChallengeCourses and ruleMode classified per course.
void BuildPlayableEventListWithChallenges(const CareerCatalog& career,
                                          const std::vector<RaceCourse>& usa1Courses,
                                          const std::vector<RaceCourse>& emdCareerCourses,
                                          const std::vector<RaceCourse>& emdChallengeCourses,
                                          std::vector<PlayableEvent>* outEvents);

// ---------------------------------------------------------------------------------------------------------
// 2b. StuntHUD (0x009AC16C): jumps, wheelies, drifts and fast stretches, counted for the profile and the trophies.
// The original writes nothing of it on the screen: its Draw is empty (0x004C6670).
// ---------------------------------------------------------------------------------------------------------

struct StuntTracker
{
    // Live airborne / jump state
    bool isAirborne                 = false;
    float currentAirTimeSec         = 0.0f;
    float currentJumpDistMeters     = 0.0f;
    float currentJumpClimbMeters    = 0.0f;
    float currentMaxClearanceMeters = 0.0f;
    float jumpStartY                = 0.0f;

    // Live wheelie state
    bool isWheelie              = false;
    float currentWheelieSec     = 0.0f;
    float currentWheelieMeters  = 0.0f;

    // Live drift state
    bool isDrifting           = false;
    float currentDriftSec     = 0.0f;
    float currentDriftMeters  = 0.0f;

    // Sustained high-speed bonus state
    float highSpeedHoldSec     = 0.0f;
    float highSpeedCooldownSec = 0.0f;

    // Cumulative session/profile metrics
    uint32_t totalStuntsCompleted = 0u;
    uint32_t totalJumpsCompleted  = 0u;
    float longestJumpMeters       = 0.0f;
    float maxAirTimeSec           = 0.0f;
    float boostRechargeBonusSec   = 0.0f;
};

void InitStuntTracker(StuntTracker* st);

// Advances stunt tracking for this frame.
void StepStuntTracker(StuntTracker* st, const VehicleState& veh, float dt);

// ---------------------------------------------------------------------------------------------------------
// 3. Binary Save-Game Persistence (PlayerProfileSave, ux0:/data/fuel/saves/profile.sav)
// ---------------------------------------------------------------------------------------------------------

inline constexpr uint32_t kProfileSaveMagic       = 0x31565346u; // 'FSV1'
inline constexpr uint32_t kProfileSaveVersion     = 1u;
inline constexpr uint32_t kProfileSaveVersionV2   = 2u;
inline constexpr uint32_t kProfileSaveVersionV3   = 3u;
inline constexpr uint32_t kProfileSaveVersionV4   = 4u;
inline constexpr uint32_t kProfileSaveVersionV5   = 5u;
inline constexpr uint32_t kProfileSaveVersionV6   = 6u; // adds ProfileStats
// v7: race slots of 32 points (before: 16), the tutorial pop-ups already seen, and a reserve.
// Every new version is one-way for a console, so a later field takes bytes from the front of the reserve instead: 0 there
// means "not set / default", and a build of version 7 that does not know the field writes the bytes back as it read them.
inline constexpr uint32_t kProfileSaveVersionV7   = 7u;
inline constexpr uint32_t kProfileReserveBytes    = 256u; // in the file, with the fields that took their place:
inline constexpr uint32_t kProfileSpottedBytes    = 48u;  // spotted vista points (16) and liveries (32), a bit each
inline constexpr uint32_t kProfileMusicBytes      = 1u;   // GameOptionsState::mineVolume
inline constexpr uint32_t kMaxCareerStars         = 216u; // 72 Career Races x 3 Stars (Rookie/Experienced/Legend)
inline constexpr uint32_t kMaxCustomRaceWaypoints = 32u; // as the original
inline constexpr uint32_t kMaxSavedCustomRaces    = 10u; // TT 5955 retail 10-race limit
inline constexpr const char* kStarterVehicleMeshId   = "MESH_ID_BUGGY_OFF_3";

enum class RaceMedal : uint8_t
{
    None   = 0,
    Bronze = 1,
    Silver = 2,
    Gold   = 3,
};

enum class CameraDistancePreset : uint8_t
{
    Near    = 0,
    Default = 1,
    Far     = 2,
    Count   = 3,
};

struct GameOptionsState
{
    bool useMph = true; // retail default for English
    uint8_t musicVolumePct = 50u; // The original's sliders stand in the middle, 8 of 16
    uint8_t sfxVolumePct = 50u;
    uint8_t voiceVolumePct = 50u;
    MusicChoice musicChoice = MusicChoice::Original; // Extra of the port, see MusicMix
    uint8_t mineVolume = 0u; // Extra of the port: place in kMineVolumes, how loud the player's files are with MusicChoice::All
    bool hdrBloomEnabled = true;
    bool navigator3dEnabled = true;
    CameraDistancePreset cameraDistance = CameraDistancePreset::Default;
    bool showControlsCard = false;
    // Options of the original (docs/MENUS.md).
    bool raceInfo = true;
    bool rankingInfo = true;
    bool speedMeter = true;
    // "Hide/Show 3D GPS" (TT 1246, Circle on the original's pad): the compass strip and the 3D arrows together.
    bool navigatorShown = true;
    bool vibration = true; // kept only, the PS Vita has no motor
    bool invertCameraX = false;
    bool invertCameraY = false;
    float brightness = 1.0f; // 0.5 to 2, multiplies the exposure
    // Of the port: the choice GRAPHICS, Quality or this, for races and free ride alike (tunable.h, tune::PresetOfOption).
    bool performance = false;
};

struct DriverOutfitState
{
    uint8_t helmetVariant = 0u; // 0..8 -> Helmet 1..9
    uint8_t torsoVariant = 0u;  // 0..4 -> Torso 1..5
    uint8_t legsVariant = 0u;   // 0..2 -> Legs 1..3
    uint8_t suitColorIdx = 0u;  // 0..7
};

struct CourseRecordSave
{
    uint32_t courseCrc = 0;
    float bestTimeSec = 0.0f;
    uint8_t medal = 0;
    uint8_t completions = 0;
    uint8_t careerStarsEarned = 0; // Stage R1c: 0..3 (Rookie=1, Experienced=2, Legend=3)
    uint8_t pad0 = 0;
};
static_assert(sizeof(CourseRecordSave) == 12u, "CourseRecordSave must remain 12 bytes");

// Stage R2b: Fixed-size POD custom race slot persisted in 'FSV1' (288 bytes since v7, 160 in v4..v6, 4-byte aligned, no padding).
struct CustomRaceSlotSave
{
    uint8_t used = 0u;            // 0 = empty, 1 = saved
    uint8_t zoneIdx = 0u;
    uint8_t ruleMode = 0u;        // ChallengeRuleMode
    uint8_t aiCount = 0u;         // 0..7
    uint8_t weatherIdx = 0u;
    uint8_t hourOfDay = 13u;      // 0..23
    uint8_t checkpointCount = 0u; // 0..kMaxCustomRaceWaypoints
    uint8_t lapCount = 1u;        // 1..5
    float waypointsXZ[kMaxCustomRaceWaypoints][2] = {}; // 256 bytes: (x, z) world coordinates in meters
    char name[24] = {};           // 24 bytes: e.g. "EDITED RACE 01" (TT 182 format)
};
static_assert(sizeof(CustomRaceSlotSave) == 288u, "CustomRaceSlotSave must remain 288 bytes");

struct PlayerProfileSave
{
    uint32_t totalFuel = 0;
    uint32_t totalStars = 0;
    float totalDistanceMeters = 0.0f;
    uint32_t selectedVehicleIdx = 0;
    uint32_t selectedEventIdx = 0;
    uint8_t selectedWeatherIdx = 0;
    float preferredHour = 13.5f;
    std::vector<CourseRecordSave> records;

    // Stage E9c v2 additive fields (preserved when loading legacy v1 'FSV1' saves with defaults):
    uint64_t purchasedVehiclesMask = 0x7Fu; // Low 64 bits of owned vehicle bitmask (0..63); starter unlocked
    DriverOutfitState driverOutfit;
    GameOptionsState options;
    uint32_t selectedLiveryIdx = 0u;
    uint32_t selectedColorIdx = 0u;
    uint32_t totalStuntsCompleted = 0u;
    float longestJumpMeters = 0.0f;
    float maxAirTimeSec = 0.0f;

    // Stage R1c v3 additive fields (cleanly migrated from v1/v2 saves with defaults):
    uint64_t ownedVehiclesMaskHi = 0u;        // High 64 bits of owned vehicle bitmask (64..127)
    uint32_t visitedHubsMask = 0x1u;          // 19 Zones (Zone 0 YellowStone/Offshore Shack visited at start)
    uint64_t discoveredHeliportsMask[3] = {}; // 192 bits >= 190 Teleport Heliports
    uint64_t discoveredVistasMask[2] = {};    // 128 bits >= 95 Vista Points
    uint64_t discoveredLiveriesMask[4] = {};  // 256 bits >= 227 Vehicle Liveries
    uint64_t discoveredRadarsMask = 0u;       // 64 bits >= 57 Doppler Radar Trucks
    uint32_t discoveredMavericksMask = 0u;    // 32 bits >= 15 Mavericks
    uint64_t unlockedTrophiesMask = 0u;       // 64 bits >= 45 Trophies (42 offline)

    // Stage R2b v4 additive fields (zero-initialized when loading legacy v1/v2/v3 saves):
    uint32_t fuelDrumsCollected = 0u;                         // a group is four, as at profile +0x40C of the original
    CustomRaceSlotSave customRaces[kMaxSavedCustomRaces] = {}; // TT 5955: 10 saved custom races

    // v5: what the garage and the challenge list of the original remember.
    uint64_t knownChallengesMask[4] = {}; // by index in CareerCatalog::challengeRaces
    uint8_t vehicleLivery[128] = {};      // by vehicle, from 0
    uint8_t vehiclePaint[128] = {};       // by vehicle, from 0
    uint8_t driverLivery[3] = {1u, 1u, 1u}; // head, chest, legs: from 1, three per set
    uint8_t driverSkin = 1u;              // 1..3
    uint8_t bonusCodes = 0u;              // bit per bonus code, in the order of MenuGameData::bonuses

    ProfileStats stats; // v6: the counters of the profile pages
    uint32_t tutorialsSeen = 0u; // v7: bit n: Tutorial n (tutorials.h) was read
    uint8_t reserve[kProfileReserveBytes - kProfileSpottedBytes - kProfileMusicBytes] = {}; // v7: see kProfileSaveVersionV7

    bool IsChallengeKnown(uint32_t idx) const { return idx < 256u && (knownChallengesMask[idx >> 6] & (uint64_t{1u} << (idx & 63u))) != 0u; }
    void MarkChallengeKnown(uint32_t idx) { if (idx < 256u) knownChallengesMask[idx >> 6] |= (uint64_t{1u} << (idx & 63u)); }

    bool IsVehicleOwned(uint32_t idx) const
    {
        if (idx < 64u)
            return (purchasedVehiclesMask & (uint64_t{1u} << idx)) != 0u;
        if (idx < 128u)
            return (ownedVehiclesMaskHi & (uint64_t{1u} << (idx - 64u))) != 0u;
        return true;
    }
    void SetVehicleOwned(uint32_t idx, bool owned = true)
    {
        if (idx < 64u)
        {
            const uint64_t bit = uint64_t{1u} << idx;
            purchasedVehiclesMask = owned ? (purchasedVehiclesMask | bit) : (purchasedVehiclesMask & ~bit);
        }
        else if (idx < 128u)
        {
            const uint64_t bit = uint64_t{1u} << (idx - 64u);
            ownedVehiclesMaskHi = owned ? (ownedVehiclesMaskHi | bit) : (ownedVehiclesMaskHi & ~bit);
        }
    }

    bool IsHubVisited(uint32_t hubIdx) const { return hubIdx < 32u && (visitedHubsMask & (1u << hubIdx)) != 0u; }
    void MarkHubVisited(uint32_t hubIdx) { if (hubIdx < 32u) visitedHubsMask |= (1u << hubIdx); }

    bool IsHeliportDiscovered(uint32_t idx) const { return idx < 192u && (discoveredHeliportsMask[idx >> 6] & (uint64_t{1u} << (idx & 63u))) != 0u; }
    void MarkHeliportDiscovered(uint32_t idx) { if (idx < 192u) discoveredHeliportsMask[idx >> 6] |= (uint64_t{1u} << (idx & 63u)); }

    // Seen on the compass, not yet found (0x004C0260). In the save it is the front of the version 7 reserve.
    uint64_t spottedVistasMask[2] = {0u, 0u};
    uint64_t spottedLiveriesMask[4] = {0u, 0u, 0u, 0u};
    bool IsVistaSpotted(uint32_t idx) const { return idx < 128u && (spottedVistasMask[idx >> 6] >> (idx & 63u) & 1u) != 0u; }
    void MarkVistaSpotted(uint32_t idx) { if (idx < 128u) spottedVistasMask[idx >> 6] |= uint64_t{1u} << (idx & 63u); }
    bool IsLiverySpotted(uint32_t idx) const { return idx < 256u && (spottedLiveriesMask[idx >> 6] >> (idx & 63u) & 1u) != 0u; }
    void MarkLiverySpotted(uint32_t idx) { if (idx < 256u) spottedLiveriesMask[idx >> 6] |= uint64_t{1u} << (idx & 63u); }

    bool IsVistaDiscovered(uint32_t idx) const { return idx < 128u && (discoveredVistasMask[idx >> 6] & (uint64_t{1u} << (idx & 63u))) != 0u; }
    void MarkVistaDiscovered(uint32_t idx) { if (idx < 128u) discoveredVistasMask[idx >> 6] |= (uint64_t{1u} << (idx & 63u)); }

    bool IsLiveryDiscovered(uint32_t idx) const { return idx < 256u && (discoveredLiveriesMask[idx >> 6] & (uint64_t{1u} << (idx & 63u))) != 0u; }
    void MarkLiveryDiscovered(uint32_t idx) { if (idx < 256u) discoveredLiveriesMask[idx >> 6] |= (uint64_t{1u} << (idx & 63u)); }

    bool IsRadarDiscovered(uint32_t idx) const { return idx < 64u && (discoveredRadarsMask & (uint64_t{1u} << idx)) != 0u; }
    void MarkRadarDiscovered(uint32_t idx) { if (idx < 64u) discoveredRadarsMask |= (uint64_t{1u} << idx); }

    bool IsMaverickDiscovered(uint32_t idx) const { return idx < 32u && (discoveredMavericksMask & (1u << idx)) != 0u; }
    void MarkMaverickDiscovered(uint32_t idx) { if (idx < 32u) discoveredMavericksMask |= (1u << idx); }

    bool IsTrophyUnlocked(uint32_t trophyId1Based) const
    {
        return trophyId1Based >= 1u && trophyId1Based <= 64u &&
               (unlockedTrophiesMask & (uint64_t{1u} << (trophyId1Based - 1u))) != 0u;
    }
    void UnlockTrophy(uint32_t trophyId1Based)
    {
        if (trophyId1Based >= 1u && trophyId1Based <= 64u)
            unlockedTrophiesMask |= (uint64_t{1u} << (trophyId1Based - 1u));
    }

    uint32_t CountDiscoveredVistas() const;
    uint32_t CountDiscoveredRadars() const;
    uint32_t CountDiscoveredMavericks() const;

    // Stage R2b: 10-slot custom race helpers (TT 5955)
    uint32_t CountSavedCustomRaces() const;
    int32_t FindFirstFreeCustomRaceSlot() const;
    bool SaveCustomRaceSlot(uint32_t slotIdx, const CustomRaceSlotSave& slot);
    bool DeleteCustomRaceSlot(uint32_t slotIdx);
};

bool SavePlayerProfileToFile(const char* filePath, const PlayerProfileSave& profile);
// The same without waiting for the card: the file holds the profile as it is now and is written by a thread of its own. One
// asked for while another is written waits, and a newer one takes its place, so the game never waits and the newest ends up
// on the card. SavePlayerProfileToFile and every reading wait for it; before the program ends call FinishProfileSave.
bool SavePlayerProfileLater(const char* filePath, const PlayerProfileSave& profile);
void PrepareLateSave(); // makes the thread before it is needed
void FinishProfileSave();
#ifndef __vita__
// For the test of the save: from here on only `steps` more changes reach the files, as if the game ended there; -1: all.
void CutSaveAfterForTest(int steps);
#endif
uint32_t LateProfileSaveMicros(); // how long the last such writing took, 0 while it runs
// While the game starts and the profile, the career and the garage are not complete, SavePlayerProfileToFile writes nothing
// and returns false; ProfileSaveWaits says that somebody wanted to save, until the next save that is written.
void HoldProfileSaves(bool hold);
bool ProfileSavesHeld();
bool ProfileSaveWaits();
bool LoadPlayerProfileFromFile(const char* filePath, PlayerProfileSave* outProfile);

bool IsVehiclePurchased(const PlayerProfileSave& profile, uint32_t vehicleIdx);
bool PurchaseVehicleWithFuel(PlayerProfileSave* profile, uint32_t vehicleIdx, uint32_t fuelCost);

RaceMedal EvaluateCourseMedal(const PlayableEvent& ev, float finishTimeSec);

// By which of the mission's times the opponents plan: a career race has one for every difficulty. A challenge is always started
// with the first one (0x0047EFB0, 0x0049B0A0); the others are 0 there.
struct OpponentPlan
{
    uint8_t difficulty = 2u; // CareerDifficulty
    float seconds = 0.0f;    // 0: the mission has none
};
OpponentPlan OpponentPlanOf(const CareerCatalog& catalog, const PlayableEvent& ev, CareerDifficulty selected);

uint32_t RecomputeTotalStars(PlayerProfileSave* profile);

// What a finished race pays, as FUEL.exe does it (career 0x630DD0, challenge 0x630CA0; docs/MENUS.md "Result pages").
enum class RaceRewardKind : uint8_t
{
    Career,    // a star and the fuel of every difficulty up to the one driven that was not won before
    Challenge, // the fuel once
    None,      // edited race or showcase: nothing
};

struct RaceReward
{
    int32_t tierBefore = 0; // difficulties won: 0 none, 1 rookie, 2 expert, 3 legend (a challenge: 0 or 3)
    int32_t tierAfter = 0;
    uint32_t stars = 0u;
    uint32_t fuel = 0u;
    bool newBest = false;
};

RaceRewardKind RewardKindOfEvent(const PlayableEvent& ev);
// The fuel of the three difficulties: legend, expert, rookie (AddMissionFuel). A challenge pays the first one.
void RaceFuelOfEvent(const CareerCatalog& career, const PlayableEvent& ev, uint32_t outFuel[3]);
// Writes a finished race into the profile. The won flags of the record make every reward a single one: a repeat or a
// loaded save pays nothing again. A race that was not finished must not be recorded.
RaceReward RecordRaceResult(PlayerProfileSave* profile, const PlayableEvent& ev, bool won, float finishTimeSec,
                            CareerDifficulty difficulty, const uint32_t fuel[3]);

// ---------------------------------------------------------------------------------------------------------
// 3b. Offline Trophy Evaluator (Stage R1c)
// ---------------------------------------------------------------------------------------------------------

// What the conditions of Trophy.tsc need beside the profile. The holdings are counted as the profile pages count them
// (menu_profile_data.cpp), the rest is seen while the game runs (TrophyWatch).
struct TrophyFacts
{
    uint32_t vehicles = 0u, liveries = 0u, gear = 0u;
    uint32_t vehicleTypes = 0u, vehicleTypesAll = 0u; // bit per type: bike, buggy, muscle, quad, SUV, truck
    bool wonWithoutCrash = false, wonWithoutGps = false; // a career race, ranked first, just now
    float fallMeters = 0.0f;                            // the fall that just ended
    int32_t tripFromHub = -1, tripToHub = -1;           // a ride from camp to camp without a jump between
};

// Unlocks what is earned in profile->unlockedTrophiesMask. The three online trophies are never earned. `won` gets the
// numbers of the new ones; returns how many there are.
uint32_t EvaluateOfflineTrophies(const CareerCatalog& career,
                                 PlayerProfileSave* profile,
                                 const TrophyFacts& facts = TrophyFacts(),
                                 std::vector<uint32_t>* won = nullptr);

// Watches the ride for what the profile does not hold. A move of more than kTrophyJumpMeters between two calls is a
// teleport: it ends a fall and a trip.
constexpr float kTrophyJumpMeters = 50.0f, kTrophyCampMeters = 60.0f, kTrophyFallWorthLooking = 50.0f;

// Driving into a camp (0x00577BF0, 0x00481B60): the place in `career.hubs` of the hub whose ring the vehicle has just crossed into, else -1. There is
// no button and no speed to it; in a race nothing happens. *inside is the hub whose ring it is in, -1 for none, or
// kCampUnknown after it was put somewhere: that call only looks, so arriving never opens a camp.
constexpr int32_t kCampUnknown = -2;
constexpr float kCampRingHeight = 20.0f; // half the height of the camp's trigger box
int32_t CampEntered(const CareerCatalog& career, const Vec3f& position, int32_t* inside);
struct TrophyWatch
{
    Vec3f last = {0.0f, 0.0f, 0.0f};
    bool seen = false, falling = false;
    float peakY = 0.0f;
    uint32_t recoveries = 0u;
    int32_t leftCamp = -1;   // the camp last been at, riding; -1: none since a jump or a race
    uint32_t hundredKm = 0u; // of free ride, when last looked
    bool raceWrecked = false, raceGps = false; // since the start of the race

    // Once a picture. True when `facts` has something new to evaluate (a fall, an arrival, another 100 km).
    bool Step(const CareerCatalog& career, const Vec3f& position, bool airborne, uint32_t recoveryCount, bool freeRide,
              uint32_t freeRideMeters, TrophyFacts* facts);
};

// ---------------------------------------------------------------------------------------------------------
// 4. Interactive Full Retail Menu Suite, Pause & Post-Race Results Controller (Stage E9c)
// ---------------------------------------------------------------------------------------------------------

inline constexpr uint32_t kMainMenuRowCount          = 4u;
inline constexpr uint32_t kPauseMenuRowCount         = 6u;
inline constexpr uint32_t kExtendedPauseMenuRowCount = 7u;
inline constexpr uint32_t kPilotHelmetCount          = 9u;
inline constexpr uint32_t kPilotTorsoCount           = 5u;
inline constexpr uint32_t kPilotLegsCount            = 3u;
inline constexpr uint32_t kPilotSuitColorCount       = 8u;
inline constexpr uint32_t kOptionsRowCount           = 8u;
inline constexpr uint32_t kEditorRowCount            = 10u;

enum class MenuScreen : uint8_t
{
    TitlePressStart = 0, // PressStart.tsc splash
    TopMenu         = 1, // 6-tab TopMenu.tsc front-end
    InGame          = 2,
    PostRaceResults = 3, // CareerRaceYouWin2 / ChallengeYouWin2 / YouLose
};

enum class TopMenuTab : uint8_t
{
    QuickPlay    = 0, // TOP_MENU_LAST_ICON
    GarageDriver = 1, // TOP_MENU_GARAGE_ICON (Garage.tsc + Driver.tsc)
    WorldMap     = 2, // TOP_MENU_MAP_ICON (19-Zone Continental USA1 Map)
    Profile      = 3, // TOP_MENU_PROFILE_ICON (PageProfileGeneral.tsc)
    Options      = 4, // TOP_MENU_OPTIONS_ICON (Options2.tsc)
    RaceEditor   = 5, // TOP_MENU_EDITOR_ICON (Editor.tsc)
    Count        = 6,
};

enum class GarageSubMode : uint8_t
{
    VehiclesShop = 0,
    LiveryColor  = 1,
    DriverOutfit = 2,
    Count        = 3,
};

enum class VehicleCategoryFilter : uint8_t
{
    All    = 0,
    Bike   = 1,
    Quad   = 2,
    Buggy  = 3,
    Truck  = 4,
    Muscle = 5,
    Suv    = 6,
    Count  = 7,
};

enum class MapEventFilter : uint8_t
{
    All        = 0,
    Career     = 1,
    Challenges = 2,
    FreeRide   = 3,
    Count      = 4,
};

enum class MenuAction : uint8_t
{
    None             = 0,
    LaunchEvent      = 1,
    SelectionChanged = 2,
    PurchaseVehicle  = 3,
    SaveProfile      = 4,
    LaunchCustomRace = 5,
    TeleportToHub    = 6,
    TabChanged       = 7,
    OutfitChanged    = 8,
    OptionsChanged   = 9,
    SetGpsPin        = 10,
};

enum class PauseAction : uint8_t
{
    None             = 0,
    Resume           = 1,
    RestartEvent     = 2,
    SwitchEvent      = 3,
    SwitchVehicle    = 4,
    WeatherChanged   = 5,
    ReturnToMainMenu = 6,
    OpenWorldMap     = 7,
    OpenGarage       = 8,
    TeleportToCamp   = 9,
    OpenOptions      = 10,
};

struct FreeRoamWaypointPlacementState
{
    bool active = false;
    int32_t slotIdx = 0;
    Vec3f startPos = {0.0f, 0.0f, 0.0f};
    Vec3f lastDroppedPos = {0.0f, 0.0f, 0.0f};
    bool hasLastDropped = false;
    float minSpacingMeters = 18.0f;
    float noticeTimer = 0.0f;
    char noticeText[64] = {};
};

struct CustomRaceEditorState
{
    uint32_t zoneIdx = 0u;
    ChallengeRuleMode ruleMode = ChallengeRuleMode::CircuitRace;
    uint8_t aiCount = 5u;    // 0..7
    uint8_t weatherIdx = 0u;
    uint8_t hourOfDay = 13u; // 0..23

    // Stage R2b: 10-slot race editor (TT 150..183, 5955) & waypoint placement state
    uint32_t activeSlot = 0u;                       // 0 .. kMaxSavedCustomRaces - 1
    uint8_t lapCount = 2u;                          // 1..5
    uint8_t checkpointCount = 0u;                   // 0 .. kMaxCustomRaceWaypoints
    float waypointsXZ[kMaxCustomRaceWaypoints][2] = {};
    char raceName[24] = "EDITED RACE 01";

    // 2D Map Waypoint Placement Mode
    bool editorMapPlacementActive = false;
    float mapCursorX = 0.0f;
    float mapCursorZ = 0.0f;
    float mapOriginX = 0.0f;
    float mapOriginZ = 0.0f;
    float mapZoom = 1.0f; // [0.4 .. 4.0]

    // TT 5955 10-race cap warning banner timer
    float maxSlotsReachedNoticeTimer = 0.0f;

    // Live Free-Roam physical waypoint placement state
    FreeRoamWaypointPlacementState freeRoamPlacement;
};

struct WorldMapHubNode
{
    uint32_t hubIdx = 0u;
    uint32_t uid = 0u;
    uint32_t tier = 1u;
    uint32_t requiredStars = 0u;
    bool unlocked = true;
    float normX = 0.5f; // [0..1] across USA1 continent map
    float normY = 0.5f; // [0..1] top-to-bottom across USA1 continent map
    Vec3f worldPos = {0.0f, 0.0f, 0.0f};
    uint32_t careerCount = 0u;
    uint32_t challengeCount = 0u;
    uint32_t completedCount = 0u;
    std::string rawName;

    // Stage R1c per-hub campaign & discovery progress:
    uint32_t careerStarsEarned = 0u;
    uint32_t careerStarsMax = 0u;
    uint32_t challengesCompleted = 0u;
    uint32_t heliportsDiscovered = 0u;
    uint32_t heliportsTotal = 0u;
    uint32_t vistasDiscovered = 0u;
    uint32_t vistasTotal = 0u;
    bool radarRevealed = false;
};

struct ProfileCompletionStats
{
    uint32_t careerTotal = 0u;
    uint32_t careerCompleted = 0u;
    uint32_t challengeTotal = 0u;
    uint32_t challengeCompleted = 0u;
    uint32_t goldCount = 0u;
    uint32_t silverCount = 0u;
    uint32_t bronzeCount = 0u;
    uint32_t totalStars = 0u;
    uint32_t totalFuel = 0u;
    float totalDistanceKm = 0.0f;
    float completionPct = 0.0f;
};

struct IngameMenuState
{
    uint32_t cursorRow = 0u;          // Main menu / QuickPlay: 0..3
    uint32_t pauseCursorRow = 0u;     // Pause menu: 0..5 (legacy) or 0..6 (extended)
    bool pauseOpen = false;
    uint32_t selectedVehicleIdx = 0u;
    uint32_t selectedLiveryIdx = 0u;  // Stage E6a: retail livery color swatch index (cycled with Square)
    uint32_t selectedEventIdx = 0u;
    uint32_t selectedWeatherIdx = 0u;
    float navRepeatTimer = 0.0f;

    // Stage E9c additive multi-screen menu fields:
    MenuScreen screen = MenuScreen::TopMenu;
    TopMenuTab activeTab = TopMenuTab::QuickPlay;
    GarageSubMode garageSubMode = GarageSubMode::VehiclesShop;
    VehicleCategoryFilter vehicleFilter = VehicleCategoryFilter::All;
    MapEventFilter mapFilter = MapEventFilter::All;
    uint32_t mapSelectedHubIdx = 0u;
    uint32_t mapEventCursor = 0u;
    uint32_t garageCursorRow = 0u;
    uint32_t optionsCursorRow = 0u;
    uint32_t editorCursorRow = 0u;
    uint32_t profileCursorRow = 0u;
    uint32_t selectedColorIdx = 0u;
    uint8_t pilotHelmetVariant = 0u;
    uint8_t pilotTorsoVariant = 0u;
    uint8_t pilotLegsVariant = 0u;
    uint8_t pilotSuitColorIdx = 0u;
    GameOptionsState options;
    CustomRaceEditorState editor;
    float animTimeSec = 0.0f;
    bool extendedPauseMode = false;
    bool requestSaveProfile = false;
    bool requestPurchaseVehicle = false;
    bool requestLaunchCustomRace = false;
    bool requestTeleportToCamp = false;
    char statusBanner[96] = {};
    float statusBannerTimer = 0.0f;

    // Stage R1c additive campaign difficulty & Free-Roam 3D GPS Pin:
    CareerDifficulty selectedDifficulty = CareerDifficulty::Rookie;
    bool gpsPinActive = false;
    Vec3f gpsPinPos = {0.0f, 0.0f, 0.0f};
    char gpsPinLabel[64] = {};
};

struct HudVehicleMenuInfo
{
    const char* className = nullptr;
    const char* terrainType = nullptr;
    float topSpeedKmh = 0.0f;
    float massKg = 0.0f;
    uint32_t liveryIdx = 0u;
    uint32_t liveryCount = 0u;
    bool unlocked = true;
    uint32_t unlockFuelCost = 0u;

    // Stage E9c optional garage stat/color/display fields:
    float speedStat = 0.5f;
    float accelStat = 0.5f;
    float gripStat = 0.5f;
    float handlingStat = 0.5f;
    uint32_t requiredStars = 0u;
    uint32_t colorIdx = 0u;
    uint32_t colorCount = 10u;
    const char* displayName = nullptr;
};

const char* TopMenuTabLabel(TopMenuTab tab, const TrTextCatalog* trText = nullptr);
const char* VehicleCategoryFilterLabel(VehicleCategoryFilter filter);
const char* MapEventFilterLabel(MapEventFilter filter, const TrTextCatalog* trText = nullptr);
const char* CameraDistanceLabel(CameraDistancePreset preset);
void FormatSpeedDisplay(float speedKmh, bool useMph, char* outBuf, size_t outSize);

// Computes normalized [0..1] continental map positions, unlock gates, and event counts for all hubs.
void ComputeHubMapNodes(const CareerCatalog& career, const PlayerProfileSave& profile,
                        std::vector<WorldMapHubNode>* outNodes);

// Filters events matching `hubName` (or all hubs if empty) and `filter`.
void FilterEventsForWorldMap(const std::vector<PlayableEvent>& events,
                             const char* hubName,
                             MapEventFilter filter,
                             std::vector<uint32_t>* outEventIndices);

// Computes completion statistics for the Profile screen.
void ComputeProfileStats(const CareerCatalog& career, const PlayerProfileSave& profile,
                         ProfileCompletionStats* outStats);

// Stage R2b: 10-slot Race Editor & Live Free-Roam Checkpoint Placement API
float ComputeCustomRaceLengthMeters(const float waypointsXZ[][2], uint8_t checkpointCount,
                                    bool closedLoop, uint8_t lapCount = 1u);
float ComputeEditorEstimatedLengthMeters(const CustomRaceEditorState& editor);
void LoadEditorFromProfileSlot(CustomRaceEditorState* editor, const PlayerProfileSave& profile,
                               uint32_t slotIdx, const TrTextCatalog* trText = nullptr);
bool SaveEditorToProfileSlot(const CustomRaceEditorState& editor, PlayerProfileSave* profile,
                             uint32_t slotIdx);
bool CreateNewEditorRaceSlot(CustomRaceEditorState* editor, PlayerProfileSave* profile,
                             const TrTextCatalog* trText = nullptr);
bool DeleteEditorRaceSlot(CustomRaceEditorState* editor, PlayerProfileSave* profile);
bool AddEditorWaypointXZ(CustomRaceEditorState* editor, float x, float z, float minSpacingMeters = 0.0f);
bool UndoEditorWaypoint(CustomRaceEditorState* editor);

bool BeginFreeRoamEditorPlacement(CustomRaceEditorState& editor, int slotIdx, const Vec3f& startPos);
bool DropFreeRoamEditorCheckpoint(CustomRaceEditorState& editor, const Vec3f& vehiclePos);
bool UndoFreeRoamEditorCheckpoint(CustomRaceEditorState& editor);
bool FinalizeFreeRoamEditorToProfile(const CustomRaceEditorState& editor, PlayerProfileSave& profile);

// Synthesizes a playable RaceCourse & PlayableEvent from the Custom Race Editor settings.
// When `editor.checkpointCount >= 2`, builds exact gates through those waypoints (sampling height via
// `sampleHeightFn` when supplied, otherwise hub origin Y). Falls back to 6-gate procedural loop when < 2.
bool BuildCustomRaceCourseFromEditor(const CustomRaceEditorState& editor,
                                     const CareerCatalog& career,
                                     const PlayerProfileSave& profile,
                                     RaceCourse* outCourse,
                                     PlayableEvent* outEvent,
                                     float (*sampleHeightFn)(float x, float z, void* user) = nullptr,
                                     void* heightUser = nullptr);

// Loads saved slot `slotIdx` from `profile.customRaces` and builds its exact RaceCourse & PlayableEvent.
bool BuildCustomRaceCourseFromProfileSlot(const PlayerProfileSave& profile,
                                          uint32_t slotIdx,
                                          const CareerCatalog& career,
                                          RaceCourse* outCourse,
                                          PlayableEvent* outEvent,
                                          float (*sampleHeightFn)(float x, float z, void* user) = nullptr,
                                          void* heightUser = nullptr);

// Legacy main menu controller (backward compatible with Stage E5c/E8b callers & tests).
MenuAction StepMainMenuInput(IngameMenuState* menu, const platform::PadState& pad,
                             uint32_t vehicleCount, uint32_t eventCount, uint32_t weatherCount);

// Full Stage E9c controller covering TitlePressStart + all 6 TopMenu tabs (L1/R1 switches tabs).
MenuAction StepFullMenuInput(IngameMenuState* menu, const platform::PadState& pad,
                             uint32_t vehicleCount,
                             const std::vector<PlayableEvent>& events,
                             const CareerCatalog& career,
                             uint32_t weatherCount,
                             PlayerProfileSave* profile = nullptr,
                             const HudVehicleMenuInfo* activeVehInfo = nullptr,
                             float dt = 1.0f / 60.0f);

// Legacy 6-row pause menu controller (backward compatible).
PauseAction StepPauseMenuInput(IngameMenuState* menu, const platform::PadState& pad,
                               uint32_t vehicleCount, uint32_t eventCount, uint32_t weatherCount);

// Stage E9c 7-row retail pause menu controller (Resume, Restart, World Map, Garage & Driver,
// Helicopter Teleport to Camp, Options, Quit to Main Menu).
PauseAction StepPauseMenuInputExtended(IngameMenuState* menu, const platform::PadState& pad);

// ---------------------------------------------------------------------------------------------------------
// 5. Retail Shared UI Atlas (DATAS/SHARED.DPC "interface" group 0xE876C7F5)
// ---------------------------------------------------------------------------------------------------------

inline constexpr uint32_t kSharedUiGroupCrc     = 0xE876C7F5u; // "interface" MaterialObj_Z group
inline constexpr uint32_t kUiBmMenuTopBanner    = 0xAB6FEFA1u; // 1024x128 dark charcoal distressed banner
inline constexpr uint32_t kUiBmMenuBottomBanner = 0x6353EED6u; // 1024x64  dark bottom button strip
inline constexpr uint32_t kUiBmMenuRowStrip     = 0x99879B4Au; // 1024x128 dark warm neutral row strip
inline constexpr uint32_t kUiBmMenuSelectBar    = 0x1BAA7A7Fu; // 512x64   warm amber selection bar
inline constexpr uint32_t kUiBmMenuSelectHalo   = 0x301F6D93u; // 128x128  warm orange active highlight halo
inline constexpr uint32_t kUiBmInfoBox          = 0x99879B4Au; // 1024x128 distressed info box strip
inline constexpr uint32_t kUiBmHudRankBanner    = 0x047230CCu; // 256x32   warm amber player rank banner
inline constexpr uint32_t kUiBmHudTimerBar      = 0x01FC6BEFu; // 256x32   dark opponent/timer bar
inline constexpr uint32_t kUiBmHudWideBar       = 0x3CF66598u; // 512x32   dark wide bar / speedo backing
inline constexpr uint32_t kUiBmRadarVignette    = 0xA26BA166u; // 128x256  dark radar vignette
inline constexpr uint32_t kUiBmFuelIcon         = 0x58E081B7u; // 64x128   crisp fuel can icon

// Stage E9c: Verified retail TopMenu / Garage icon bitmap link IDs in DATAS/SHARED.DPC "interface"
inline constexpr uint32_t kUiBmTopMenuLastIcon    = 0x16A69AF1u; // 128x128 TOP_MENU_LAST_ICON
inline constexpr uint32_t kUiBmTopMenuGarageIcon  = 0xBDD7F22Bu; // 128x128 TOP_MENU_GARAGE_ICON
inline constexpr uint32_t kUiBmTopMenuMapIcon     = 0xDF0F47A5u; // 128x128 TOP_MENU_MAP_ICON
inline constexpr uint32_t kUiBmTopMenuProfileIcon = 0xFE04BD3Au; // 128x128 TOP_MENU_PROFILE_ICON
inline constexpr uint32_t kUiBmTopMenuOptionsIcon = 0x51F77332u; // 128x128 TOP_MENU_OPTIONS_ICON
inline constexpr uint32_t kUiBmTopMenuEditorIcon  = 0x82335A3Eu; // 128x128 TOP_MENU_EDITOR_ICON
inline constexpr uint32_t kUiBmHaloIconeHaut      = 0x93683CADu; // 64x64   HALO_ICONE_HAUT
inline constexpr uint32_t kUiBmMapFuelIcon        = 0x53AC82E7u; // 64x64   MAP_FUEL_ICON
inline constexpr uint32_t kUiBmGaragePerfGrey     = 0xCCDCA0E1u; // 512x32  BARRE_GARAGE_PERFORMANCES_PART_GRIS
inline constexpr uint32_t kUiBmGaragePerfYellow   = 0x0539E95Bu; // 256x32  BARRE_GARAGE_PERFORMANCES_PART_JAUNE

enum class SharedUiSlot : uint8_t
{
    MenuTopBanner    = 0,
    MenuBottomBanner = 1,
    MenuRowStrip     = 2,
    MenuSelectBar    = 3,
    MenuSelectHalo   = 4,
    InfoBox          = 5,
    HudRankBanner    = 6,
    HudTimerBar      = 7,
    HudWideBar       = 8,
    RadarVignette    = 9,
    FuelIcon         = 10,
    Count            = 11,
};

inline constexpr size_t kSharedUiSlotCount = static_cast<size_t>(SharedUiSlot::Count);

enum class SharedUiIconSlot : uint8_t
{
    TopMenuLastIcon    = 0,
    TopMenuGarageIcon  = 1,
    TopMenuMapIcon     = 2,
    TopMenuProfileIcon = 3,
    TopMenuOptionsIcon = 4,
    TopMenuEditorIcon  = 5,
    HaloIconeHaut      = 6,
    MapFuelIcon        = 7,
    GaragePerfGrey     = 8,
    GaragePerfYellow   = 9,
    Count              = 10,
};

inline constexpr size_t kSharedUiIconSlotCount = static_cast<size_t>(SharedUiIconSlot::Count);

// Stage R1c: Verified retail in-game HUD textures inside DATAS/SHARED.DPC (dials, compass, frameless minimap)
// Retail in-game HUD materials of DATAS/SHARED.DPC (identified in the D3D9 trace of the first camp by their bitmaps).
enum class SharedUiHudSlot : uint8_t
{
    DialFace = 0,   // COMPTEUR03: RPM dial + damage dial + odometer plate
    RpmNeedle,      // COMPTEUR_AIGUILLE
    DamageNeedle,   // DEGAT_AIGUILLE
    CompassTick,    // 8x16 white tick with black shadow
    IconRaceStar,   // career race start
    IconChallenge,  // challenge start
    IconCamp,       // hub camp (minimap)
    IconLivery,     // vehicle livery (compass)
    IconOrb,        // vehicle livery (minimap)
    IconPlayer,     // minimap player arrow
    IconVista,      // MAP_VISTAPOINT_ICON
    IconHeliport,
    IconTarget,     // GPS pin
    NameBanner,     // RADAR_NAME brush stroke behind the camp name
    RadarFond,      // soft dark disc behind the minimap
    Beam,           // vertical light beam under compass icons
    GpsArrow,       // FX_GPS_ARROW: the route's chevrons, and beside the compass while the objective is off it
    IconCheckpoint, // MAP_CHECKPOINT_ICON: the next gate of a race ("C")
    IconFinish,     // MAP_FINISH_ICON ("F")
    DialFace5000,   // COMPTEUR02: the dial that ends at 5
    DialFace8000,   // COMPTEUR04: ends at 8
    DialFaceOver,   // COMPTEUR05: ends at 9
    IconCareerGold,   // MAP_CAREER_GOLD_ICON: a career race won, by its medal (without one: IconRaceStar)
    IconCareerSilver,
    IconCareerBronze,
    IconChallengeWon, // MAP_CHALLENGE_GOLD_ICON
    IconTruckVista,   // MAP_DOPPLER_VISTAPOINT_ICON
    IconTruckLivery,  // MAP_DOPPLER_LIVERY_ICON
    IconTruckChallenge, // MAP_DOPPLER_RACE_ICON
    IconMaverick,     // MAP_BONUS_CAR_ICON
    Count,
};

inline constexpr size_t kSharedUiHudSlotCount = static_cast<size_t>(SharedUiHudSlot::Count);

// Material link ids of the slots above, same order.
inline constexpr uint32_t kSharedUiHudMatIds[kSharedUiHudSlotCount] = {
    0x857B8278u, 0xF99BD684u, 0x6435ECA7u, 0x54942E34u, 0xD57F808Cu, 0x9FD58072u, 0x10ECD1E2u, 0x4448C322u,
    0x67309F5Du, 0x616DBA88u, 0xA73BE0ABu, 0x0D1C5BBBu, 0x997755BBu, 0x82B4777Eu, 0x7D2197FCu,
    0x300BFF2Au, 0x41C7296Eu, 0xFDEA5811u, 0x7AC14C36u, 0x9D0BB4BAu, 0x1CE8B7D3u, 0x92964DEFu,
    0x2397B088u, 0xD8D43E8Au, 0x21BD0A8Au, 0x88ED3771u, 0x958741D6u, 0xCB7FCE3Cu, 0xADD32E41u, 0x48434886u,
};

// ---------------------------------------------------------------------------------------------------------
// Retail HUD layout: the interface works on a 1280-wide virtual screen scaled by width / 1280, items keep their
// distance to the anchored edge (GameTsc/Interface items sit on a 1280x720 page with a 5 % safe area: 64 / 36).
// ---------------------------------------------------------------------------------------------------------
inline constexpr float kHudVirtualWidth = 1280.0f;

float HudWrapPi(float a);
// Compass bearing of a world direction (right-handed world of the port: 0 = north = -Z, +pi/2 = east = +X).
float HudCompassAzimuth(float dx, float dz);
// Screen x of a bearing `relRad` right of the camera heading: the marks use the camera's perspective projection.
float HudCompassX(float relRad, float screenCentreX, float focalPx);
// Minimap offset (screen px, +x right, +y down) of a world offset for a heading-up map.
Vec2f HudRadarOffset(float dx, float dz, float headingAzimuth, float pxPerMeter);
// Minimap scale in virtual px per metre (two trace samples: standing, and 47 mph).
float HudRadarScale(float speedMps);
// Minimap stroke scale in virtual px per metre: the trace quads shrink to 0.591 between standing and 47 mph, a little more
// than the map (0.649), so the strokes follow their own linear radius.
float HudRadarStrokeScale(float speedMps);
// Road / icon opacity at `radiusVirtual` px from the minimap centre (radial mask texture of the retail shader).
float HudRadarMaskAlpha(float radiusVirtual);
// Compass icon / beam opacity: fitted to three retail samples (distance and angle from the screen centre).
float HudIconAlpha(float distanceMeters, float relRad);
// Navigator3DArrows (0x004C1BF0): while the player's objective is off the compass, one to three chevrons run outwards
// at that end of it, a step every 0.1 s. side < 0: left end, else right. Positions on the 1280 x 720 virtual screen;
// `x` is the left edge of each square quad, the leading (outermost) one first. Returns the count.
struct HudNavArrow
{
    float x = 0.0f, y = 0.0f, size = 0.0f, alpha = 0.0f;
};
uint32_t HudNavArrows(int side, float seconds, HudNavArrow out[3]);
// Which end the objective is off: -1 left, 1 right, 0 on the compass (0x004C10C0: 10 px beyond the screen's edge;
// behind the camera the side it is on). `right` and `forward` are its offset in the camera's horizontal axes.
int HudNavSide(float right, float forward, float focalPx, float screenWidthPx);
// MeterHUD (0x004B1260): the RPM needle runs from -100 degrees (clockwise from up) at 0 rpm to +80 at the engine's
// maximum (VehiclePP 324) and stays there above it.
float HudRpmNeedleDeg(float rpm, float maxRpm);
// Damage dial (0x004B1330): -130 degrees undamaged, +100 destroyed.
float HudDamageNeedleDeg(float damage01);
// MeterHUD (0x004B0BC0): which COMPTEUR02..05 face the engine's maximum rpm selects (<= 5000, <= 7000, <= 8000, above).
int HudDialSkin(float maxRpm);
SharedUiHudSlot HudDialFaceSlot(float maxRpm); // the loaded face of that number
// Speed shown (0x004B0B30 with 0x004222F0): the length of the velocity, 1.15 times (the speedometer reads high), in km/h
// or mph, cut off (not rounded).
uint32_t HudSpeedValue(const Vec3f& velocityMps, bool mph);
// Odometer (0x004B0D30): whole kilometres (miles) and the tenth digit, both cut off. `meters` is the profile's driven total.
void HudOdometerDigits(float meters, bool mph, uint32_t* whole, uint32_t* tenth);
// Driven distance of one step (0x0042D3E0): length of the velocity times the step.
float HudOdometerStep(const Vec3f& velocityMps, float dt);
// Camp name banner (0x004A54B0): fully visible for 3 s after the HUD starts, fading out over the next second.
float HudBannerAlpha(float secondsSinceStart);
// Minimap line layers (the three coloured 8x8 textures of the trace): by GwRoad_Z polyline type.
// Where a HUD texture is not fully transparent: the first and last such column of every row. The HUD draws only that
// part with hudcheap=1; empty rows and columns cost fill on the GPU and leave the picture as it is.
struct HudAlphaShape
{
    int32_t width = 0, height = 0;
    std::vector<int16_t> first, last; // per row; first > last: the row is empty
};
// Level 0 of a DXT5 or A8R8G8B8 picture. False for anything else.
bool BuildHudAlphaShape(const uint8_t* pixels, size_t bytes, int32_t width, int32_t height, uint8_t formatCode,
                        HudAlphaShape* out);
// The part of the width that a linear texture read between the heights v0 and v1 can find anything in. False: nothing.
bool HudAlphaSpan(const HudAlphaShape& shape, float v0, float v1, float* u0, float* u1);

// A DXT5 picture at half the width and height as A8R8G8B8, each texel the mean of four (colours weighted by alpha).
bool HalveDxt5Picture(const uint8_t* pixels, size_t bytes, int32_t width, int32_t height, std::vector<uint8_t>* out);

// Groups of the HUD left out, to measure what each costs (tunable hudparts, 0: nothing).
enum HudPart : uint32_t
{
    kHudPartMapDisc = 1u,
    kHudPartMapRoads = 2u,
    kHudPartDialFace = 4u,
    kHudPartNeedles = 8u,
    kHudPartRaceBoxes = 16u,
    kHudPartTexts = 32u,
    kHudPartCompass = 64u, // with the route arrows and the navigator
    kHudPartRest = 128u,   // map icons, player arrow, name banner
};
uint32_t HudPartsLeftOut();

enum class HudRoadLayer : uint8_t { Dim, Orange, Blue, White };
// Colour of a road on the small map by its class (0x006F24A0, 0x004A3750), and the width of its quad in metres (0x0049EFE0).
HudRoadLayer HudRoadLayerOfType(uint32_t roadType);
float HudRoadMetres(uint32_t roadType);

// The compass strip with "GPS: No": gone in a race, still there in free ride (PC captures race_go and freeride_hud:
// the script command SetHudsVisibleState applies the option when a race switches the HUD on).
inline bool HudCompassShown(bool navigatorShown, bool gps, bool inRace) { return navigatorShown && (gps || !inRace); }

// What the compass and the small map mark in free ride (compass_marks.h fills the list).
enum class HudMark : uint8_t
{
    Career, // not won yet
    CareerBronze,
    CareerSilver,
    CareerGold,
    Challenge,
    ChallengeWon,
    Livery,
    Vista,
    TruckVista,
    TruckLivery,
    TruckChallenge,
    Maverick,
    Count,
};

struct HudMarkAt
{
    Vec3f pos;
    HudMark mark;
};

SharedUiHudSlot HudMarkIcon(HudMark mark, bool minimap);
// Colour of the beam under a mark: orange for races and their trucks, blue for liveries, green for vista points, violet for
// Mavericks (Param/pp001.tsc, PP 2, 5, 11 and 17, by 64 as in the trace; the vertex colour ends at 1).
Vec3f HudMarkBeam(HudMark mark);

struct HudExtraTelemetry
{
    float damageNormalized = 0.0f; // [0..1] for the small damage dial
    // Chase camera: the compass, minimap and light beams follow it. Without it the vehicle heading is used.
    Vec3f cameraForward = {0.0f, 0.0f, 1.0f};
    const float* viewMatrix = nullptr; // 16 floats, row-vector convention
    const float* projMatrix = nullptr;
    // Free ride: the marks, the hub camp and the camp name shown after spawning.
    const HudMarkAt* marks = nullptr;
    uint32_t markCount = 0u;
    bool hasCamp = false;
    Vec3f campPos = {0.0f, 0.0f, 0.0f};
    const char* bannerTitle = nullptr;
    const char* bannerStatus = nullptr; // second line; null: offline free ride
    float bannerAlpha = 0.0f;
    float engineMaxRpm = 7000.0f; // VehiclePP 324 of the player's vehicle: scale of the rpm dial
    float timeSeconds = 0.0f;     // Running time, for the navigator's arrows
    bool navigatorArrows = true;  // The 3D GPS option
    // The GPS route (gps_route.h): the way still ahead on the small map, and the chevrons over it (position, direction).
    const float* routeXZ = nullptr; // routeCount pairs
    uint32_t routeCount = 0u;
    const Vec3f* routeArrowAt = nullptr;
    const Vec3f* routeArrowDir = nullptr;
    uint32_t routeArrowCount = 0u;
};

struct SharedUiBitmapInfo
{
    uint32_t matLinkId = 0u;
    uint32_t bmLinkId = 0u;
    int32_t width = 0;
    int32_t height = 0;
    uint8_t formatCode = 0u;
    float meanR = 0.0f;
    float meanG = 0.0f;
    float meanB = 0.0f;
    float meanA = 0.0f;
    float opaqueFrac = 0.0f;
    bool hasPixels = false;
};

struct SharedUiCatalogReport
{
    bool groupFound = false;
    uint32_t groupEntryCount = 0u;
    uint32_t resolvedBitmapCount = 0u;
    uint32_t resolvedSlotCount = 0u;
    int32_t slotEntryIndex[kSharedUiSlotCount] = {
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1
    };
    uint32_t slotMatLinkId[kSharedUiSlotCount] = {};
    uint32_t slotBmLinkId[kSharedUiSlotCount] = {};

    // Stage E9c additive TopMenu/Garage icon slots (resolved alongside base 11 slots)
    uint32_t resolvedIconCount = 0u;
    int32_t iconEntryIndex[kSharedUiIconSlotCount] = {
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1
    };
    uint32_t iconMatLinkId[kSharedUiIconSlotCount] = {};
    uint32_t iconBmLinkId[kSharedUiIconSlotCount] = {};

    // Stage R1c additive retail in-game HUD slots (dials, needles, compass & minimap icons)
    uint32_t resolvedHudCount = 0u;
    uint32_t hudMatLinkId[kSharedUiHudSlotCount] = {};
    uint32_t hudBmLinkId[kSharedUiHudSlotCount] = {};
    std::vector<SharedUiBitmapInfo> entries;
};

// Decodes block-level mean RGB/A & opacity coverage for DXT1 (14), DXT3 (15), and DXT5 (16) bitmaps.
bool ComputeUiBitmapColorStats(const uint8_t* pixels, size_t pixelBytes,
                               int32_t width, int32_t height, uint8_t formatCode,
                               SharedUiBitmapInfo* out);

// Resolves semantic SharedUiSlot entries from candidate UI material/bitmap stats:
// matches known retail CRCs first, then falls back cleanly by dimensions/opacity/color stats.
uint32_t ResolveSharedUiSlots(SharedUiCatalogReport* report);

// Portable host-testable inspector usable with SharedArchiveCatalog or any compatible catalog type.
template <typename CatalogT>
inline bool InspectSharedUiCatalog(const CatalogT& catalog, SharedUiCatalogReport* out)
{
    if (!out)
        return false;
    *out = SharedUiCatalogReport();

    std::vector<uint32_t> matLinks;
    if (!catalog.FindMaterialObjGroup(kSharedUiGroupCrc, &matLinks) || matLinks.empty())
        return false;

    out->groupFound = true;
    out->groupEntryCount = static_cast<uint32_t>(matLinks.size());
    out->entries.reserve(matLinks.size());

    for (size_t i = 0u; i < matLinks.size(); ++i)
    {
        DpcMaterial mat;
        if (!catalog.FindMaterialByLinkId(matLinks[i], &mat))
            continue;
        const uint32_t bmLink = mat.textureLinkIds[0];
        if (bmLink == 0u)
            continue;
        DpcBitmap bm;
        if (!catalog.FetchBitmapByLinkId(bmLink, &bm))
            continue;

        SharedUiBitmapInfo info;
        info.matLinkId = mat.linkId;
        info.bmLinkId = bmLink;
        info.width = bm.width;
        info.height = bm.height;
        info.formatCode = bm.formatCode;
        info.hasPixels = !bm.pixels.empty();
        if (info.hasPixels)
            ComputeUiBitmapColorStats(bm.pixels.data(), bm.pixels.size(), bm.width, bm.height, bm.formatCode, &info);
        out->entries.push_back(info);
        ++out->resolvedBitmapCount;
    }

    for (size_t i = 0u; i < kSharedUiHudSlotCount; ++i)
    {
        DpcMaterial mat;
        if (!catalog.FindMaterialByLinkId(kSharedUiHudMatIds[i], &mat) || mat.textureLinkIds[0] == 0u)
            continue;
        out->hudMatLinkId[i] = mat.linkId;
        out->hudBmLinkId[i] = mat.textureLinkIds[0];
        ++out->resolvedHudCount;
    }

    out->resolvedSlotCount = ResolveSharedUiSlots(out);
    return out->resolvedSlotCount > 0u;
}

#ifdef __vita__

struct SharedUiAtlas
{
    bool loaded = false;
    uint32_t resolvedSlotCount = 0u;
    DpcScene scene;
    GxmUploadedScene gpu;
    const EngineMaterial* slots[kSharedUiSlotCount] = {};

    const EngineMaterial* Slot(SharedUiSlot s) const
    {
        const size_t idx = static_cast<size_t>(s);
        return (idx < kSharedUiSlotCount) ? slots[idx] : nullptr;
    }

    const EngineMaterial* menuTopBanner = nullptr;
    const EngineMaterial* menuBottomBanner = nullptr;
    const EngineMaterial* menuRowStrip = nullptr;
    const EngineMaterial* menuSelectBar = nullptr;
    const EngineMaterial* menuSelectHalo = nullptr;
    const EngineMaterial* infoBox = nullptr;
    const EngineMaterial* hudRankBanner = nullptr;
    const EngineMaterial* hudTimerBar = nullptr;
    const EngineMaterial* hudWideBar = nullptr;
    const EngineMaterial* radarVignette = nullptr;
    const EngineMaterial* fuelIcon = nullptr;

    // Stage E9c additive TopMenu/Garage icon pointers
    const EngineMaterial* icons[kSharedUiIconSlotCount] = {};
    const EngineMaterial* topMenuIcons[6] = {};
    const EngineMaterial* topMenuHalo = nullptr;
    const EngineMaterial* mapFuelIcon = nullptr;
    const EngineMaterial* garagePerfGrey = nullptr;
    const EngineMaterial* garagePerfYellow = nullptr;

    // Stage R1c additive retail in-game HUD pointers (dials, needles, compass & minimap sprites)
    uint32_t resolvedHudCount = 0u;
    const EngineMaterial* hudSlots[kSharedUiHudSlotCount] = {};
    HudAlphaShape hudShapes[kSharedUiHudSlotCount];
    // The dial faces once more, filtered to 256 x 256 (hudcheap 4); null where the face is not larger than that.
    const EngineMaterial* hudSmall[kSharedUiHudSlotCount] = {};
    HudAlphaShape hudSmallShapes[kSharedUiHudSlotCount];
    const EngineMaterial* HudSlot(SharedUiHudSlot s) const
    {
        const size_t idx = static_cast<size_t>(s);
        return (idx < kSharedUiHudSlotCount) ? hudSlots[idx] : nullptr;
    }
};

// Neutral colours and alpha blending, as the 2D shader needs them.
void NormalizeUiMaterialParams(DpcMaterial* mat);
// Drops the largest levels of a texture until no side is longer than maxDim.
void TrimUiBitmapToMaxDim(DpcBitmap* bm, int32_t maxDim);
bool LoadSharedUiAtlas(Renderer* r, const SharedArchiveCatalog& catalog,
                       uint32_t handleBase, SharedUiAtlas* out);
void ReleaseSharedUiAtlas(Renderer* r, SharedUiAtlas* atlas);

#endif // __vita__

// ---------------------------------------------------------------------------------------------------------
// 6. Portable MapHUD Radar Projector & PS Vita 2D Menu / HUD Drawers
// ---------------------------------------------------------------------------------------------------------

// Stage R1c: Portable text measurement helper using LoadedFont glyph advances (8 px fallback for debug font).
float MeasureTextWidthPx(const dpc::LoadedFont* font, const char* text);

#ifdef __vita__

// Stage R1c: Draws text scaled horizontally/vertically to fit inside maxWidthPx with clean margin & no overflow.
void DrawFittedText(Renderer* r, const dpc::LoadedFont* font,
                    float x, float y, float maxWidthPx,
                    const char* text, const Vec4f& baseColor, float z,
                    bool centerAlign = false, float maxScale = 1.0f);

// Stage E9c full multi-screen retail menu renderer (PressStart + 6-tab TopMenu).
void DrawFullMenuOverlay2D(Renderer* r,
                           const dpc::LoadedFont* fontSmall, const dpc::LoadedFont* fontLarge,
                           const EngineMaterial* solidUiMat, const EngineMaterial* splashMat,
                           const IngameMenuState& menu,
                           const CareerCatalog& career,
                           const std::vector<PlayableEvent>& events,
                           const PlayerProfileSave& profile,
                           uint32_t vehicleCount,
                           const char* vehArchiveName,
                           const char* weatherLabel,
                           const char* clockStr,
                           const HudVehicleMenuInfo* vehInfo = nullptr,
                           const SharedUiAtlas* uiAtlas = nullptr,
                           const TrTextCatalog* trText = nullptr);

// Stage E9c 7-row modal pause overlay (Resume, Restart, World Map, Garage & Driver, Heliport, Options, Quit).
void DrawPauseMenuOverlay2D(Renderer* r,
                            const dpc::LoadedFont* fontSmall, const dpc::LoadedFont* fontLarge,
                            const EngineMaterial* solidUiMat,
                            const IngameMenuState& menu,
                            const SharedUiAtlas* uiAtlas = nullptr,
                            const TrTextCatalog* trText = nullptr);

// Live checkpoint placement of the race editor.
// Drawn centered / mid-screen so all 4 CI HUD probe boxes remain completely untouched.
void DrawFreeRoamEditorHudOverlay2D(Renderer* r,
                                    const dpc::LoadedFont* fontSmall,
                                    const EngineMaterial* solidUiMat,
                                    const CustomRaceEditorState& editor,
                                    const TrTextCatalog* trText = nullptr);

// The roads of the small map, the dearest part of the HUD (docs/CONSOLE_TESTING.md, "Races"): asked for once the camera of
// the picture stands, then made by a frame worker with RunHudMapRoads. The HUD takes them when vehicle and heading are still
// the same, and otherwise makes them itself. `heading`: HudCompassAzimuth of the camera.
void AskHudMapRoads(const VehicleState& veh, float heading, const WorldTerrain* terrain);
void RunHudMapRoads();

void DrawIngameHudAndRadar2D(Renderer* r,
                             const dpc::LoadedFont* fontSmall, const dpc::LoadedFont* fontLarge,
                             const EngineMaterial* solidUiMat,
                             const PlayableEvent& activeEvent,
                             const VehicleState& veh,
                             const WorldTerrain* terrain,
                             const RaceCourse* hasCourse,
                             const RaceSession* raceSess,
                             const PlayerProfileSave& profile,
                             const IngameMenuState* pauseMenu,
                             const Vec3f* opponentRadarPositions = nullptr,
                             uint32_t opponentRadarCount = 0u,
                             const SharedUiAtlas* uiAtlas = nullptr,
                             const TrTextCatalog* trText = nullptr,
                             const HudExtraTelemetry* extra = nullptr);

#endif // __vita__

} // namespace fuelgx
