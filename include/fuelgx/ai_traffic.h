// fuelgx/ai_traffic.h
//
// Stage E6b: Multi-Car AI Opponents (IAManipulator_G, IAPathBlockManager, IAOnroadFollower_G,
// IAOffroadFollower_G) & Free-Ride Hub Traffic (TrafficManipulator_G, IACarVisibleObject).
//
// Reverse-engineered against libfuel.obj:
//   - IAManipulator_G (0x009AEC74): EMD_SetNbIA, EMD_SetAIElasticParam, EMD_SetFilterIA, AddMissionIASpeed
//   - IAPathBlockManager (0x009C4FB4), IAOnroadFollower_G (0x009C4F0C), IAOffroadFollower_G (0x009C4ED4)
//   - TrafficManipulator_G (0x009C37BC) & IACarVisibleObject (0x009B3258): AddHubTrafficVehicle roamers
//
// Compiles cleanly with -std=c++17 -Wall -Wextra -Werror -O2 -fno-exceptions -fno-rtti on both
// 64-bit POSIX host and 32-bit PS Vita (__vita__).
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <string>
#include <vector>

#include "fuelgx/dpc_mesh.h"
#include "fuelgx/ingame_vehicle.h"
#include "fuelgx/race_rtc.h"
#include "fuelgx/retail_ai_driver.h"
#include "fuelgx/retail_traffic.h"
#include "fuelgx/vehicle_specs.h"
#include "fuelgx/vita_platform.h"
#include "fuelgx/world_lod.h"
#include "fuelgx/world_terrain.h"

namespace fuelgx
{

// ---------------------------------------------------------------------------------------------------------
// 1. Constants & Retail AI / Hub Traffic .tsc Script Configurations
// ---------------------------------------------------------------------------------------------------------

constexpr uint32_t kMaxAiOpponents        = 12u; // AddMissionParam lists up to twelve
constexpr uint32_t kMaxHubTrafficVehicles = 5u; // 0x005C33F0

// Per-mission AI configuration parsed from EMD_Begin .. EMD_End blocks in:
//   GameTsc/Story/miss_official.tsc, missChallenge.tsc, indianMissions.tsc, allGeneratedMissions.tsc.
struct EmdAiMissionConfig
{
    std::string missionName;
    uint32_t missionCrc          = 0u;
    uint32_t nbAi                = 0u;     // Clamped to [0 .. kMaxAiOpponents] (0 args -> 0)
    float elasticGain          = 1.8f;   // EMD_SetAIElasticParam; the retail drivers do not read these
    float elasticMinFactor     = 0.35f;
    float elasticRefDistMeters = 200.0f;
    uint8_t filterFlags[16]      = {};     // EMD_SetFilterIA category filter values (up to 16 entries)
    uint8_t filterCount          = 0u;     // Number of parsed filter entries in [0 .. 16]
    std::vector<Vec2f> forcedStartPositionsXZ; // EMD_ForceStartPosition <x> <z> entries
};

// Per-mission AI speed preset (not used by the drivers) parsed from AddMissionIASpeed "<missionName>" <arg1> <arg2> in hubinfos.tsc.
struct MissionIaSpeedEntry
{
    std::string missionName;
    uint32_t missionCrc = 0u;
    std::string speedPresetTag1;
    std::string speedPresetTag2;
};

// Special Free-Roam vehicle classifications parsed from AddHubTrafficVehicle radarType in hubinfos.tsc:
//   - Radar_VistaPoint    (19 in retail hubinfos.tsc)
//   - Radar_VehicleLivery (19 in retail hubinfos.tsc)
//   - Radar_Challenge     (19 in retail hubinfos.tsc)  -> 57 total Roaming Doppler Trucks
//   - Vehicle             (15 in retail hubinfos.tsc)  -> 15 total Mavericks (gated by CR* mission unlock)
enum class HubSpecialVehicleKind : uint8_t
{
    NormalTraffic    = 0,
    DopplerVista     = 1,
    DopplerLivery    = 2,
    DopplerChallenge = 3,
    Maverick         = 4,
};

HubSpecialVehicleKind ClassifyHubSpecialVehicleKind(const char* radarType);

// Hub traffic zone & roamer definition parsed from AddHubTrafficVehicle in GameTsc/Story/hubinfos.tsc:
//   AddHubTrafficVehicle "<hubName>" <radarType> <meshId> <x1:int> <x2:int> <z1:int> <z2:int> <missionId>
struct HubTrafficZoneDef
{
    std::string hubName;
    uint32_t hubCrc = 0u;
    std::string radarType;
    uint32_t radarTypeCrc = 0u;
    HubSpecialVehicleKind kind = HubSpecialVehicleKind::NormalTraffic;
    std::string meshId;
    uint32_t meshIdCrc = 0u;
    int32_t minX = 0;
    int32_t maxX = 0;
    int32_t minZ = 0;
    int32_t maxZ = 0;
    std::string missionId;
    uint32_t missionCrc = 0u;
    std::string missionUnlockRef; // CR* mission ID required before a Maverick spawns

