// fuelgx/vehicle_specs.h
//
// Stage E6a: Retail FUEL vehicle specifications, liveries, unlock progression,
// .DPC VehicleCatalog matcher, slot-13 material livery tint helper, and
// spec-driven MVehicle_G off-road driving physics.
//
// Retail data sources parsed at runtime (never embedded in the repo):
//   - Param/VehiclesParam.tsc       (83 VehiclePP .. EndOfVehiclePP blocks, idx 0..678)
//   - GameTsc/Story/VehiclesDef.tsc (83 vehicle metadata/color/UI/unlock records)
//   - GameTsc/Story/VehiclesUnlock.tsc (62 UnlockNeed rules)
//
// Compiles cleanly with -std=c++17 -Wall -Wextra -O2 -fno-exceptions -fno-rtti
// on both 64-bit host and 32-bit PS Vita (__vita__).
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <string>
#include <vector>

#include "fuelgx/dpc_mesh.h"
#include "fuelgx/ingame_vehicle.h"
#include "fuelgx/vita_platform.h"

namespace fuelgx
{

// ---------------------------------------------------------------------------------------------------------
// 1. Retail Vehicle Physics, Livery & Metadata Structures
// ---------------------------------------------------------------------------------------------------------

constexpr uint32_t kRetailSurfaceCount    = 18u; // VPP[246..263]: 18 retail SP_* surface slots (0..17)
constexpr uint32_t kMaxVehicleGears       = 7u;
constexpr uint32_t kVehicleUiParamCount   = 7u;

// Retail FUEL 18-slot SP_* surface classification (0x00521F80, VPP[246..263]).
enum RetailSurfaceType : uint8_t
{
    SP_TARMAC          = 0u,
    SP_FLATDIRTROAD    = 1u,
    SP_ROUGHDIRTROAD   = 2u,
    SP_FLATEARTH       = 3u,
    SP_ROUGHEARTH      = 4u,
    SP_FLATROCK        = 5u,
    SP_ROUGHROCK       = 6u,
    SP_SMALLSTONES     = 7u,
    SP_BIGSTONES       = 8u,
    SP_FLATSAND        = 9u,
    SP_ROUGHSAND       = 10u,
    SP_FLATGRASS       = 11u,
    SP_ROUGHGRASS      = 12u,
    SP_FLATICE         = 13u,
    SP_ROUGHICE        = 14u,
    SP_FLATHARDSNOW    = 15u,
    SP_ROUGHHARDSNOW   = 16u,
    SP_SOFTSNOW        = 17u,
};

struct RetailSurfaceBlend
{
    float weights[kRetailSurfaceCount] = {};
    float waterDepthMeters = 0.0f;
    float wetness = 0.0f; // Rain
    Vec3f colour = {0.5f, 0.5f, 0.5f}; // Of the ground, for what wheels throw up
};

// Where a vehicle asks what is under its wheels.
struct RetailSurfaceSource
{
    void* user = nullptr;
    // The surface at one contact point.
    void (*sample)(void* user, const Vec3f& position, RetailSurfaceBlend* out) = nullptr;
    // Unevenness of loose ground, 0..1; may be null.
    float (*noise)(void* user, float x, float z) = nullptr;
    // Which way a vehicle put back at `position` should look and whether a road is there; leaves both alone when there
    // is neither a road nor a race route. May be null.
    void (*way)(void* user, const Vec3f& position, const Vec3f& forward, float* headingRad, bool* onRoad) = nullptr;
    // Solid objects near a sphere that `self` can run into; may be null.
    int (*obstacles)(void* user, const VehicleState* self, const Vec3f& centre, float radius, RetailObstacle* out,
                     int maxObstacles) = nullptr;
    // Whether a vehicle or something that breaks or falls over touches a sphere: `self` cannot be put back there then
    // (0x00527BF0). May be null.
    bool (*propNear)(void* user, const VehicleState* self, const Vec3f& centre, float radius) = nullptr;
    float rain = 0.0f; // 0..1, washes the vehicles
    // Names ground that never changes (TerrainGroundId): its collision cells are kept from step to step. 0 = asked for
    // every step.
    uint32_t groundId = 0u;
    const RetailStorm* storm = nullptr; // The tornado of a race
};

// The same surface everywhere; `blend` must outlive the result.
RetailSurfaceSource UniformRetailSurface(const RetailSurfaceBlend* blend);

struct VehiclePhysicsProfile
{
    // Summary for menus, HUD and collision response; the simulation reads VehicleSpecEntry::retailParams.
    float massKg             = 1500.0f; // VPP[2]
    float topSpeedKmh        = 180.0f;  // VPP[619], what the original measures speeds against (0x00423380)
    float frontWheelRadius   = 0.38f;   // VPP[49]
    float rearWheelRadius    = 0.38f;   // VPP[50]
    float redlineRpm         = 7000.0f; // VPP[324]
    float idleRpm            = 2000.0f; // VPP[325]
    float enginePowerWatts   = 130000.0f; // VPP[327]
    uint32_t gearCount       = 5u;      // VPP[349]
    float finalDriveRatio    = 6.0f;    // VPP[350]
    float gearRatios[kMaxVehicleGears] = {2.85f, 1.90f, 1.45f, 1.09f, 0.87f, 0.0f, 0.0f}; // VPP[352..358]
};

struct VehicleLiveryColor
{
    uint8_t r = 255u;
    uint8_t g = 255u;
    uint8_t b = 255u;
};

struct VehicleSpecEntry
{
    std::string meshId;
    uint32_t meshIdCrc = 0u;
    int32_t infoIndex = -1;  // Position of its AddVehicleInfo line, the vehicle number of AddMissionParam