    bool ContainsXZ(float x, float z, float marginMeters = 0.0f) const
    {
        return x >= (static_cast<float>(minX) - marginMeters) &&
               x <= (static_cast<float>(maxX) + marginMeters) &&
               z >= (static_cast<float>(minZ) - marginMeters) &&
               z <= (static_cast<float>(maxZ) + marginMeters);
    }
};

// The number of a zone's vehicle among the radar trucks or among the mavericks, as saves count them.
uint32_t SpecialVehicleNumber(const std::vector<HubTrafficZoneDef>& zones, uint32_t zone);

// Combined parsed AI + Hub Traffic script catalog with O(N) CRC/name lookups.
struct AiTrafficCatalog
{
    std::vector<EmdAiMissionConfig> emdConfigs;
    std::vector<MissionIaSpeedEntry> missionSpeeds;
    std::vector<HubTrafficZoneDef> trafficZones;

    const EmdAiMissionConfig* FindEmdConfigByCrc(uint32_t missionCrc) const;
};

// Parses EMD_Begin .. EMD_End blocks (EMD_SetName, EMD_SetNbIA, EMD_SetAIElasticParam, EMD_SetFilterIA)
// and appends completed mission configs into *outConfigs. Returns number of mission blocks parsed.
uint32_t ParseEmdAiConfigsFromTscText(const char* text, size_t textLen,
                                      std::vector<EmdAiMissionConfig>* outConfigs);
bool ParseEmdAiConfigsFromVfs(platform::Vfs* vfs,
                              std::vector<EmdAiMissionConfig>* outConfigs,
                              const char* virtualPath = "GameTsc/Story/miss_official.tsc");

// Parses AddMissionIASpeed and AddHubTrafficVehicle commands from hubinfos.tsc text and appends them
// into *outSpeeds and *outTrafficZones (either pointer may be null if only one list is needed).
// Returns total recognized directives parsed.
uint32_t ParseHubAiAndTrafficFromTscText(const char* text, size_t textLen,
                                         std::vector<MissionIaSpeedEntry>* outSpeeds,
                                         std::vector<HubTrafficZoneDef>* outTrafficZones);
bool ParseHubAiAndTrafficFromVfs(platform::Vfs* vfs,
                                 std::vector<MissionIaSpeedEntry>* outSpeeds,
                                 std::vector<HubTrafficZoneDef>* outTrafficZones,
                                 const char* virtualPath = "GameTsc/Story/hubinfos.tsc");

// Convenience overloads populating an AiTrafficCatalog directly.
bool ParseEmdAiConfigsFromVfs(platform::Vfs* vfs, AiTrafficCatalog* outCatalog,
                              const char* virtualPath = "GameTsc/Story/miss_official.tsc");
bool ParseHubAiAndTrafficFromVfs(platform::Vfs* vfs, AiTrafficCatalog* outCatalog,
                                 const char* virtualPath = "GameTsc/Story/hubinfos.tsc");

const EmdAiMissionConfig* FindEmdAiMissionConfig(const std::vector<EmdAiMissionConfig>& configs,
                                                 uint32_t missionCrc);
const EmdAiMissionConfig* FindEmdAiMissionConfigByName(const std::vector<EmdAiMissionConfig>& configs,
                                                       const char* missionName);

// ---------------------------------------------------------------------------------------------------------
// 2. IAPathBlockManager / IAOnroadFollower_G / IAOffroadFollower_G Multi-Car AI Racing
// ---------------------------------------------------------------------------------------------------------

// RetailTouch::id of the vehicles; the static world starts at kObstacleWorld
constexpr int kObstaclePlayer = 0, kObstacleRacer = 1, kObstacleTraffic = 100, kObstacleWorld = 1000;

// What the computer vehicles need beyond the course and the roads. Without it (or without VehiclePP data) no vehicle
// runs the full simulation: they are drawn where their driver is.
struct ComputerVehicleContext
{
    const VehicleSpecDatabase* specs = nullptr;
    const std::vector<int32_t>* specIndices = nullptr; // Entry of `specs` per vehicle of the catalog
    const RetailSurfaceSource* surfaces = nullptr;
    const VehicleSpecEntry* playerSpec = nullptr;
    VehicleStepBatch* batch = nullptr;                 // The caller moves the simulated vehicles; without it each moves alone
    // Boxes of the objects near a point that racing drivers go round; without it they see only each other
    void (*driverBoxes)(void* user, const Vec3f& centre, float radius, std::vector<RetailAiBox>* out) = nullptr;
    void* driverBoxesUser = nullptr;
    // Solid object straight below a point; without it racing drivers know only the terrain
    bool (*solidBelow)(void* user, const Vec3f& from, float reach, float* y, Vec3f* normal) = nullptr;
    void* solidBelowUser = nullptr;
    bool hasView = false;                              // Vehicles in view are simulated first
    Vec3f eye = {0.0f, 0.0f, 0.0f}, view = {0.0f, 0.0f, 1.0f};
    struct AiOpponentState* playerDriver = nullptr; // Tests: plans a way for the player's vehicle too (StartPlayerDriver)
};

struct AiCorridorPath
{
    bool valid = false;
    bool isClosedLoop = false;
    float totalLengthMeters = 0.0f;
    uint32_t onroadSegmentCount = 0u;
    uint32_t offroadSegmentCount = 0u;

    std::vector<Vec3f> points;             // Middle of the way through start -> gates -> finish
    std::vector<float> cumulativeLengths;  // Strictly monotonic lengths on the map [0 .. totalLengthMeters]
    std::vector<Vec3f> tangents;           // Unit 3D forward tangents
    std::vector<Vec3f> rightNormals;       // Unit horizontal right normals {-fwdXZ.z, 0, fwdXZ.x}
    std::vector<float> halfWidths;         // Room to either side: that of the road or gate, 30 m off the network
    std::vector<uint8_t> onRoadFlags;      // 1 on the road network, 2 on the track of a circuit

    // Waypoint index & cumulative arc-length of each course gate [0 .. GatesPerLap() - 1] along lap 1.
    std::vector<uint32_t> gateWaypointIndices;
    std::vector<float> gateArcLengths;
};

// The way through start -> checkpoints -> finish gate (and back to gate 0 with several laps), over the road network
// like the original (retail_race_route.h), with or without the short cuts.
bool BuildAiCorridorPath(const RaceCourse& course, const WorldTerrain* terrain, bool shortCuts, AiCorridorPath* out);

struct RacerStandingEntry
{
    bool isPlayer               = false;
    int32_t aiIndex             = -1; // -1 for player, 0 .. activeAiCount - 1 for AI opponent
    uint32_t rank               = 1u; // 1 .. totalRacers (1 = 1st place)
    uint32_t checkpointsCleared = 0u;
    uint32_t currentLap         = 1u;
    bool finished               = false;
    float finishTimeSec         = 0.0f;
    float progressScore         = 0.0f;
};

struct RaceStandings
{
    uint32_t playerRank        = 1u; // 1 .. totalRacers (1 = 1st place)
    uint32_t totalRacers       = 1u; // 1 + activeAiCount (1 .. 8)
    uint32_t finishedCount     = 0u;
    float gapToLeaderMeters    = 0.0f;
    float gapToNearestMeters   = 0.0f;
    RacerStandingEntry entries[kMaxAiOpponents + 1u] = {};
};

struct AiOpponentState
{
    bool active               = false;
    mutable bool small        = false; // left out of the last picture for its size (VehicleTooSmall)
    mutable bool driverSmall  = false; // the same of its driver
    uint32_t slotIndex        = 0u;
    int gridRow               = 0;    // 0 = front
    uint32_t vehicleModelIdx  = 0u;
    uint8_t liveryColorIdx    = 1u;   // Paint (AddVehicleColor), see InitAiRacePack
    bool onShortCuts          = false; // Follows AiRacePack::shortCuts, not corridor
    float corridorArcMeters   = 0.0f; // Driven along that AiCorridorPath, all laps
    Vec3f corridorPoint       = {0.0f, 0.0f, 0.0f}; // The corridor there
    float progressScore       = 0.0f; // Latest ComputeRaceProgressMeters score