    std::string vehClass;    // e.g. "MUSCLE", "SUV", "BUGGY", "TRUCK", "QUAD", "BIKE", "DRAGSTER", "HYDRO"
    std::string terrainType; // e.g. "ROAD", "OFF", "ALL", "NONE"
    int32_t variantNum = 0;
    std::string locKey;
    int32_t price = 0;
    int32_t tier = 1;
    std::string category;    // Driver animation set, see DriverClass in vehicle_rig.h

    std::string dynName;
    uint32_t dynNameCrc = 0u;
    std::string skelName;
    uint32_t skelNameCrc = 0u;
    uint32_t shortNameCrc = 0u; // DpcNameId of meshId without "MESH_ID_" or skelName without "_SKEL"

    std::string pilotSkin;
    std::string wheelFrontName;
    std::string wheelRearName;
    std::string hullName;

    std::string gpsIcon;
    float interfaceParams[kVehicleUiParamCount] = {}; // 7 UI bars in [0..1]
    std::vector<VehicleLiveryColor> liveries;

    int32_t unlockFuelCost = 0;
    std::string unlockReq1;
    std::string unlockReq2;
    bool unlockAlways = false;
    std::string unlockHubName;
    uint32_t unlockHubCrc = 0u;

    bool hasPhysics    = false;
    bool hasDef        = false;
    bool hasUnlockRule = false;

    VehiclePhysicsProfile physics;
    std::vector<float> retailParams;   // All VehiclePP values by number ([0] unused); empty without a param block
    RetailVehicleGeometry retailShape; // Wheel spheres and hull box of the `<dynName>` object; wheelCount 0 = unknown
};

// The picture turns orange from 65,500 m on, as in the menu; at 66,000 m (1) the way back to the track begins (0x0052B4B0).
float WorldEdgeTint(const Vec3f& position);

// The collision box of a computer-driven vehicle that is not simulated (StepComputerVehicle) for those that are: the
// outer one of its two.
bool VehicleObstacle(const VehicleState& vehicle, const VehicleSpecEntry* spec, const VehicleModel* model, RetailObstacle* out,
                     bool outer = true);

struct VehicleSpecDatabase
{
    std::vector<VehicleSpecEntry> entries;
    uint32_t paramBlockCount = 0u;
    uint32_t defEntryCount   = 0u;
    uint32_t totalColorCount = 0u;
    uint32_t unlockRuleCount = 0u;