    RetailAiDriver driver;
    RetailAiPath path;                // The stretch of the corridor ahead of the driver ...
    float pathArcs[kRetailAiMaxPathPoints] = {}; // ... and where its points are along the corridor
    RetailAiBlocks blocks;            // Objects on `path` ...
    bool blocksKnown = false;         // ... once it is new
    bool touched    = false;          // By the player, since the last look for the hunt
    bool simulated  = false;          // The vehicle runs the full simulation and chases the driver
    float resetTime = 0.0f;           // Seconds it has been waiting to be put back on the course
    float unpaved   = 1.0f;           // 0 on tarmac .. 1 off road ...
    Vec3f unpavedAt = {1.0e9f, 0.0f, 0.0f}; // ... looked up here

    VehicleState vehState;
    RaceSession raceSession;
};

struct AiRacePack
{
    bool initialized           = false;
    uint32_t activeCount       = 0u;     // Clamped in [0 .. kMaxAiOpponents]
    uint32_t missionCrc        = 0u;

    uint32_t stepCount = 0u;
    uint32_t randomState = 1u;
    AiCorridorPath corridor;  // Without short cuts: everybody's distance is measured along it
    AiCorridorPath shortCuts; // The way with them, valid only if it is another one
    AiOpponentState opponents[kMaxAiOpponents] = {};
    Vec3f playerStart = {0.0f, 0.0f, 0.0f}; // The player's place on the grid
    RaceStandings standings;
};

struct RaceGridPlace
{
    Vec3f position = {0.0f, 0.0f, 0.0f};
    int row = 0;
};

// Starting places (0x006212E0): two abreast 7 m apart, a row every 10 m back along the road, front row first. The last
// of the places 0..opponents is the player's; without opponents the player starts at course.startPos.
void BuildRaceGrid(const RaceCourse& course, const WorldTerrain* terrain, const std::vector<Vec2f>& forced,
                   uint32_t count, std::vector<RaceGridPlace>* out);

// Where InitAiRacePack, called with the same, puts the player; the height is that of the start line.
Vec3f PlayerGridPlace(const RaceCourse& course, const WorldTerrain* terrain, const EmdAiMissionConfig* cfg, uint32_t defaultNbAi,
                      uint32_t listed);

// Continuous race progress metric strictly monotonic with:
//   (sess.phase == RacePhase::Finished ? 1 : 0, sess.currentLap, sess.checkpointsCleared, -distToActiveGate).
float ComputeRaceProgressMeters(const RaceCourse& course, const RaceSession& sess, const Vec3f& pos);

// Puts the opponents on the starting grid, the last of them in front. Their number is `listed`, the length of the
// vehicle list of AddMissionParam (0x00575B00); if that is 0 the one of `cfg`, without it `defaultNbAi`. Opponent i gets
// paint (firstPaint + i) % 10 of its vehicle; the original draws a new first paint for every race (0x004F07D0).
void InitAiRacePack(AiRacePack* pack,
                    const RaceCourse& course,
                    const WorldTerrain* terrain,
                    const VehicleCatalog& cat,
                    const EmdAiMissionConfig* cfg,
                    uint32_t defaultNbAi = 3u,
                    TerrainSampleFn terrainFn = nullptr,
                    void* terrainUser = nullptr,
                    uint32_t listed = 0u,
                    uint32_t firstPaint = 1u);

// For tests: a driver like the opponents' for the player's vehicle, which stands on the grid. StepAiRacePack moves it when
// ComputerVehicleContext::playerDriver names it, and DrivePlayer then operates the vehicle. Afterwards its driver.resetWanted
// tells that it is stuck: put the vehicle where PlayerPutBackPlace says, and ResumePlayerDriver goes on from there.
void StartPlayerDriver(const AiRacePack& pack, const RaceCourse& course, const VehicleState& player, float targetSeconds,
                       AiOpponentState* out);
VehicleInput DrivePlayer(const AiOpponentState& driver, VehicleState* player);
void PlayerPutBackPlace(const AiOpponentState& driver, const VehicleState& player, Vec3f* place, float* headingRad);
void ResumePlayerDriver(AiOpponentState* driver, const VehicleState& player);

// Gives every driver its role and schedule (0x00616D70). `targetSeconds` is the mission's gold, silver or bronze time
// for careerDifficulty 2 (Legend), 1 or 0; without one a guess from the length of the course is used.
void SetAiRacePackSchedule(AiRacePack* pack, const RaceCourse& course, uint8_t careerDifficulty, float targetSeconds);

// Gives opponent i the vehicle `infoIds[i % count]` (0x00620E30): numbers of AddMissionParam, see
// VehicleSpecEntry::infoIndex. `specIndices` holds the specs of the vehicles in the catalog. Returns how many
// opponents got theirs; one whose vehicle is not in the catalog keeps what it has.
uint32_t AssignRaceVehicles(AiRacePack* pack, const std::vector<uint32_t>& infoIds, const VehicleSpecDatabase& specs,
                            const std::vector<int32_t>& specIndices);

// Steps the retail driver of every active opponent (retail_ai_driver.h), its vehicle and its race session, and updates
// pack->standings.
void StepAiRacePack(AiRacePack* pack,
                    const RaceCourse& course,
                    const WorldTerrain* terrain,
                    const VehicleCatalog& cat,
                    const VehicleState& playerVeh,
                    const RaceSession& playerSession,
                    float dt,
                    TerrainSampleFn terrainFn = nullptr,
                    void* terrainUser = nullptr,
                    const ComputerVehicleContext* context = nullptr);

// Metres to the finish of the player and of every opponent, as the original counts them (0x005C21A0): along the way of
// the course, never less than straight from gate to gate.
void MeasureRaceDistances(const AiRacePack& pack, const RaceCourse& course, const Vec3f& playerPosition,
                          const RaceSession& playerSession, float* playerMetres, float aiMetres[kMaxAiOpponents]);

// Evaluates sorted live race standings (1st .. Nth place) across the player and all active AI opponents.
void EvaluateRaceStandings(const AiRacePack& pack,
                           const RaceCourse& course,
                           const VehicleState& playerVeh,
                           const RaceSession& playerSession,
                           RaceStandings* outStandings);

// The hunt: who was touched by the player is caught, once each (0x0062FBC0). Knock-Out:
// last-place elimination rules, updating playerSession and pack->standings in place.
void StepChallengeAiRules(RaceSession* playerSession,
                          const RaceCourse& course,
                          AiRacePack* pack,
                          const VehicleState& playerVeh,
                          const WorldTerrain* terrain,
                          float dt);

// ---------------------------------------------------------------------------------------------------------
// 3. TrafficManipulator_G: free-ride traffic and special vehicles
// ---------------------------------------------------------------------------------------------------------

struct HubTrafficVehicle
{
    bool active             = false;
    mutable bool small      = false; // as in AiOpponentState
    mutable bool driverSmall = false;
    uint32_t key            = 0u;    // Car of `traffic` that this vehicle stands for
    Vec3f target            = {0.0f, 0.0f, 0.0f}; // Where the vehicle should be
    bool simulated          = false; // The vehicle runs the full simulation and chases the target
    bool touched            = false; // By the player, since the last look for captures
    uint32_t vehicleModelIdx = 0u;
    uint32_t paint          = 1u;    // Number of an AddVehicleColor line, or a colour (kPaintIsColour)
    HubSpecialVehicleKind specialKind = HubSpecialVehicleKind::NormalTraffic;
    int32_t sourceZoneIndex = -1;    // >= 0: the special vehicle of this zone
    uint32_t meshIdCrc      = 0u;
    uint32_t missionUnlockCrc = 0u;
    bool captured           = false;
    VehicleState vehState;

    // The cars of the loops drive without anybody in them, only a special vehicle has a driver (0x005C3D70 gives 0x005C4640 a 0 or a 1
    // for vehicle +0x1A4A, without which 0x005C8940 makes none). The class of the vehicle does not matter.
    bool HasDriver() const { return sourceZoneIndex >= 0; }
};

struct HubTrafficPack
{
    bool initialized       = false;
    bool started           = false;
    uint32_t activeCount   = 0u; // Anywhere in `vehicles`
    uint32_t standInFor    = 0u; // Mesh of a Maverick whose own model cannot be had: a vehicle of its class drives instead
    uint32_t specialCapturedCount = 0u;
    uint32_t capturedZoneBits[4] = {}; // Up to 128 zones; set those captured earlier before the first step
    const retail_ground::RoadNetwork* roads = nullptr; // nullptr: those of the terrain
    std::vector<retail_traffic::Zone> zones;
    retail_traffic::Traffic traffic;
    HubTrafficVehicle vehicles[kMaxHubTrafficVehicles] = {};
};

struct HubSpecialCaptureEvent
{
    bool captured              = false;
    HubSpecialVehicleKind kind = HubSpecialVehicleKind::NormalTraffic;
    int32_t slotIndex          = -1;
    int32_t sourceZoneIndex    = -1;
    uint32_t meshIdCrc         = 0u;
    uint32_t missionUnlockCrc  = 0u;
    Vec3f worldPos             = {0.0f, 0.0f, 0.0f};
};

struct HubSpecialMarker
{
    Vec3f position             = {0.0f, 0.0f, 0.0f};
    HubSpecialVehicleKind kind = HubSpecialVehicleKind::NormalTraffic;
    int32_t sourceZoneIndex    = -1;
};

// Paint of a special vehicle: a colour, by its kind and not from its AddVehicleColor lines (0x00574FB0, 0x004ADA20).
uint32_t PaintOfSpecialVehicle(HubSpecialVehicleKind kind);

// Mesh of the Maverick whose model should be loaded for a player at `at`, 0: none. A vehicle exists within 1000 m of its zone; the model
// is wanted from 1500 m on, and one that is loaded (`loaded`) up to 2000 m.
uint32_t MaverickToLoad(const HubTrafficZoneDef* zones, uint32_t zoneCount, const Vec3f& at, uint32_t loaded);

// Cars that go round their loops of roads (retail_traffic.h) and are near the camera exist as vehicles. Elsewhere,
// as at the first camp, there are none. The special vehicle of every zone drives whether or not it was captured; a Maverick
// not before its model is there (`standInFor`).
void StepHubTrafficPack(HubTrafficPack* pack,
                        const WorldTerrain* terrain,
                        const VehicleCatalog& cat,
                        const Vec3f& playerPos,
                        float playerHeadingRad,
                        float dt,
                        const HubTrafficZoneDef* zones = nullptr,
                        uint32_t zoneCount = 0u,
                        TerrainSampleFn terrainFn = nullptr,
                        void* terrainUser = nullptr,
                        const ComputerVehicleContext* context = nullptr);

// True for the special vehicle that the player has touched (0x005C53B0), once; marks it captured.
bool CheckFreeRoamSpecialVehicleCapture(HubTrafficPack* pack, HubSpecialCaptureEvent* outEvent);

// Collects active uncaptured special Free-Roam vehicle markers (Doppler Trucks & Mavericks) with kind.
uint32_t CollectHubSpecialMarkers(const HubTrafficPack* trafficPack,
                                  HubSpecialMarker* outMarkers,
                                  uint32_t maxMarkers);

// ---------------------------------------------------------------------------------------------------------
// 4. Minimap Radar Blip Helper & PS Vita GXM Multi-Vehicle Draw Helper
// ---------------------------------------------------------------------------------------------------------

// Collects world positions of active AI opponents and hub traffic vehicles into outPositions[0..count-1]
// (up to maxPositions) for MapHUD radar opponent blips. Returns number of positions written.
uint32_t CollectOpponentRadarPositions(const AiRacePack* racePack,
                                       const HubTrafficPack* trafficPack,
                                       Vec3f* outPositions,
                                       uint32_t maxPositions);

#ifdef __vita__

// A vehicle at the end of the catalog that has a scene of its own (maverick_model.h)
constexpr uint32_t kNoExtraVehicle = 0xFFFFFFFFu;
struct ExtraVehicleModel
{
    uint32_t index = kNoExtraVehicle;
    const DpcScene* scene = nullptr;
    const GxmUploadedScene* gpu = nullptr;
};

// Distance-culls (<= maxDrawDist) and frustum-cone culls (dot(toVeh, camForward) > -0.35f or within 18 m)
// each active AI opponent and hub traffic vehicle, calling EnqueueVehicleDraws with distinct livery fallback
// materials for each visible vehicle. Returns total submesh draw items enqueued.
// `view`: vehicles outside it are left out; null: all in a wide cone around `camForward`.
uint32_t EnqueueAiAndTrafficDraws(Renderer* r,
                                  const AiRacePack* racePack,
                                  const HubTrafficPack* trafficPack,
                                  const VehicleCatalog& cat,
                                  const DpcScene& vehScene,
                                  const GxmUploadedScene& vehGpu,
                                  const Vec3f& camPos,
                                  const Vec3f& camForward,
                                  float maxDrawDist,
                                  uint32_t* outVehiclesDrawn = nullptr,
                                  uint32_t* outSubmeshesDrawn = nullptr,
                                  const WorldCullView* view = nullptr,
                                  const ExtraVehicleModel& extra = ExtraVehicleModel());

#endif // __vita__

} // namespace fuelgx