    int32_t FindEntryByMeshIdCrc(uint32_t crc) const;
    int32_t FindEntryByMeshId(const char* meshId) const;
    int32_t FindEntryByAnyCrc(uint32_t crc) const;
    int32_t FindEntryByInfoIndex(int32_t infoIndex) const;
    const VehicleSpecEntry* GetEntry(int32_t index) const;
};

// ---------------------------------------------------------------------------------------------------------
// 2. Retail .tsc Parsers & VFS / Host Directory Loaders
// ---------------------------------------------------------------------------------------------------------

bool ParseVehiclesParamFromTscText(const char* text, size_t len, VehicleSpecDatabase* outDb);
bool ParseVehiclesParamFromTscText(const std::string& text, VehicleSpecDatabase* outDb);

bool ParseVehiclesDefFromTscText(const char* text, size_t len, VehicleSpecDatabase* outDb);
bool ParseVehiclesDefFromTscText(const std::string& text, VehicleSpecDatabase* outDb);

bool ParseVehiclesUnlockFromTscText(const char* text, size_t len, VehicleSpecDatabase* outDb);
bool ParseVehiclesUnlockFromTscText(const std::string& text, VehicleSpecDatabase* outDb);

// Loads Param/VehiclesParam.tsc, GameTsc/Story/VehiclesDef.tsc, and GameTsc/Story/VehiclesUnlock.tsc
// through `vfs` (case-insensitive on Vita & POSIX). Returns true when param and def scripts parse cleanly.
bool LoadVehicleSpecDatabaseFromVfs(platform::Vfs* vfs, VehicleSpecDatabase* outDb);

// Convenience wrapper creating a temporary Vfs rooted at `gameRootDir`.
bool LoadVehicleSpecDatabaseFromDir(const char* gameRootDir, VehicleSpecDatabase* outDb);

// ---------------------------------------------------------------------------------------------------------
// 3. Surface & Unlock Progression Queries
// ---------------------------------------------------------------------------------------------------------

// Returns true when unlocked from boot (unlockAlways, tier <= 1, or unlockFuelCost <= 0) or when the player
// meets either the fuel threshold or the tier star requirement ((tier - 1) * 2).
bool IsVehicleUnlocked(const VehicleSpecEntry& spec, uint32_t playerStars, uint32_t playerFuel,
                       uint32_t completedRaces = 0u);

// ---------------------------------------------------------------------------------------------------------
// 4. .DPC VehicleCatalog Matcher, Livery Tint Helper & Spec-Driven Physics
// ---------------------------------------------------------------------------------------------------------

// Matches every VehicleModel in `cat` to an entry in `db` (exact CRC match first, then deterministic
// duplicate-free physical archetype fallback). Writes `cat.vehicles.size()` indices into `outSpecIndices`.
// Returns the number of matched models.
uint32_t MatchVehicleCatalogToSpecs(const DpcScene& vehScene, const VehicleCatalog& cat,
                                    const VehicleSpecDatabase& db, std::vector<int32_t>* outSpecIndices);

// Runs the retail vehicle simulation (retail_vehicle_dynamics.h) for `spec` and mirrors the result into `state`.
// Changes other code makes to position, velocity, heading or yaw rate between two calls are applied as impulses.
// Every wheel gets its own surface; without `surfaces` that is tarmac on roads and flat earth elsewhere.
// A vehicle without a VehiclePP block stays where it is.
void StepVehiclePhysicsWithSpec(VehicleState* state, const VehicleModel* model, const VehicleSpecEntry* spec,
                                const VehicleInput& input, float dt, TerrainSampleFn terrainFn, void* terrainUser,
                                const RetailSurfaceSource* surfaces = nullptr);

// Where a computer driver (retail_ai_driver.h) wants its vehicle: the point on the ground between the wheels.
struct VehicleTarget
{
    Vec3f position = {0.0f, 0.0f, 0.0f};
    float orientation[4] = {0.0f, 0.0f, 0.0f, 1.0f}; // x y z w
    Vec3f velocity = {0.0f, 0.0f, 0.0f};
};

// Moves a vehicle the computer drives. Like in the original only the few `simulated` ones run the vehicle simulation
// and chase the target; the others are put there. Without a VehiclePP block a vehicle is never simulated.
void StepComputerVehicle(VehicleState* state, const VehicleModel* model, const VehicleSpecEntry* spec,
                         const VehicleTarget& target, bool simulated, float dt, TerrainSampleFn terrainFn,
                         void* terrainUser, const RetailSurfaceSource* surfaces = nullptr);
// Lets the player's vehicle chase `target` in tests as a simulated computer vehicle does: pedals, steering and pull.
VehicleInput ChaseTargetInput(VehicleState* state, const VehicleTarget& target);

// The simulated vehicles of one frame. They move together in Run, so they can run into each other; of two that touch,
// the one added first counts as the one that hits. Everything passed must stay valid until then.
class VehicleStepBatch
{
public:
    // `id`: RetailTouch::id for the others. The rest as in StepVehiclePhysicsWithSpec.
    void AddDriven(int id, VehicleState* state, const VehicleModel* model, const VehicleSpecEntry* spec,
                   const VehicleInput& input, TerrainSampleFn terrainFn, void* terrainUser,
                   const RetailSurfaceSource* surfaces);
    // As in StepComputerVehicle; one that is not simulated moves at once.
    void AddComputer(int id, VehicleState* state, const VehicleModel* model, const VehicleSpecEntry* spec,
                     const VehicleTarget& target, bool simulated, float dt, TerrainSampleFn terrainFn, void* terrainUser,
                     const RetailSurfaceSource* surfaces);
    // Loose objects come after all vehicles; `setup` has its `loose` shape.
    void AddLoose(int id, RetailVehicleDynamics* state, const RetailVehicleSetup* setup, TerrainSampleFn terrainFn,
                  void* terrainUser, const RetailSurfaceSource* surfaces);
    // The vehicles added so far
    void Vehicles(std::vector<const RetailVehicleDynamics*>* out) const;
    void Run(float dt); // Empties the batch

private:
    struct Entry
    {
        int id;
        VehicleState* state;
        const VehicleModel* model;
        RetailVehicleSetup setup;
        RetailVehicleInput input;
        RetailWheelSurface wheelSurfaces[kRetailMaxWheels];
        float waterDepth[kRetailMaxWheels] = {};
        TerrainSampleFn terrainFn;
        void* terrainUser;
        const RetailSurfaceSource* surfaces;
        bool driven;        // By the player
        bool resetToTrack;
    };
    struct LooseEntry
    {
        int id;
        RetailVehicleDynamics* state;
        const RetailVehicleSetup* setup;
        TerrainSampleFn terrainFn;
        void* terrainUser;
        const RetailSurfaceSource* surfaces;
    };
    std::vector<Entry> m_entries;
    std::vector<LooseEntry> m_loose;
};

// The point of `state` that StepComputerVehicle brings to VehicleTarget::position.
Vec3f ComputerVehiclePosition(const VehicleState& state);

} // namespace fuelgx
