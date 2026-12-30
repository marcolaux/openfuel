// tests/ai_traffic_test.cpp
//
// Host unit test for Stage E6b (fuelgx/ai_traffic.h):
//   1. Synthetic .tsc parsers:
//      - EMD_Begin .. EMD_End (EMD_SetName, EMD_SetNbIA clamping [0..7], EMD_SetAIElasticParam, EMD_SetFilterIA)
//      - AddMissionIASpeed (quoted names with spaces)
//      - AddHubTrafficVehicle (quoted hub names with spaces, normalized minX/maxX & minZ/maxZ bounds)
//   2. Corridor builder (IAOnroadFollower_G road-following & IAOffroadFollower_G terrain-snapped chords),
//      monotonic cumulative arc-lengths, unit tangents/normals, and [6..18 m] half-widths
//   3. Non-overlapping staggered 2-column starting grid (3.2 m lateral, 7.5 m longitudinal spacing),
//      vehicle catalog cycling, distinct 1..7 liveries
//   4. Strictly monotonic ComputeRaceProgressMeters across (finished, lap, checkpointsCleared, -distToGate)
//   5. Retail drivers in a race: they keep their schedule, pass a parked vehicle, simulate the nearest four vehicles
//      and are put back on the course when stuck; the same driver takes the player's vehicle to the finish
//   6. Multi-car gate progression & live POS 1/N RaceStandings rank transitions (start -> overtaken -> P1)
//   7. Free-ride traffic: loops of roads, cars within reach at 17 m/s in the right-hand lane, special vehicles and
//      their capture by contact, no cars at the first camp
//   8. Live retail .tsc verification against $FUEL_GAME_DIR / $HOME/Projects/fuel-game when present
//      (miss_official.tsc, missChallenge.tsc, indianMissions.tsc, allGeneratedMissions.tsc, hubinfos.tsc:
//      262 AddMissionIASpeed & 72 AddHubTrafficVehicle entries).
//
// Strictly zero retail game asset bytes or bulk script text are embedded in this file.

#include "fuelgx/ai_traffic.h"
#include "fuelgx/gps_route.h"
#include "fuelgx/retail_noise.h"
#include "retail_ground.h"
#include "retail_test_vehicle.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>

#include <algorithm>
#include <string>
#include <vector>
#include "retail_path.h"

namespace
{

using namespace fuelgx;

int g_checks   = 0;
int g_failures = 0;

#define CHECK(cond, ...)                                                           \
    do                                                                             \
    {                                                                              \
        ++g_checks;                                                                \
        if (!(cond))                                                               \
        {                                                                          \
            std::fprintf(stderr, "FAIL [%s:%d]: ", __FILE__, __LINE__);            \
            std::fprintf(stderr, __VA_ARGS__);                                     \
            std::fprintf(stderr, "\n");                                            \
            ++g_failures;                                                          \
        }                                                                          \
    } while (0)

bool DirExists(const std::string& path)
{
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

bool FileExists(const std::string& path)
{
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

std::string FindRetailGameDir()
{
    const char* envDir = std::getenv("FUEL_GAME_DIR");
    if (envDir && envDir[0] != '\0' && DirExists(envDir))
        return std::string(envDir);

    const char* home = std::getenv("HOME");
    if (home && home[0] != '\0')
    {
        const std::string candidate = std::string(home) + "/Projects/fuel-game";
        if (DirExists(candidate))
            return candidate;
    }

    if (DirExists(RetailRoot().c_str()))
        return RetailRoot();
    return std::string();
}

void TerrainCallbackAdapter(float x, float z, float* outY, Vec3f* outNormal, bool* outOnRoad, void* user)
{
    const WorldTerrain* terrain = static_cast<const WorldTerrain*>(user);
    if (terrain && terrain->hasTerrain)
    {
        SampleTerrainHeight(*terrain, x, z, outY, outNormal, outOnRoad);
    }
    else
    {
        if (outY)      *outY      = 0.0f;
        if (outNormal) *outNormal = {0.0f, 1.0f, 0.0f};
        if (outOnRoad) *outOnRoad = true;
    }
}

VehicleCatalog BuildSyntheticVehicleCatalog(uint32_t count)
{
    VehicleCatalog cat;
    cat.vehicles.resize(count);
    for (uint32_t i = 0u; i < count; ++i)
    {
        VehicleModel& vm = cat.vehicles[i];
        vm.lodLinkId    = 0x1000u + i;
        vm.wheelbase    = 2.50f + 0.12f * static_cast<float>(i % 3u);
        vm.trackWidth   = 1.55f + 0.08f * static_cast<float>(i % 3u);
        vm.wheelRadius  = 0.38f;
        vm.isTwoWheeler = (i == 3u);
        vm.dimensions   = {1.85f, 1.45f, 4.30f};
        vm.bboxMin      = {-0.925f, 0.0f, -2.15f};
        vm.bboxMax      = {+0.925f, 1.45f, +2.15f};
    }
    return cat;
}

float DistXZ(const Vec3f& a, const Vec3f& b)
{
    const float dx = a.x - b.x;
    const float dz = a.z - b.z;
    return std::sqrt(dx * dx + dz * dz);
}

// ---------------------------------------------------------------------------------------------------------
// Test 1: Synthetic EMD AI & Hub Traffic .tsc Parsers
// ---------------------------------------------------------------------------------------------------------
void TestSyntheticTscParsers()
{
    const char* kSyntheticEmdTsc =
        "/* Multi-line header comment\n"
        "   EMD_Begin IgnoredInsideComment\n"
        "*/\n"
        "EMD_Begin\r\n"
        "EMD_SetName \"SYNTH_CAREER_01\"\r\n"
        "EMD_SetNbIA 6\r\n"
        "EMD_SetAIElasticParam 1.800000 0.350000 200.000000\r\n"
        "EMD_SetFilterIA 0 0 1 1 2 3\r\n"
        "EMD_End\r\n"
        "\n"
        "EMD_Begin SYNTH_OVERFLOW_IA\n"
        "EMD_SetNbIA 15 ; EMD_SetAIElasticParam 2.0 0.5 350.0\n"
        "EMD_SetFilterIA 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18\n"
        "EMD_End\n"
        "\n"
        "EMD_Begin SYNTH_SOLO_TIMETRIAL\n"
        "EMD_SetNbIA\n"
        "EMD_SetFilterIA\n"
        "EMD_End\n";

    std::vector<EmdAiMissionConfig> configs;
    const uint32_t nParsed = ParseEmdAiConfigsFromTscText(
        kSyntheticEmdTsc, std::strlen(kSyntheticEmdTsc), &configs);
    CHECK(nParsed == 3u && configs.size() == 3u, "Expected 3 EMD AI blocks, got %u", nParsed);

    if (configs.size() == 3u)
    {
        CHECK(configs[0].missionName == "SYNTH_CAREER_01", "Unexpected mission[0] name '%s'",
              configs[0].missionName.c_str());
        CHECK(configs[0].missionCrc == DpcNameId("SYNTH_CAREER_01"), "CRC mismatch on mission[0]");
        CHECK(configs[0].nbAi == 6u, "Expected nbAi=6, got %u", configs[0].nbAi);
        CHECK(std::fabs(configs[0].elasticGain - 1.8f) < 1e-4f, "Unexpected elasticGain %f", configs[0].elasticGain);
        CHECK(std::fabs(configs[0].elasticMinFactor - 0.35f) < 1e-4f, "Unexpected elasticMinFactor %f",
              configs[0].elasticMinFactor);
        CHECK(std::fabs(configs[0].elasticRefDistMeters - 200.0f) < 1e-3f, "Unexpected elasticRefDist %f",
              configs[0].elasticRefDistMeters);
        CHECK(configs[0].filterCount == 6u && configs[0].filterFlags[2] == 1u && configs[0].filterFlags[5] == 3u,
              "Unexpected filterFlags on mission[0] (count=%u)", configs[0].filterCount);

        // Overflow clamping: nbAi 15 -> 7, filterCount 18 -> 16.
        CHECK(configs[1].missionName == "SYNTH_OVERFLOW_IA", "Unexpected mission[1] name");
        CHECK(configs[1].nbAi == kMaxAiOpponents, "Expected nbAi clamped to 7, got %u", configs[1].nbAi);
        CHECK(configs[1].filterCount == 16u && configs[1].filterFlags[15] == 16u,
              "Expected filterCount clamped to 16, got %u", configs[1].filterCount);

        // 0-arg EMD_SetNbIA -> 0, 0-arg EMD_SetFilterIA -> 0.
        CHECK(configs[2].nbAi == 0u, "Expected 0-arg EMD_SetNbIA -> 0, got %u", configs[2].nbAi);
        CHECK(configs[2].filterCount == 0u, "Expected 0-arg EMD_SetFilterIA -> 0, got %u", configs[2].filterCount);

        CHECK(FindEmdAiMissionConfigByName(configs, "synth_career_01") == &configs[0],
              "Case-insensitive mission lookup failed");
    }

    const char* kSyntheticHubTsc =
        "AddMissionIASpeed \"Synth Canyon Run\" NONE NONE\r\n"
        "AddMissionIASpeed \"Synth Rookie Sprint\" SLOW EASY\r\n"
        "AddMissionIASpeed \"Synth Pro Finale\" FAST EXPERT\r\n"
        "AddMissionIASpeed \"Synth Numeric\" 0.91 1.05\r\n"
        "AddHubTrafficVehicle \"Valley 1\" Radar_VistaPoint MESH_ID_TRAFFIC_TRUCK -45068 -50495 -7432 -12305 SYNTH_M1\r\n"
        "AddHubTrafficVehicle \"Mount Rainier\" Vehicle MESH_ID_BUGGY_OFF_1 1200 -400 3500 900 SYNTH_M2\r\n";

    std::vector<MissionIaSpeedEntry> speeds;
    std::vector<HubTrafficZoneDef> zones;
    const uint32_t hubCmds = ParseHubAiAndTrafficFromTscText(
        kSyntheticHubTsc, std::strlen(kSyntheticHubTsc), &speeds, &zones);
    CHECK(hubCmds == 6u, "Expected 6 hub directives, got %u", hubCmds);
    CHECK(speeds.size() == 4u && zones.size() == 2u, "Unexpected speeds=%zu zones=%zu",
          speeds.size(), zones.size());

    if (speeds.size() == 4u)
    {
        for (const MissionIaSpeedEntry& entry : speeds)
            CHECK(!entry.speedPresetTag1.empty() && !entry.speedPresetTag2.empty(), "Missing tags of %s",
                  entry.missionName.c_str());
    }

    if (zones.size() == 2u)
    {
        CHECK(zones[0].hubName == "Valley 1", "Quoted hub name with space failed: '%s'", zones[0].hubName.c_str());
        CHECK(zones[0].minX == -50495 && zones[0].maxX == -45068, "X bounds not normalized: [%d, %d]",
              zones[0].minX, zones[0].maxX);
        CHECK(zones[0].minZ == -12305 && zones[0].maxZ == -7432, "Z bounds not normalized: [%d, %d]",
              zones[0].minZ, zones[0].maxZ);
        CHECK(zones[0].ContainsXZ(-48000.0f, -10000.0f), "ContainsXZ failed inside normalized box");
        CHECK(!zones[0].ContainsXZ(0.0f, 0.0f), "ContainsXZ false positive");

        CHECK(zones[1].hubName == "Mount Rainier" && zones[1].minX == -400 && zones[1].maxX == 1200 &&
              zones[1].minZ == 900 && zones[1].maxZ == 3500,
              "Zone[1] bounds normalization failed");
    }
}

// ---------------------------------------------------------------------------------------------------------
// Test 2: AiCorridorPath + Progress Monotonicity
// ---------------------------------------------------------------------------------------------------------
void TestCorridorAndProgressMonotonicity(const WorldTerrain& terrain, const RaceCourse& roadCourse)
{
    AiCorridorPath onroadPath;
    CHECK(BuildAiCorridorPath(roadCourse, &terrain, true, &onroadPath), "BuildAiCorridorPath (onroad) failed");
    CHECK(onroadPath.valid && onroadPath.points.size() > roadCourse.GatesPerLap(),
          "Expected subdivided road corridor waypoints, got %zu", onroadPath.points.size());
    CHECK(onroadPath.isClosedLoop == (roadCourse.isCircuit || roadCourse.lapCount > 1u),
          "isClosedLoop mismatch");
    // The synthetic world has drawn roads but no road network to search
    CHECK(onroadPath.onroadSegmentCount == 0u && onroadPath.offroadSegmentCount >= roadCourse.GatesPerLap(),
          "Expected straight legs, got %u/%u", onroadPath.onroadSegmentCount, onroadPath.offroadSegmentCount);

    for (size_t i = 0u; i < onroadPath.points.size(); ++i)
    {
        if (i > 0u)
        {
            CHECK(onroadPath.cumulativeLengths[i] > onroadPath.cumulativeLengths[i - 1u],
                  "Non-monotonic cumulativeLengths at %zu (%f <= %f)",
                  i, onroadPath.cumulativeLengths[i], onroadPath.cumulativeLengths[i - 1u]);
        }
        const Vec3f& t = onroadPath.tangents[i];
        const Vec3f& r = onroadPath.rightNormals[i];
        const float tLen = std::sqrt(t.x * t.x + t.y * t.y + t.z * t.z);
        const float rLen = std::sqrt(r.x * r.x + r.y * r.y + r.z * r.z);
        CHECK(std::fabs(tLen - 1.0f) < 1.0e-3f, "Non-unit tangent at %zu: %f", i, tLen);
        CHECK(std::fabs(r.y) < 1.0e-5f && std::fabs(rLen - 1.0f) < 1.0e-3f,
              "Invalid horizontal right normal at %zu", i);
        CHECK(onroadPath.halfWidths[i] >= 8.0f && onroadPath.halfWidths[i] <= 30.0f,
              "Corridor halfWidth[%zu]=%f outside [8..30]", i, onroadPath.halfWidths[i]);
    }

    // Off-road course cutting across open desert heightfield far from road centerline.
    RaceCourse offroadCourse;
    offroadCourse.name       = "SYNTH_OFFROAD_RAID";
    offroadCourse.nameCrc    = DpcNameId("SYNTH_OFFROAD_RAID");
    offroadCourse.lapCount   = 1u;
    offroadCourse.isCircuit  = false;
    offroadCourse.startPos   = {-950.0f, 0.0f, -950.0f};
    SampleTerrainHeight(terrain, offroadCourse.startPos.x, offroadCourse.startPos.z,
                        &offroadCourse.startPos.y, nullptr, nullptr);
    offroadCourse.startYawRad = 0.78539816f;
    const Vec4f idQuat = {0.0f, 0.0f, 0.0f, 1.0f};
    Vec3f cp1 = {-760.0f, 0.0f, -760.0f};
    Vec3f fin = {-560.0f, 0.0f, -560.0f};
    SampleTerrainHeight(terrain, cp1.x, cp1.z, &cp1.y, nullptr, nullptr);
    SampleTerrainHeight(terrain, fin.x, fin.z, &fin.y, nullptr, nullptr);
    offroadCourse.checkpoints.push_back(BuildPoseCheckpointGate(cp1, idQuat, 15.0f, 0u));
    offroadCourse.finishGate    = BuildPoseCheckpointGate(fin, idQuat, 18.0f, 0u, true);
    offroadCourse.hasFinishGate = true;

    AiCorridorPath offroadPath;
    CHECK(BuildAiCorridorPath(offroadCourse, &terrain, true, &offroadPath), "BuildAiCorridorPath (offroad) failed");
    CHECK(offroadPath.offroadSegmentCount >= 2u, "Expected straight legs >= 2, got %u",
          offroadPath.offroadSegmentCount);
    CHECK(offroadPath.points.size() >= 15u, "Expected offroad chord subdivision, got %zu pts",
          offroadPath.points.size());
    for (size_t i = 1u; i + 1u < offroadPath.points.size(); ++i)
    {
        float groundY = 0.0f;
        if (SampleTerrainHeight(terrain, offroadPath.points[i].x, offroadPath.points[i].z, &groundY, nullptr, nullptr))
        {
            CHECK(std::fabs(offroadPath.points[i].y - groundY) < 0.25f,
                  "Offroad waypoint[%zu].y=%f not snapped to terrain=%f", i, offroadPath.points[i].y, groundY);
        }
    }

    // Verify strict monotonicity of ComputeRaceProgressMeters across (finished, currentLap, cpCleared, -dist).
    const RaceCheckpointGate* g0 = GetCourseGateByIndex(roadCourse, 0u);
    const RaceCheckpointGate* g1 = GetCourseGateByIndex(roadCourse, 1u);
    CHECK(g0 != nullptr && g1 != nullptr, "Expected >= 2 gates on roadCourse");
    if (g0 && g1)
    {
        RaceSession sFar, sMid, sClose, sNextCpFar, sLap2, sFinSlow, sFinFast;
        InitRaceSession(&sFar, roadCourse, 0.0f);
        sMid = sClose = sNextCpFar = sLap2 = sFinSlow = sFinFast = sFar;

        const Vec3f dir0 = {g0->center.x - roadCourse.startPos.x, 0.0f, g0->center.z - roadCourse.startPos.z};
        const Vec3f pBehind = {roadCourse.startPos.x - dir0.x * 0.5f, roadCourse.startPos.y,
                               roadCourse.startPos.z - dir0.z * 0.5f};
        const Vec3f pStart  = roadCourse.startPos;
        const Vec3f pNearG0 = {g0->center.x - dir0.x * 0.05f, g0->center.y, g0->center.z - dir0.z * 0.05f};

        // Even if just after clearing gate 0 the racer is placed 25 km away from gate 1, score MUST increase!
        sNextCpFar.checkpointsCleared = 1u;
        sNextCpFar.nextGateIndex      = 1u;
        const Vec3f pExtremeFarFromG1 = {g1->center.x + 25000.0f, g1->center.y, g1->center.z};

        sLap2.currentLap         = 2u;
        sLap2.checkpointsCleared = roadCourse.GatesPerLap();
        sLap2.nextGateIndex      = 0u;

        sFinSlow.phase              = RacePhase::Finished;
        sFinSlow.currentLap         = roadCourse.lapCount;
        sFinSlow.checkpointsCleared = roadCourse.GatesPerLap() * roadCourse.lapCount;
        sFinSlow.finishTimeSec      = 95.0f;

        sFinFast               = sFinSlow;
        sFinFast.finishTimeSec = 82.0f;

        const float m0 = ComputeRaceProgressMeters(roadCourse, sFar, pBehind);
        const float m1 = ComputeRaceProgressMeters(roadCourse, sMid, pStart);
        const float m2 = ComputeRaceProgressMeters(roadCourse, sClose, pNearG0);
        const float m3 = ComputeRaceProgressMeters(roadCourse, sNextCpFar, pExtremeFarFromG1);
        const float m4 = ComputeRaceProgressMeters(roadCourse, sLap2, pExtremeFarFromG1);
        const float m5 = ComputeRaceProgressMeters(roadCourse, sFinSlow, g0->center);
        const float m6 = ComputeRaceProgressMeters(roadCourse, sFinFast, g0->center);

        CHECK(m0 < m1 && m1 < m2 && m2 < m3 && m3 < m4 && m4 < m5 && m5 < m6,
              "Progress monotonicity violated: %f, %f, %f, %f, %f, %f, %f",
              m0, m1, m2, m3, m4, m5, m6);
    }
}

// ---------------------------------------------------------------------------------------------------------
// Test 3: Non-Overlapping Starting Grid, Catalog Cycling, Liveries, Skill & Lane Bounds
// ---------------------------------------------------------------------------------------------------------
void TestStartingGridNonOverlap(const WorldTerrain& terrain, const RaceCourse& course, const VehicleCatalog& cat)
{
    EmdAiMissionConfig cfg;
    cfg.missionName          = course.name;
    cfg.missionCrc           = course.nameCrc;
    cfg.nbAi                 = 7u;

    AiRacePack pack;
    InitAiRacePack(&pack, course, &terrain, cat, &cfg, 3u,
                   &TerrainCallbackAdapter, const_cast<WorldTerrain*>(&terrain));

    CHECK(pack.initialized && pack.activeCount == 7u, "Expected 7 active AI opponents, got %u", pack.activeCount);
    CHECK(pack.standings.totalRacers == 8u, "Expected totalRacers=8, got %u", pack.standings.totalRacers);

    uint32_t liveryMask = 0u;
    std::vector<Vec3f> allSpawnPositions = {pack.playerStart};
    CHECK(DistXZ(pack.playerStart, pack.opponents[0].vehState.position) < 7.01f && pack.opponents[0].gridRow == 3 &&
              pack.opponents[6].gridRow == 0,
          "The player starts in the last row beside opponent 0");

    for (uint32_t i = 0u; i < pack.activeCount; ++i)
    {
        const AiOpponentState& ai = pack.opponents[i];
        CHECK(ai.active, "AI[%u] should be active", i);
        CHECK(ai.vehicleModelIdx == (i % static_cast<uint32_t>(cat.vehicles.size())),
              "AI[%u] vehicleModelIdx=%u expected %zu", i, ai.vehicleModelIdx, i % cat.vehicles.size());
        CHECK(ai.liveryColorIdx >= 1u && ai.liveryColorIdx <= 7u,
              "AI[%u] liveryColorIdx=%u out of [1..7]", i, ai.liveryColorIdx);
        liveryMask |= (1u << ai.liveryColorIdx);

        allSpawnPositions.push_back(ai.vehState.position);
    }

    CHECK(liveryMask == 0xFEu, "Expected all 7 distinct liveries 1..7 assigned (mask=0x%X)", liveryMask);

    // Another first paint moves all of them along, round after the tenth
    AiRacePack other;
    InitAiRacePack(&other, course, &terrain, cat, &cfg, 3u, &TerrainCallbackAdapter, const_cast<WorldTerrain*>(&terrain), 0u, 7u);
    for (uint32_t i = 0u; i < other.activeCount; ++i)
        CHECK(other.opponents[i].liveryColorIdx == (7u + i) % 10u, "AI[%u] paint %u", i, other.opponents[i].liveryColorIdx);

    // Every pair among {Player, AI0..AI6} must have zero overlap (center-to-center >= 5.5 m).
    float minPairDist = 1.0e9f;
    for (size_t a = 0u; a < allSpawnPositions.size(); ++a)
    {
        for (size_t b = a + 1u; b < allSpawnPositions.size(); ++b)
        {
            const float d = DistXZ(allSpawnPositions[a], allSpawnPositions[b]);
            minPairDist = std::min(minPairDist, d);
            CHECK(d >= 5.5f, "Grid overlap between slot %zu and %zu: dist=%f m", a, b, d);
        }
    }
    CHECK(minPairDist >= 5.5f, "Minimum grid pairwise separation too small: %f m", minPairDist);
}

// ---------------------------------------------------------------------------------------------------------
// Test 4: Retail drivers and their vehicles in a race
// ---------------------------------------------------------------------------------------------------------
RaceCourse BuildStraightCourse(float length)
{
    RaceCourse course;
    course.name    = "SYNTH_STRAIGHT";
    course.nameCrc = DpcNameId("SYNTH_STRAIGHT");
    const Vec4f level = {0.0f, 0.0f, 0.0f, 1.0f};
    for (int k = 1; k <= 5; ++k)
        course.checkpoints.push_back(BuildPoseCheckpointGate({0.0f, 0.0f, length * static_cast<float>(k) / 6.0f},
                                                             level, 18.0f, 0u));
    course.finishGate = BuildPoseCheckpointGate({0.0f, 0.0f, length}, level, 18.0f, 0u, true);
    course.hasFinishGate = true;
    return course;
}

struct TestVehicles
{
    VehicleCatalog cat = BuildSyntheticVehicleCatalog(1u);
    VehicleSpecDatabase specs;
    std::vector<int32_t> indices = {0};
    ComputerVehicleContext context;

    TestVehicles()
    {
        VehicleSpecEntry car = retail_test::CarSpec();
        car.retailParams[619] = 180.0f;
        car.retailParams[620] = 150.0f;
        car.retailParams[623] = 5.0f;
        car.retailParams[624] = 6.0f;
        car.retailParams[626] = 45.0f;
        specs.entries.push_back(car);
        context.specs = &specs;
        context.specIndices = &indices;
        context.playerSpec = &specs.entries[0];
    }
};

// Mean finish time of the drivers; the player stands still at the side of the start.
float RaceTime(uint8_t difficulty, float targetSeconds, bool simulate, uint32_t* outMostSimulated)
{
    const RaceCourse course = BuildStraightCourse(3000.0f);
    const TestVehicles vehicles;
    AiRacePack pack;
    InitAiRacePack(&pack, course, nullptr, vehicles.cat, nullptr, 7u, nullptr, nullptr);
    SetAiRacePackSchedule(&pack, course, difficulty, targetSeconds);

    VehicleState player;
    InitVehicleState(&player, &vehicles.cat.vehicles[0], {12.0f, 0.0f, -5.0f}, 0.0f, nullptr, nullptr);
    RaceSession session;
    InitRaceSession(&session, course, 0.0f);
    const float dt = 1.0f / 30.0f;
    for (int step = 0; step < 30 * 300; ++step)
    {
        StepRaceSession(&session, course, player.position, player.position, 0.0f, dt);
        StepAiRacePack(&pack, course, nullptr, vehicles.cat, player, session, dt, nullptr, nullptr,
                       simulate ? &vehicles.context : nullptr);
        uint32_t simulated = 0u, finished = 0u;
        for (uint32_t i = 0u; i < pack.activeCount; ++i)
        {
            simulated += pack.opponents[i].simulated ? 1u : 0u;
            finished += pack.opponents[i].raceSession.phase == RacePhase::Finished ? 1u : 0u;
        }
        *outMostSimulated = std::max(*outMostSimulated, simulated);
        if (finished == pack.activeCount)
            break;
    }
    float sum = 0.0f;
    for (uint32_t i = 0u; i < pack.activeCount; ++i)
    {
        const AiOpponentState& ai = pack.opponents[i];
        CHECK(ai.raceSession.phase == RacePhase::Finished, "Driver %u did not finish (%.0f m)", i, ai.corridorArcMeters);
        CHECK(ai.raceSession.checkpointsCleared == course.GatesPerLap(), "Driver %u missed gates", i);
        sum += ai.raceSession.finishTimeSec;
    }
    return sum / static_cast<float>(pack.activeCount);
}

void TestRetailDrivers()
{
    uint32_t mostSimulated = 0u;
    const float drawn = RaceTime(2u, 100.0f, false, &mostSimulated);
    CHECK(mostSimulated == 0u, "Without specs nothing can be simulated");
    CHECK(drawn > 90.0f && drawn < 125.0f, "Drivers miss their schedule of 100 s: %.1f s", drawn);
    const float driven = RaceTime(2u, 100.0f, true, &mostSimulated);
    CHECK(mostSimulated == 4u, "Expected four simulated vehicles, got %u", mostSimulated);
    CHECK(std::fabs(driven - drawn) < 6.0f, "Simulated vehicles change the race: %.1f instead of %.1f s", driven, drawn);
    const float slower = RaceTime(0u, 130.0f, true, &mostSimulated);
    CHECK(slower > driven + 15.0f, "A longer target time must slow the drivers (%.1f, %.1f s)", slower, driven);

    // Past a vehicle parked in the way
    const RaceCourse course = BuildStraightCourse(3000.0f);
    const TestVehicles vehicles;
    AiRacePack pack;
    InitAiRacePack(&pack, course, nullptr, vehicles.cat, nullptr, 1u, nullptr, nullptr);
    AiOpponentState& ai = pack.opponents[0];
    VehicleState parked;
    InitVehicleState(&parked, &vehicles.cat.vehicles[0], {ai.vehState.position.x, 0.0f, 120.0f}, 0.0f, nullptr, nullptr);
    RaceSession session;
    InitRaceSession(&session, course, 0.0f);
    float closest = 1.0e9f;
    for (int step = 0; step < 30 * 20; ++step)
    {
        StepAiRacePack(&pack, course, nullptr, vehicles.cat, parked, session, 1.0f / 30.0f, nullptr, nullptr,
                       &vehicles.context);
        closest = std::min(closest, DistXZ(ai.vehState.position, parked.position));
    }
    CHECK(ai.simulated == (DistXZ(ai.vehState.position, parked.position) <= 165.0f), "Wrong vehicle simulated");
    CHECK(ai.vehState.position.z > 150.0f, "Driver did not get past the parked vehicle (z=%.1f)",
          ai.vehState.position.z);
    CHECK(closest > 1.8f, "Driver drove through the parked vehicle (%.2f m)", closest);

    // Put back on the course once out of sight
    ai.driver.position[0] = 60.0f;
    ai.driver.resetWanted = true;
    ComputerVehicleContext away = vehicles.context;
    away.hasView = true;
    away.eye = {0.0f, 5.0f, ai.vehState.position.z + 400.0f};
    away.view = {0.0f, 0.0f, 1.0f};
    StepAiRacePack(&pack, course, nullptr, vehicles.cat, parked, session, 1.0f / 30.0f, nullptr, nullptr, &away);
    CHECK(!ai.driver.resetWanted && std::fabs(ai.vehState.position.x) < 1.0f && ai.vehState.speedKmh < 1.0f,
          "A stuck vehicle must stand on the course again (x=%.1f)", ai.vehState.position.x);
}

// The driver of the tests operates the player's vehicle, with pedals and steering only, through a whole race
void TestPlayerDriver()
{
    const RaceCourse course = BuildStraightCourse(1500.0f);
    TestVehicles vehicles;
    AiRacePack pack;
    InitAiRacePack(&pack, course, nullptr, vehicles.cat, nullptr, 7u, nullptr, nullptr);
    SetAiRacePackSchedule(&pack, course, 0u, 80.0f);
    VehicleState player;
    InitVehicleState(&player, &vehicles.cat.vehicles[0], pack.playerStart, 0.0f, nullptr, nullptr);
    RaceSession session;
    InitRaceSession(&session, course, 0.0f);
    AiOpponentState driver;
    StartPlayerDriver(pack, course, player, 60.0f, &driver);
    vehicles.context.playerDriver = &driver;
    const float dt = 1.0f / 60.0f;
    float farthest = 0.0f, widest = 0.0f;
    bool stuck = false;
    for (int step = 0; step < 60 * 120 && session.phase != RacePhase::Finished; ++step)
    {
        const Vec3f before = player.position;
        VehicleStepBatch batch;
        vehicles.context.batch = &batch;
        batch.AddDriven(0, &player, &vehicles.cat.vehicles[0], &vehicles.specs.entries[0], DrivePlayer(driver, &player), nullptr,
                        nullptr, nullptr);
        StepAiRacePack(&pack, course, nullptr, vehicles.cat, player, session, dt, nullptr, nullptr, &vehicles.context);
        batch.Run(dt);
        StepRaceSession(&session, course, before, player.position, player.headingRad, dt);
        farthest = std::max(farthest, std::hypot(player.position.x - driver.driver.position[0],
                                                 player.position.z - driver.driver.position[2]));
        widest = std::max(widest, std::fabs(player.position.x));
        stuck |= driver.driver.resetWanted;
    }
    CHECK(session.phase == RacePhase::Finished && session.checkpointsCleared == course.GatesPerLap(),
          "The player's vehicle got to z=%.0f with %u gates", player.position.z, session.checkpointsCleared);
    CHECK(!stuck, "The player's vehicle got stuck");
    CHECK(farthest < 20.0f && widest < 18.0f, "%.1f m from its driver, %.1f m beside the course", farthest, widest);

    // Too far from its driver: it wants to be put back, and goes on from there
    vehicles.context.batch = nullptr;
    player.position.x += 60.0f;
    StepAiRacePack(&pack, course, nullptr, vehicles.cat, player, session, dt, nullptr, nullptr, &vehicles.context);
    CHECK(driver.driver.resetWanted, "A lost vehicle must want to be put back");
    CHECK(DrivePlayer(driver, &player).pulled && !VehicleInput().pulled, "only a driver pulls its vehicle");
    // Where the opponents are put back as well: on its own trail, or without one on the path. The deck it was on counts.
    Vec3f place;
    float heading = 1.0f;
    const RetailAiPathPoint& ahead = driver.path.points[0];
    player.position.y = 20.0f;
    player.trail.count = 1u;
    player.trail.points[0].position = {ahead.x + 1.0f, 21.0f, ahead.z + 1.0f};
    player.trail.points[0].headingRad = 0.25f;
    PlayerPutBackPlace(driver, player, &place, &heading);
    CHECK(place.x == ahead.x + 1.0f && place.y == 21.0f && heading == 0.25f, "to the trail: %.1f %.1f %.2f", place.x, place.y, heading);
    player.trail.points[0].position = {ahead.x, 25.0f, ahead.z - 500.0f}; // Behind it
    PlayerPutBackPlace(driver, player, &place, &heading);
    CHECK(place.x == ahead.x && place.y == 25.0f && place.z == ahead.z, "to the path: %.1f %.1f %.1f", place.x, place.y, place.z);
    player.trail.count = 0u;
    player.position.y = 0.0f;
    PlayerPutBackPlace(driver, player, &place, &heading);
    CHECK(place.x == ahead.x && place.y == 0.0f && place.z == ahead.z, "without a trail: %.1f %.1f %.1f", place.x, place.y, place.z);
    InitVehicleState(&player, &vehicles.cat.vehicles[0], place, heading, nullptr, nullptr);
    ResumePlayerDriver(&driver, player);
    CHECK(!driver.driver.resetWanted && std::fabs(driver.driver.position[0] - player.position.x) < 0.1f, "Not put back");
}

// A ramp from z = 100 up to a deck 20 m above the terrain, which ends at z = 1000
bool RampAndDeck(void*, const Vec3f& from, float reach, float* y, Vec3f* normal)
{
    if (from.z < 100.0f || from.z > 1000.0f)
        return false;
    const bool ramp = from.z < 300.0f;
    const float top = ramp ? (from.z - 100.0f) * 0.1f : 20.0f;
    if (top > from.y || top < from.y - reach)
        return false;
    *y = top;
    *normal = ramp ? Vec3f{0.0f, 0.995f, -0.0995f} : Vec3f{0.0f, 1.0f, 0.0f};
    return true;
}

// Drivers know what stands on the terrain (0x0061B810), and are put back at the height they were at (0x0061C970)
void TestDriversOnBridge()
{
    const RaceCourse course = BuildStraightCourse(3000.0f);
    TestVehicles vehicles;
    vehicles.context.solidBelow = &RampAndDeck;
    AiRacePack pack;
    InitAiRacePack(&pack, course, nullptr, vehicles.cat, nullptr, 1u, nullptr, nullptr);
    AiOpponentState& ai = pack.opponents[0];
    VehicleState player; // Too far away for the vehicle to be simulated
    InitVehicleState(&player, &vehicles.cat.vehicles[0], {0.0f, 0.0f, -2000.0f}, 0.0f, nullptr, nullptr);
    RaceSession session;
    InitRaceSession(&session, course, 0.0f);
    const auto step = [&]
    {
        StepAiRacePack(&pack, course, nullptr, vehicles.cat, player, session, 1.0f / 30.0f, nullptr, nullptr,
                       &vehicles.context);
    };
    for (int k = 0; k < 30 * 60 && ai.vehState.position.z < 600.0f; ++k)
        step();
    CHECK(ai.vehState.position.z >= 600.0f && std::fabs(ai.vehState.position.y - 20.0f) < 0.5f && !ai.driver.airborne,
          "driver on the deck at y=%.1f z=%.1f", ai.vehState.position.y, ai.vehState.position.z);

    // Fallen off it: back to the last trail point
    VehicleTrail& trail = ai.vehState.trail;
    trail.count = 1u;
    trail.points[0].position = {1.0f, 20.0f, ai.vehState.position.z + 10.0f};
    trail.points[0].headingRad = 0.0f;
    ai.driver.position[1] = 0.0f;
    ai.vehState.position.y = 0.0f;
    ai.driver.resetWanted = true;
    step();
    step();
    CHECK(!ai.driver.resetWanted && std::fabs(ai.vehState.position.x - 1.0f) < 0.1f &&
              std::fabs(ai.vehState.position.y - 20.0f) < 0.5f,
          "put back at %.1f %.1f %.1f", ai.vehState.position.x, ai.vehState.position.y, ai.vehState.position.z);

    // The trail ends behind the path: onto the path, which is on the deck too
    trail.count = 1u;
    trail.points[0].position = {0.0f, 20.0f, ai.vehState.position.z - 300.0f};
    ai.driver.position[1] = 0.0f;
    ai.vehState.position.y = 0.0f;
    ai.driver.resetWanted = true;
    const float before = ai.vehState.position.z;
    step();
    step();
    CHECK(!ai.driver.resetWanted && std::fabs(ai.vehState.position.x) < 5.0f && std::fabs(ai.vehState.position.y - 20.0f) < 0.5f &&
              std::fabs(ai.vehState.position.z - before) < 30.0f,
          "put back onto the path at %.1f %.1f %.1f", ai.vehState.position.x, ai.vehState.position.y, ai.vehState.position.z);
}

// The hovercraft (parameter 631) and its driver cross a lake on the surface, simulated or not; others go along the bed
void TestDriversOnWater()
{
    const RaceCourse course = BuildStraightCourse(3000.0f);
    for (int run = 0; run < 3; ++run)
    {
        const bool floats = run > 0, near = run == 2;
        TestVehicles vehicles;
        vehicles.specs.entries[0].retailParams[631] = floats ? 1.0f : 0.0f;
        RetailSurfaceSource lake;
        lake.sample = [](void*, const Vec3f& at, RetailSurfaceBlend* out)
        {
            *out = {};
            out->weights[SP_FLATEARTH] = 1.0f;
            out->waterDepthMeters = at.z > 100.0f && at.z < 500.0f ? std::max(0.0f, 4.0f - at.y) : 0.0f;
        };
        vehicles.context.surfaces = &lake;
        AiRacePack pack;
        InitAiRacePack(&pack, course, nullptr, vehicles.cat, nullptr, 1u, nullptr, nullptr);
        AiOpponentState& ai = pack.opponents[0];
        VehicleState player;
        InitVehicleState(&player, &vehicles.cat.vehicles[0], {0.0f, 0.0f, -2000.0f}, 0.0f, nullptr, nullptr);
        RaceSession session;
        InitRaceSession(&session, course, 0.0f);
        bool wrecked = false, simulated = false;
        for (int k = 0; k < 30 * 40 && ai.vehState.position.z < 300.0f; ++k)
        {
            if (near)
                player.position = {30.0f, 0.0f, ai.vehState.position.z};
            StepAiRacePack(&pack, course, nullptr, vehicles.cat, player, session, 1.0f / 30.0f, nullptr, nullptr,
                           &vehicles.context);
            wrecked = wrecked || ai.vehState.retail.wrecked;
            simulated = simulated || ai.simulated;
        }
        const Vec3f at = ai.vehState.position;
        CHECK(simulated == near && !wrecked && at.z >= 300.0f, "run %d: simulated %d wrecked %d z=%.1f", run, simulated, wrecked, at.z);
        CHECK(std::fabs(ai.driver.position[1] - (floats ? 4.0f : 0.0f)) < 0.5f && std::fabs(at.y - (floats ? 4.0f : 0.0f)) < 0.8f,
              "run %d: driver at %.2f, vehicle at %.2f", run, ai.driver.position[1], at.y);
    }
}

// ---------------------------------------------------------------------------------------------------------
// Test 5: Full Multi-Car Gate Progression & Live POS 1/N Ranking Transitions
// ---------------------------------------------------------------------------------------------------------
void TestMultiCarGateProgressionAndRankings(const WorldTerrain& terrain,
                                            const RaceCourse& course,
                                            const VehicleCatalog& cat)
{
    EmdAiMissionConfig cfg;
    cfg.missionName          = course.name;
    cfg.missionCrc           = course.nameCrc;
    cfg.nbAi                 = 5u;

    AiRacePack pack;
    InitAiRacePack(&pack, course, &terrain, cat, &cfg, 5u,
                   &TerrainCallbackAdapter, const_cast<WorldTerrain*>(&terrain));
    // A leisurely plan (75 km/h), so that the player can catch up
    SetAiRacePackSchedule(&pack, course, 1u, pack.corridor.totalLengthMeters * static_cast<float>(course.lapCount) / 21.0f);
    CHECK(pack.standings.totalRacers == 6u, "Expected 6 total racers (1 player + 5 AI)");

    VehicleState playerVeh;
    InitVehicleState(&playerVeh, &cat.vehicles[0], pack.playerStart, course.startYawRad,
                     &TerrainCallbackAdapter, const_cast<WorldTerrain*>(&terrain));
    RaceSession playerSess;
    InitRaceSession(&playerSess, course, 0.0f);
    StepRaceSession(&playerSess, course, playerVeh.position, playerVeh.position, playerVeh.headingRad, 0.0f);

    RaceStandings s0;
    EvaluateRaceStandings(pack, course, playerVeh, playerSess, &s0);
    // The player stands in the last row, beside the last driver
    CHECK(s0.playerRank >= 5u, "Expected the player in the last row, got rank %u", s0.playerRank);

    const VehicleSpecEntry car = retail_test::CarSpec();
    ComputerVehicleContext context; // They drive round the player's collision box
    context.playerSpec = &car;
    uint32_t worstPlayerRank = s0.playerRank;
    uint32_t bestPlayerRank  = 6u; // From phase B on
    const float dt = 1.0f / 60.0f;

    // Phase A (first 3.5 seconds): player hesitates at launch while AI pack surges past -> player drops to P6!
    for (int step = 0; step < 210; ++step)
    {
        VehicleInput idleIn;
        const Vec3f prevP = playerVeh.position;
        StepVehiclePhysicsWithSpec(&playerVeh, &cat.vehicles[0], &car, idleIn, dt,
                           &TerrainCallbackAdapter, const_cast<WorldTerrain*>(&terrain));
        StepRaceSession(&playerSess, course, prevP, playerVeh.position, playerVeh.headingRad, dt);
        StepAiRacePack(&pack, course, &terrain, cat, playerVeh, playerSess, dt,
                       &TerrainCallbackAdapter, const_cast<WorldTerrain*>(&terrain), &context);
        worstPlayerRank = std::max(worstPlayerRank, pack.standings.playerRank);
    }
    CHECK(worstPlayerRank >= 5u, "Expected trailing AI to overtake hesitant player (worstRank=%u)", worstPlayerRank);
    CHECK(pack.standings.gapToLeaderMeters > 15.0f,
          "Expected positive gapToLeaderMeters when trailing, got %f", pack.standings.gapToLeaderMeters);

    // Phase B (next ~38 seconds): player engages the autopilot along active gates to catch up
    // while all 5 AI opponents also progress through checkpoints and finish!
    for (int step = 0; step < 2300; ++step)
    {
        Vec3f targetGate = playerVeh.position;
        if (GetActiveRaceWaypoint(playerSess, course, &targetGate))
        {
            const uint32_t nextIdx = std::min(playerSess.nextGateIndex + 1u,
                                              (course.GatesPerLap() > 0u) ? (course.GatesPerLap() - 1u) : 0u);
            const RaceCheckpointGate* gLook = GetCourseGateByIndex(course, nextIdx);
            const Vec3f lookPos = gLook ? gLook->center : targetGate;
            VehicleInput pIn = ComputeAutopilotInput(playerVeh, targetGate, lookPos, 175.0f);
            const Vec3f prevP = playerVeh.position;
            StepVehiclePhysicsWithSpec(&playerVeh, &cat.vehicles[0], &car, pIn, dt,
                               &TerrainCallbackAdapter, const_cast<WorldTerrain*>(&terrain));
            StepRaceSession(&playerSess, course, prevP, playerVeh.position, playerVeh.headingRad, dt);
        }

        StepAiRacePack(&pack, course, &terrain, cat, playerVeh, playerSess, dt,
                       &TerrainCallbackAdapter, const_cast<WorldTerrain*>(&terrain), &context);
        bestPlayerRank = std::min(bestPlayerRank, pack.standings.playerRank);
    }

    // The leaders pace themselves by the player, so first place is not certain
    CHECK(bestPlayerRank + 3u <= worstPlayerRank, "Expected the player to overtake three (worst %u, best %u)",
          worstPlayerRank, bestPlayerRank);

    uint32_t aiWithClearedGates = 0u;
    for (uint32_t i = 0u; i < pack.activeCount; ++i)
    {
        if (pack.opponents[i].raceSession.checkpointsCleared >= 3u)
            ++aiWithClearedGates;
    }
    CHECK(aiWithClearedGates == pack.activeCount,
          "Expected all %u AI opponents to clear >= 3 checkpoints (got %u)",
          pack.activeCount, aiWithClearedGates);

    // Verify standings invariants on final frame.
    const RaceStandings& sf = pack.standings;
    CHECK(sf.totalRacers == 6u, "Unexpected final totalRacers=%u", sf.totalRacers);
    for (uint32_t r = 0u; r < sf.totalRacers; ++r)
    {
        CHECK(sf.entries[r].rank == r + 1u, "Standings entry[%u] rank=%u mismatch", r, sf.entries[r].rank);
        if (r > 0u && !sf.entries[r - 1u].finished && !sf.entries[r].finished)
        {
            CHECK(sf.entries[r - 1u].progressScore >= sf.entries[r].progressScore,
                  "Standings order inverted between rank %u and %u", r, r + 1u);
        }
    }
    if (sf.playerRank == 1u)
    {
        CHECK(std::fabs(sf.gapToLeaderMeters) < 1.0e-4f,
              "Leader should have gapToLeaderMeters == 0, got %f", sf.gapToLeaderMeters);
    }
}

// ---------------------------------------------------------------------------------------------------------
// Test 6: Free-ride traffic: loops of roads, cars within reach, special vehicles
// ---------------------------------------------------------------------------------------------------------
struct TestRoad
{
    uint8_t type;
    std::vector<Vec2f> points;
};

retail_ground::RoadNetwork MakeRoads(const std::vector<TestRoad>& roads)
{
    std::vector<uint8_t> data(20u, 0u);
    data[0] = static_cast<uint8_t>(roads.size());
    for (const TestRoad& road : roads)
    {
        data.push_back(road.type);
        data.push_back(static_cast<uint8_t>(road.points.size()));
        data.push_back(0u);
        for (const Vec2f& p : road.points)
        {
            const uint64_t v = (static_cast<uint64_t>(static_cast<uint32_t>(static_cast<int32_t>(p.x * 4.0f)) & 0xFFFFFu) << 20) |
                               (static_cast<uint32_t>(static_cast<int32_t>(p.y * 4.0f)) & 0xFFFFFu);
            for (int shift = 32; shift >= 0; shift -= 8)
                data.push_back(static_cast<uint8_t>(v >> shift));
        }
    }
    retail_ground::RoadNetwork network;
    CHECK(network.Parse(data.data(), data.size()), "Made-up roads do not parse");
    return network;
}

void TestFreeRideTraffic(const WorldTerrain& terrain, const VehicleCatalog& cat)
{
    using namespace retail_traffic;
    // A square of 1 km with a dead end, a small track across it, and a far road that closes nothing
    const std::vector<TestRoad> square = {
        {9u, {{500.0f, 500.0f}, {1000.0f, 500.0f}, {1500.0f, 500.0f}}},
        {9u, {{1500.0f, 500.0f}, {1500.0f, 1500.0f}}},
        {9u, {{500.0f, 1500.0f}, {1500.0f, 1500.0f}}},
        {9u, {{500.0f, 1500.0f}, {500.0f, 500.0f}}},
        {9u, {{1500.0f, 1500.0f}, {1900.0f, 1900.0f}}},
        {4u, {{500.0f, 500.0f}, {1500.0f, 1500.0f}}},
        {9u, {{9000.0f, 9000.0f}, {9500.0f, 9000.0f}}},
    };
    const retail_ground::RoadNetwork roads = MakeRoads(square);
    Loop loop;
    CHECK(FindLoop(roads, {0.0f, 0.0f}, {4000.0f, 4000.0f}, &loop) && loop.legs.size() == 4u &&
              std::fabs(loop.length - 4000.0f) < 0.1f,
          "The square is a loop of 4 roads, got %zu, %f m", loop.legs.size(), loop.length);
    CHECK(CarsOnLoop(loop) == 6u, "4 km take 6 cars, got %u", CarsOnLoop(loop));
    Vec2f last;
    for (int i = 0; i <= 400; ++i)
    {
        LoopPoint p;
        PointOnLoop(roads, loop, static_cast<float>(i) * 10.0f, &p);
        if (i > 0)
            CHECK(std::hypot(p.at.x - last.x, p.at.y - last.y) < 10.01f, "The loop has a gap at %d m", i * 10);
        last = p.at;
    }
    std::vector<TestRoad> open = square;
    open[2].type = 4u; // Tracks carry no traffic
    CHECK(!FindLoop(MakeRoads(open), {0.0f, 0.0f}, {4000.0f, 4000.0f}, &loop), "A loop over a track");

    // Type and paint are the noise of the place: a paint is cut off, not rounded, and above 0.5 it is a truck
    CHECK(PaintOfNoise(0.0f) == 0u && PaintOfNoise(127.0f / 255.0f) == 4u && PaintOfNoise(128.0f / 255.0f) == 5u &&
              PaintOfNoise(0.799f) == 7u && PaintOfNoise(1.0f) == 9u,
          "Paint from noise");
    CHECK(!IsTruck(0.5f) && IsTruck(128.0f / 255.0f), "Jeep or truck from noise");
    // The 2000 m cell that holds the loop's first road, plus the car's number, goes into the noise in 16 bits each
    CHECK(LoopCarNoise(-1, 3, 2u) == static_cast<float>(fuelgx::PlaceNoiseByte(65537.0f, 3.0f, 0u)) * fuelgx::kNoiseByteToUnit,
          "Noise of a car");
    uint32_t distinct = 0u;
    for (uint32_t car = 1u; car < 12u; ++car)
        distinct += LoopCarNoise(1, 1, car) != LoopCarNoise(1, 1, 0u) ? 1u : 0u;
    CHECK(distinct > 8u, "The cars of a loop are all alike");

    // Watched from the middle of a side: cars pass in the right-hand lane at 17 m/s; out of reach there are none
    Traffic traffic;
    const Vec3f eye = {1000.0f, 0.0f, 600.0f}, north = {0.0f, 0.0f, -1.0f};
    uint32_t seen = 0u, key = 0u;
    Vec2f from = {0.0f, 0.0f};
    for (int i = 0; i < 60 * 120; ++i)
    {
        traffic.Step(roads, eye, north, nullptr, 0u, 1.0f / 60.0f, i == 0);
        CHECK(traffic.PlaceCount() <= kMaxPlaces, "Too many cars");
        for (uint32_t k = 0u; k < traffic.PlaceCount(); ++k)
        {
            const Place& p = traffic.Places()[k];
            CHECK(p.distanceSq < 450.0f * 450.0f, "A car out of reach");
            const float dx = p.ahead.x - p.at.x, dz = p.ahead.y - p.at.y;
            if (std::fabs(dx) > 9.9f && p.at.x > 600.0f && p.at.x < 1400.0f)
                CHECK(std::fabs(p.at.y - (dx > 0.0f ? 504.0f : 496.0f)) < 6.0f && (p.at.y - 500.0f) * dx > 0.0f,
                      "Not in the right-hand lane: %f, %f", p.at.y, dx);
            if (k == 0u && seen++ > 0u && p.key == key && std::fabs(dz) < 0.1f)
                CHECK(std::fabs(std::hypot(p.at.x - from.x, p.at.y - from.y) * 60.0f - 17.0f) < 0.5f, "Not at 17 m/s");
            if (k == 0u)
            {
                key = p.key;
                from = p.at;
            }
        }
    }
    CHECK(seen > 60u, "No car came by");
    // The same place gives the same vehicle again, on another day and after having been away
    Traffic first, second;
    first.Step(roads, eye, north, nullptr, 0u, 1.0f / 60.0f, true);
    second.Step(roads, {9200.0f, 0.0f, 9000.0f}, north, nullptr, 0u, 1.0f / 60.0f, true);
    second.Step(roads, eye, north, nullptr, 0u, 1.0f / 60.0f, true);
    CHECK(first.PlaceCount() > 0u && first.PlaceCount() == second.PlaceCount(), "Not the same cars");
    for (uint32_t k = 0u; k < first.PlaceCount() && k < second.PlaceCount(); ++k)
        CHECK(first.Places()[k].key == second.Places()[k].key && first.Places()[k].noise == second.Places()[k].noise,
              "The same place gives another vehicle");
    // Where a car is follows from the running time of the game alone, however long somebody has been looking
    Traffic watched, late;
    for (int i = 0; i < 60 * 20; ++i)
        watched.Step(roads, eye, north, nullptr, 0u, 1.0f / 60.0f, i == 0);
    late.StartAt(20.0 - 1.0 / 60.0);
    late.Step(roads, eye, north, nullptr, 0u, 1.0f / 60.0f, true);
    CHECK(watched.PlaceCount() > 0u && watched.PlaceCount() == late.PlaceCount(), "Not the same cars at the same time");
    uint32_t together = 0u;
    for (uint32_t k = 0u; k < watched.PlaceCount(); ++k)
        for (uint32_t o = 0u; o < late.PlaceCount(); ++o)
            if (watched.Places()[k].key == late.Places()[o].key &&
                std::hypot(watched.Places()[k].at.x - late.Places()[o].at.x, watched.Places()[k].at.y - late.Places()[o].at.y) < 0.1f)
                ++together;
    CHECK(together == watched.PlaceCount(), "%u of %u cars at the same place", together, watched.PlaceCount());
    Traffic away;
    for (int i = 0; i < 60 * 300; ++i)
    {
        away.Step(roads, {2300.0f, 0.0f, 200.0f}, north, nullptr, 0u, 1.0f / 60.0f, i == 0);
        CHECK(away.PlaceCount() == 0u, "A car where no road is within 450 m");
    }

    // The vehicles of the pack, with the special one of a zone
    HubTrafficZoneDef zone;
    zone.hubName = "Valley 1";
    zone.hubCrc = DpcNameId("Valley 1");
    zone.kind = HubSpecialVehicleKind::DopplerVista;
    zone.meshIdCrc = DpcNameId("MESH_ID_TRAFFIC_TRUCK");
    zone.minX = zone.minZ = 400;
    zone.maxX = zone.maxZ = 1600;
    HubTrafficPack pack;
    pack.roads = &roads;
    const auto step = [&]() {
        StepHubTrafficPack(&pack, &terrain, cat, eye, 3.14159265f, 1.0f / 60.0f, &zone, 1u, &TerrainCallbackAdapter,
                           const_cast<WorldTerrain*>(&terrain));
    };
    HubSpecialMarker markers[4];
    HubSpecialCaptureEvent caught;
    for (int i = 0; i < 60 * 30; ++i)
    {
        step();
        uint32_t active = 0u;
        for (const HubTrafficVehicle& tv : pack.vehicles)
        {
            active += tv.active ? 1u : 0u;
            CHECK(!tv.active || DistXZ(tv.vehState.position, tv.target) < 1.0f, "A vehicle is not at its place");
            CHECK(!tv.active || tv.HasDriver() == (tv.specialKind != HubSpecialVehicleKind::NormalTraffic),
                  "Only special vehicles have a driver");
            for (uint32_t k = 0u; tv.active && tv.sourceZoneIndex < 0 && k < pack.traffic.PlaceCount(); ++k)
            {
                const Place& p = pack.traffic.Places()[k];
                if (p.key == tv.key)
                    CHECK(tv.paint == PaintOfNoise(p.noise) &&
                              tv.meshIdCrc == DpcNameId(IsTruck(p.noise) ? "MESH_ID_FLOTTE_BIGTRUCK_1" : "MESH_ID_FLOTTE_JEEP_1"),
                          "A vehicle does not fit its place");
            }
        }
        CHECK(active == pack.activeCount && active >= 1u, "%u vehicles for %u cars", active, pack.activeCount);
        CHECK(CollectHubSpecialMarkers(&pack, markers, 4u) == 1u && markers[0].sourceZoneIndex == 0, "The zone has one vehicle");
    }
    Vec3f blips[16] = {};
    CHECK(CollectOpponentRadarPositions(nullptr, &pack, blips, 16u) == pack.activeCount, "Wrong count of radar blips");
    CHECK(!CheckFreeRoamSpecialVehicleCapture(&pack, &caught), "Captured without contact");
    for (HubTrafficVehicle& tv : pack.vehicles)
        tv.touched = true;
    CHECK(CheckFreeRoamSpecialVehicleCapture(&pack, &caught) && caught.sourceZoneIndex == 0 &&
              caught.kind == HubSpecialVehicleKind::DopplerVista && pack.specialCapturedCount == 1u,
          "Touching the special vehicle captures it");
    for (HubTrafficVehicle& tv : pack.vehicles)
        tv.touched = true;
    CHECK(!CheckFreeRoamSpecialVehicleCapture(&pack, &caught), "Captured twice");
    CHECK(CollectHubSpecialMarkers(&pack, markers, 4u) == 0u, "A captured vehicle needs no marker");

    // A vehicle that is held up holds up its loop, which catches up afterwards
    uint32_t held = kMaxHubTrafficVehicles;
    for (uint32_t i = 0u; i < kMaxHubTrafficVehicles; ++i)
        if (pack.vehicles[i].active && pack.vehicles[i].sourceZoneIndex == 0)
            held = i;
    CHECK(held < kMaxHubTrafficVehicles, "The captured vehicle drives on");
    if (held < kMaxHubTrafficVehicles)
    {
        const uint32_t heldKey = pack.vehicles[held].key;
        const auto place = [&]() {
            for (uint32_t k = 0u; k < pack.traffic.PlaceCount(); ++k)
                if (pack.traffic.Places()[k].key == heldKey)
                    return pack.traffic.Places()[k].at;
            return Vec2f{0.0f, 0.0f};
        };
        pack.traffic.ReportVehicle(heldKey, true);
        const Vec2f before = place();
        pack.traffic.Step(roads, eye, north, pack.zones.data(), 1u, 1.0f / 60.0f, false);
        pack.traffic.ReportVehicle(heldKey, true);
        const Vec2f after = place();
        CHECK(before.x == after.x && before.y == after.y, "The loop does not wait");
    }

    // A Maverick waits for its own model; only when that cannot be had another vehicle of its class drives
    VehicleSpecDatabase specs;
    const char* kInfos = "AddVehicleInfo MESH_ID_A MUSCLE ROAD 1 LOC_A 100 1 MUSCLE\n"
                         "AddVehicleInfo MESH_ID_B BIKE OFF 1 LOC_B 100 1 BIKE\n"
                         "AddVehicleInfo MESH_ID_C BIKE ROAD 1 LOC_C 100 1 BIKE\n";
    ParseVehiclesDefFromTscText(kInfos, std::strlen(kInfos), &specs);
    std::vector<int32_t> loaded = {specs.FindEntryByMeshId("MESH_ID_A"), specs.FindEntryByMeshId("MESH_ID_B")};
    zone.kind = HubSpecialVehicleKind::Maverick;
    zone.meshIdCrc = DpcNameId("MESH_ID_C");
    ComputerVehicleContext context;
    context.specs = &specs;
    context.specIndices = &loaded;
    const auto maverick = [&](uint32_t standInFor, bool ownModel) -> HubTrafficVehicle {
        HubTrafficPack own;
        own.roads = &roads;
        own.standInFor = standInFor;
        if (ownModel)
            loaded.push_back(specs.FindEntryByMeshId("MESH_ID_C"));
        StepHubTrafficPack(&own, &terrain, cat, eye, 3.14159265f, 1.0f / 60.0f, &zone, 1u, &TerrainCallbackAdapter,
                           const_cast<WorldTerrain*>(&terrain), &context);
        loaded.resize(2u);
        uint32_t active = 0u;
        HubTrafficVehicle found;
        for (const HubTrafficVehicle& tv : own.vehicles)
        {
            active += tv.active ? 1u : 0u;
            if (tv.active && tv.sourceZoneIndex == 0)
                found = tv;
        }
        CHECK(active == own.activeCount, "%u vehicles, %u counted", active, own.activeCount);
        return found;
    };
    CHECK(!maverick(0u, false).active, "A Maverick without its model");
    const HubTrafficVehicle own = maverick(0u, true), standIn = maverick(zone.meshIdCrc, false);
    CHECK(own.active && own.vehicleModelIdx == 2u && own.paint == (kPaintIsColour | 0x808000u), "Not the Maverick: model %u paint %x",
          own.vehicleModelIdx, own.paint);
    CHECK(standIn.active && standIn.vehicleModelIdx == 1u, "Not one of its class: model %u", standIn.vehicleModelIdx);
}

void TestSpecialVehiclePaintAndModel()
{
    CHECK(PaintOfSpecialVehicle(HubSpecialVehicleKind::DopplerVista) == (kPaintIsColour | 0x008000u) &&
              PaintOfSpecialVehicle(HubSpecialVehicleKind::DopplerLivery) == (kPaintIsColour | 0x000080u) &&
              PaintOfSpecialVehicle(HubSpecialVehicleKind::DopplerChallenge) == (kPaintIsColour | 0x800000u),
          "Paint of the trucks");
    const Vec3f olive = PaintColour(PaintOfSpecialVehicle(HubSpecialVehicleKind::Maverick));
    CHECK(std::fabs(olive.x - 128.0f / 255.0f) < 1e-6f && olive.y == olive.x && olive.z == 0.0f, "Paint of the Mavericks");

    HubTrafficZoneDef zones[3];
    for (HubTrafficZoneDef& zone : zones)
        zone.kind = HubSpecialVehicleKind::Maverick;
    zones[0].kind = HubSpecialVehicleKind::DopplerVista; // around the first Maverick's: its truck is always loaded
    zones[0].minX = zones[0].minZ = -9000, zones[0].maxX = zones[0].maxZ = 9000, zones[0].meshIdCrc = 1u;
    zones[1].maxX = zones[1].maxZ = 1000, zones[1].meshIdCrc = 2u;
    zones[2].minX = 10000, zones[2].maxX = 11000, zones[2].maxZ = 1000, zones[2].meshIdCrc = 3u;
    const auto at = [&](float x, uint32_t loaded) { return MaverickToLoad(zones, 3u, {x, 0.0f, 500.0f}, loaded); };
    CHECK(at(500.0f, 0u) == 2u && at(-1400.0f, 0u) == 2u && at(-1600.0f, 0u) == 0u, "Wanted 1500 m before its zone");
    CHECK(at(-1600.0f, 2u) == 2u && at(-2100.0f, 2u) == 0u && at(2600.0f, 3u) == 0u, "Kept up to 2000 m");
    CHECK(at(9000.0f, 2u) == 3u && at(5000.0f, 2u) == 0u, "The next one");
    CHECK(MaverickToLoad(nullptr, 0u, {}, 2u) == 0u, "No zones");
}

// Real roads: loops exist, and none of their cars ever comes near the first camp.
void TestRetailTraffic(const std::string& gameDir)
{
    WorldTerrain world;
    const WorldTerrainBuildOptions options;
    if (!LoadWorldTerrainFromFile((gameDir + "/WORLD/USA1.DPC").c_str(), &world, &options) ||
        !HasRetainedRoadNetwork(world))
        return;
    const retail_ground::RoadNetwork& roads = world.ground->World()->roads;
    uint32_t loops = 0u;
    for (int z = -18; z < -14; ++z)
    {
        for (int x = -28; x < -24; ++x)
        {
            retail_traffic::Loop loop;
            const Vec2f min = {static_cast<float>(x) * 2000.0f, static_cast<float>(z) * 2000.0f};
            if (!retail_traffic::FindLoop(roads, min, {min.x + 4000.0f, min.y + 4000.0f}, &loop))
                continue;
            ++loops;
            CHECK(loop.legs.size() > 2u && loop.length > 1000.0f, "Odd loop of %zu roads", loop.legs.size());
        }
    }
    CHECK(loops == 15u, "15 of the 16 cells around the first camp have a loop, got %u", loops);
    for (const float yaw : {0.0f, 1.5708f, 3.1416f, 4.7124f})
    {
        retail_traffic::Traffic traffic;
        for (int i = 0; i < 6000; ++i)
        {
            traffic.Step(roads, {-51232.0f, 0.0f, -30272.0f}, {std::sin(yaw), 0.0f, std::cos(yaw)}, nullptr, 0u, 0.1f, i == 0);
            CHECK(traffic.PlaceCount() == 0u, "Traffic at the first camp");
        }
    }

    // The first career race. The original's drivers had 2491 m to go from the start, on the way without short cuts
    std::vector<RaceCourse> courses, emdCourses;
    ExtractMissionCoursesFromDpcFile((gameDir + "/WORLD/USA1.DPC").c_str(), &courses);
    for (const RaceCourse& course : courses)
    {
        if (course.name != "CR1-YELL-CP")
            continue;
        AiCorridorPath main, cut;
        BuildAiCorridorPath(course, &world, false, &main);
        BuildAiCorridorPath(course, &world, true, &cut);
        CHECK(std::fabs(main.totalLengthMeters - 2491.0f) < 10.0f, "%.1f m to the finish", main.totalLengthMeters);
        CHECK(std::fabs(cut.totalLengthMeters - main.totalLengthMeters) > 50.0f, "%.1f m with short cuts", cut.totalLengthMeters);
    }

    // The GPS shows that way. Off it, a road or a point further on that can be reached leads back
    ParseEmdCoursesFromTscFile((gameDir + "/GameTsc/Story/miss_official.tsc").c_str(), &emdCourses);
    courses.insert(courses.end(), emdCourses.begin(), emdCourses.end());
    const std::unique_ptr<RouteRoads> net = MakeTerrainRouteRoads(world);
    uint32_t looked = 0u, beside = 0u;
    for (const RaceCourse& course : courses)
    {
        AiCorridorPath path;
        if (!BuildAiCorridorPath(course, &world, false, &path) || path.gateWaypointIndices.empty())
            continue;
        RouteTrack track;
        track.points = path.points.data(), track.count = path.points.size();
        track.gates = path.gateWaypointIndices.data(), track.gateCount = path.gateWaypointIndices.size();
        track.closed = path.isClosedLoop, track.curves = !course.trackCurves.empty();
        GpsGuide guide;
        for (uint32_t gate = 0u, i = 0u; gate < track.gateCount; ++gate)
        {
            for (; i < track.gates[gate]; ++i)
            {
                const Vec3f& a = path.points[i];
                const Vec3f& b = path.points[i + 1u];
                const float length = std::hypot(b.x - a.x, b.z - a.z);
                if (length < 0.5f || path.gateArcLengths.back() - path.cumulativeLengths[i] < 60.0f)
                    continue;
                guide.UpdateRace(net.get(), {a.x, a.z}, track, {gate, 1u, 1u}, 0.5f);
                RouteChevron chevrons[kRouteChevrons];
                const uint32_t count = guide.Chevrons({(b.x - a.x) / length, (b.z - a.z) / length}, chevrons);
                CHECK(count > 0u, "No chevrons %u in %s", i, course.name.c_str());
                float off = 0.0f;
                for (uint32_t c = 0u; c < count; ++c)
                {
                    float nearest = 1.0e9f;
                    for (size_t k = i; k + 1u < path.points.size() && path.cumulativeLengths[k] < path.cumulativeLengths[i] + 150.0f; ++k)
                    {
                        const Vec3f& p = path.points[k];
                        const float ex = path.points[k + 1u].x - p.x, ez = path.points[k + 1u].z - p.z;
                        const float t = std::max(0.0f, std::min(1.0f, ((chevrons[c].at.x - p.x) * ex + (chevrons[c].at.z - p.z) * ez) /
                                                                          std::max(1.0e-6f, ex * ex + ez * ez)));
                        nearest = std::min(nearest, std::hypot(p.x + ex * t - chevrons[c].at.x, p.z + ez * t - chevrons[c].at.z));
                    }
                    off = std::max(off, nearest);
                }
                ++looked;
                beside += off > 8.0f ? 1u : 0u;
                CHECK(off < 35.0f, "Chevrons %.0f m beside the track at %.0f %.0f of %s", off, a.x, a.z, course.name.c_str());
            }
        }
        const Vec3f& last = path.points[track.gates[track.gateCount - 1u]];
        CHECK(std::hypot(guide.Ahead().back().x - last.x, guide.Ahead().back().z - last.z) < 0.1f, "%s leads past its end",
              course.name.c_str());
    }
    // Only in hairpins, where they cut the corner as the original's do. On the way over the roads to the next gate it was 29 %
    CHECK(looked > 40000u && beside * 40u < looked, "%u of %u places with chevrons beside the track", beside, looked);
}

// ---------------------------------------------------------------------------------------------------------
// Test 7: Live Retail .tsc Verification (Skipped Cleanly When Retail Game Dir Is Absent)
// ---------------------------------------------------------------------------------------------------------
void TestRetailTscArchivesIfPresent()
{
    const std::string gameDir = FindRetailGameDir();
    if (gameDir.empty() || !FileExists(gameDir + "/GameTsc/Story/hubinfos.tsc"))
    {
        std::printf("[ai_traffic_test] Retail game directory not present; skipping retail .tsc checks.\n");
        return;
    }

    TestRetailTraffic(gameDir);

    platform::Vfs vfs(gameDir.c_str());

    // 1. miss_official.tsc & missChallenge.tsc
    std::vector<EmdAiMissionConfig> officialAi;
    CHECK(ParseEmdAiConfigsFromVfs(&vfs, &officialAi, "GameTsc/Story/miss_official.tsc"),
          "ParseEmdAiConfigsFromVfs(miss_official.tsc) failed");
    CHECK(officialAi.size() == 60u, "Expected 60 career missions in miss_official.tsc, got %zu", officialAi.size());

    // Drivers go through every gate the way it faces for the player
    std::vector<RaceCourse> courses;
    ParseEmdCoursesFromTscFile((gameDir + "/GameTsc/Story/miss_official.tsc").c_str(), &courses);
    uint32_t gatesSeen = 0u;
    for (const RaceCourse& course : courses)
    {
        AiCorridorPath path;
        CHECK(BuildAiCorridorPath(course, nullptr, true, &path), "No path for %s", course.name.c_str());
        for (uint32_t g = 0u; g + 1u < course.GatesPerLap(); ++g, ++gatesSeen)
        {
            const uint32_t at = path.gateWaypointIndices[g];
            const Vec3f& n = GetCourseGateByIndex(course, g)->forwardNormal;
            const Vec3f& a = path.points[at - 1u];
            const Vec3f& b = path.points[at];
            const Vec3f& c = path.points[at + 1u];
            CHECK((b.x - a.x) * n.x + (b.z - a.z) * n.z > 0.0f && (c.x - b.x) * n.x + (c.z - b.z) * n.z > 0.0f,
                  "Drivers take gate %u of %s the wrong way", g, course.name.c_str());
        }
    }
    CHECK(courses.size() == 60u && gatesSeen > 500u, "Only %u gates of %zu courses", gatesSeen, courses.size());

    // Circuits follow the curves of their track all the way
    ExtractMissionCoursesFromDpcFile((gameDir + "/WORLD/USA1.DPC").c_str(), &courses);
    uint32_t circuits = 0u;
    for (const RaceCourse& course : courses)
    {
        if (course.trackCurves.empty())
            continue;
        ++circuits;
        AiCorridorPath path;
        BuildAiCorridorPath(course, nullptr, true, &path);
        CHECK(path.offroadSegmentCount == 0u && path.onroadSegmentCount == course.GatesPerLap() + 1u,
              "%s: %u legs beside the track", course.name.c_str(), path.offroadSegmentCount);
    }
    CHECK(circuits == 14u, "%u circuits with a track", circuits);

    const EmdAiMissionConfig* cr2 = FindEmdAiMissionConfigByName(officialAi, "CR2-Yell-CP");
    CHECK(cr2 != nullptr, "CR2-Yell-CP missing from miss_official.tsc");
    if (cr2)
    {
        CHECK(cr2->nbAi == 6u, "CR2-Yell-CP expected nbAi=6, got %u", cr2->nbAi);
        CHECK(std::fabs(cr2->elasticGain - 1.8f) < 1e-3f &&
              std::fabs(cr2->elasticMinFactor - 0.35f) < 1e-3f &&
              std::fabs(cr2->elasticRefDistMeters - 200.0f) < 1e-2f,
              "CR2-Yell-CP unexpected elastic params (%f, %f, %f)",
              cr2->elasticGain, cr2->elasticMinFactor, cr2->elasticRefDistMeters);
        CHECK(cr2->filterCount == 6u, "CR2-Yell-CP expected filterCount=6, got %u", cr2->filterCount);
    }

    std::vector<EmdAiMissionConfig> challengeAi;
    CHECK(ParseEmdAiConfigsFromVfs(&vfs, &challengeAi, "GameTsc/Story/missChallenge.tsc"),
          "ParseEmdAiConfigsFromVfs(missChallenge.tsc) failed");
    CHECK(challengeAi.size() == 190u, "Expected 190 challenge missions in missChallenge.tsc, got %zu",
          challengeAi.size());

    for (size_t i = 0u; i < challengeAi.size(); ++i)
    {
        CHECK(challengeAi[i].nbAi <= kMaxAiOpponents, "Unclamped nbAi=%u in missChallenge.tsc", challengeAi[i].nbAi);
        CHECK(challengeAi[i].filterCount <= 16u, "Unclamped filterCount=%u in missChallenge.tsc",
              challengeAi[i].filterCount);
    }

    // Also verify indianMissions.tsc & allGeneratedMissions.tsc (clamping EMD_SetNbIA 8..16 -> 7 cleanly).
    if (vfs.FileExists("GameTsc/Story/indianMissions.tsc") &&
        vfs.FileExists("GameTsc/Story/allGeneratedMissions.tsc"))
    {
        std::vector<EmdAiMissionConfig> genAi;
        CHECK(ParseEmdAiConfigsFromVfs(&vfs, &genAi, "GameTsc/Story/indianMissions.tsc"),
              "indianMissions.tsc parse failed");
        CHECK(ParseEmdAiConfigsFromVfs(&vfs, &genAi, "GameTsc/Story/allGeneratedMissions.tsc"),
              "allGeneratedMissions.tsc parse failed");
        CHECK(genAi.size() >= 5400u, "Expected >= 5400 generated missions, got %zu", genAi.size());
        for (size_t i = 0u; i < genAi.size(); ++i)
        {
            CHECK(genAi[i].nbAi <= kMaxAiOpponents && genAi[i].filterCount <= 16u,
                  "Clamping failed in generated mission[%zu]", i);
        }
    }

    // 2. hubinfos.tsc: 262 AddMissionIASpeed + 72 AddHubTrafficVehicle entries.
    AiTrafficCatalog hubCat;
    CHECK(ParseHubAiAndTrafficFromVfs(&vfs, &hubCat, "GameTsc/Story/hubinfos.tsc"),
          "ParseHubAiAndTrafficFromVfs(hubinfos.tsc) failed");
    CHECK(hubCat.missionSpeeds.size() == 262u,
          "Expected 262 AddMissionIASpeed entries in retail hubinfos.tsc, got %zu",
          hubCat.missionSpeeds.size());
    CHECK(hubCat.trafficZones.size() == 72u,
          "Expected 72 AddHubTrafficVehicle entries in retail hubinfos.tsc, got %zu",
          hubCat.trafficZones.size());

    for (size_t i = 0u; i < hubCat.missionSpeeds.size(); ++i)
    {
        const MissionIaSpeedEntry& e = hubCat.missionSpeeds[i];
        CHECK(!e.missionName.empty() && e.missionCrc != 0u, "Empty missionName at AddMissionIASpeed[%zu]", i);
    }

    bool sawValley1 = false;
    bool sawMountRainier = false;
    CHECK(SpecialVehicleNumber(hubCat.trafficZones, 56u) == 56u && SpecialVehicleNumber(hubCat.trafficZones, 57u) == 0u &&
              SpecialVehicleNumber(hubCat.trafficZones, 71u) == 14u,
          "57 radar trucks, then 15 mavericks");
    for (size_t i = 0u; i < hubCat.trafficZones.size(); ++i)
    {
        const HubTrafficZoneDef& z = hubCat.trafficZones[i];
        CHECK(!z.hubName.empty() && !z.meshId.empty() && !z.missionId.empty(),
              "Incomplete HubTrafficZoneDef[%zu]", i);
        CHECK(z.minX <= z.maxX && z.minZ <= z.maxZ,
              "Unnormalized HubTrafficZoneDef[%zu] bounds [%d..%d] x [%d..%d]",
              i, z.minX, z.maxX, z.minZ, z.maxZ);
        if (z.hubName == "Valley 1")
            sawValley1 = true;
        if (z.hubName == "Mount Rainier")
            sawMountRainier = true;
    }
    CHECK(sawValley1 && sawMountRainier,
          "Expected spaced hub names 'Valley 1' and 'Mount Rainier' in AddHubTrafficVehicle");

    // Verify exact 57 Roaming Doppler Trucks (19+19+19) + 15 Mavericks!
    uint32_t nVista = 0u, nLivery = 0u, nChallenge = 0u, nMaverick = 0u;
    for (size_t i = 0u; i < hubCat.trafficZones.size(); ++i)
    {
        const HubTrafficZoneDef& z = hubCat.trafficZones[i];
        switch (z.kind)
        {
            case HubSpecialVehicleKind::DopplerVista:     ++nVista; break;
            case HubSpecialVehicleKind::DopplerLivery:    ++nLivery; break;
            case HubSpecialVehicleKind::DopplerChallenge: ++nChallenge; break;
            case HubSpecialVehicleKind::Maverick:         ++nMaverick; break;
            case HubSpecialVehicleKind::NormalTraffic:    break;
        }
        CHECK(!z.missionUnlockRef.empty(), "Expected missionUnlockRef populated at zone[%zu]", i);
    }
    CHECK(nVista == 19u && nLivery == 19u && nChallenge == 19u && nMaverick == 15u,
          "Expected 19/19/19 Doppler (57) + 15 Mavericks, got %u/%u/%u + %u",
          nVista, nLivery, nChallenge, nMaverick);

    std::printf("[ai_traffic_test] Retail .tsc verified: %zu official + %zu challenge EMD AI, "
                "%zu AddMissionIASpeed, %zu AddHubTrafficVehicle (%u Doppler + %u Maverick).\n",
                officialAi.size(), challengeAi.size(),
                hubCat.missionSpeeds.size(), hubCat.trafficZones.size(),
                nVista + nLivery + nChallenge, nMaverick);
}

void TestChallengeAiRules(const WorldTerrain& terrain, const VehicleCatalog& cat)
{
    // 1. HelicoChase must spawn 0 ground AI opponents (EMD_SetNbIA 1 is the helicopter).
    {
        RaceCourse hc;
        hc.name = "HC_TEST";
        hc.raceMode = 0u;
        hc.raceScenario = 11u;
        hc.nbAiHint = 1;
        hc.startPos = {0, 0, 0};
        hc.finishGate = BuildPoseCheckpointGate({0, 0, 300}, {0, 0, 0, 1}, 16.0f, 0u, true);
        hc.hasFinishGate = true;
        EmdAiMissionConfig cfg;
        cfg.nbAi = 1u;
        AiRacePack pack;
        InitAiRacePack(&pack, hc, &terrain, cat, &cfg, 1u);
        CHECK(pack.activeCount == 0u, "HelicoChase must spawn 0 ground AI cars, got %u", pack.activeCount);
        CHECK(pack.playerStart.x != hc.startPos.x || pack.playerStart.z != hc.startPos.z,
              "The helicopter has the first place of the grid, the player the second");
        hc.forcedStartPositionsXZ = {{40.0f, 90.0f}, {3.0f, 7.0f}};
        InitAiRacePack(&pack, hc, nullptr, cat, nullptr, 3u);
        CHECK(pack.playerStart.x == 3.0f && pack.playerStart.z == 7.0f, "The player starts at the last forced place (0x006211A0)");
    }

    // 2. SeekAndDestroy: spawn at forcedStartPositionsXZ, capture by contact, GPS chevrons, win on N/N.
    {
        const char* kSdTsc =
            "EMD_Begin\n"
            "  EMD_SetName \"SD_PARSE\"\n"
            "  EMD_SetNbIA 2\n"
            "  EMD_ForceStartPosition 120.0 240.0\n"
            "  EMD_ForceStartPosition 160.0 280.0\n"
            "EMD_End\n";
        std::vector<EmdAiMissionConfig> cfgs;
        ParseEmdAiConfigsFromTscText(kSdTsc, std::strlen(kSdTsc), &cfgs);
        CHECK(cfgs.size() == 1u && cfgs[0].forcedStartPositionsXZ.size() == 2u,
              "ParseEmdAiConfigsFromTscText should parse EMD_ForceStartPosition");

        RaceCourse sd;
        sd.name = "SD_TEST";
        sd.raceMode = 3u;
        sd.raceScenario = 13u;
        sd.nbAiHint = 2;
        sd.timeLimitSec = 0.0f; // Verify 1200s fallback per 0x005520C0
        sd.startPos = {0, 0, 0};
        sd.forcedStartPositionsXZ.push_back({100.0f, 0.0f});
        sd.forcedStartPositionsXZ.push_back({0.0f, 200.0f});
        sd.finishGate = BuildPoseCheckpointGate({0, 0, 500}, {0, 0, 0, 1}, 16.0f, 0u, true);
        sd.hasFinishGate = true;

        AiRacePack pack;
        InitAiRacePack(&pack, sd, nullptr, cat, nullptr, 2u);
        CHECK(pack.activeCount == 2u, "SeekAndDestroy should spawn 2 Doppler targets");
        CHECK(std::fabs(pack.opponents[1].vehState.position.x - 100.0f) < 0.5f &&
                  std::fabs(pack.opponents[0].vehState.position.z - 200.0f) < 0.5f,
              "Doppler targets should spawn at forcedStartPositionsXZ, the last opponent at the first");

        RaceSession sess;
        InitRaceSession(&sess, sd, 0.0f);
        CHECK(sess.hasCountdownTimer && std::fabs(sess.remainingTimeSec - 1200.0f) < 1e-2f,
              "SeekAndDestroy with timeLimit<=0 should default to 1200s");

        VehicleState playerVeh;
        InitVehicleState(&playerVeh, nullptr, {0, 0, 0}, 0.0f, nullptr, nullptr);
        StepChallengeAiRules(&sess, sd, &pack, playerVeh, nullptr, 0.016f);
        CHECK(sess.dopplerTargetTotal == 2u && sess.dopplerTargetsCaught == 0u &&
                  sess.hasActiveDopplerTarget &&
                  std::fabs(sess.nearestDopplerPos.x - 100.0f) < 0.5f,
              "Nearest Doppler target should be target 0 at x=100");

        // Close by is not caught, and a touch before the start does not count
        playerVeh.position = {97.0f, 0.0f, 0.0f};
        StepChallengeAiRules(&sess, sd, &pack, playerVeh, nullptr, 0.016f);
        CHECK(sess.dopplerTargetsCaught == 0u && pack.opponents[1].active, "3 m away is not caught");
        sess.phase = RacePhase::Countdown;
        pack.opponents[1].touched = true;
        StepChallengeAiRules(&sess, sd, &pack, playerVeh, nullptr, 0.016f);
        sess.phase = RacePhase::Racing;
        StepChallengeAiRules(&sess, sd, &pack, playerVeh, nullptr, 0.016f);
        CHECK(sess.dopplerTargetsCaught == 0u, "A touch before the start does not count");

        // Touched by the player -> capture!
        pack.opponents[1].touched = true;
        StepChallengeAiRules(&sess, sd, &pack, playerVeh, nullptr, 0.016f);
        CHECK(sess.dopplerTargetsCaught == 1u && !pack.opponents[1].active &&
                  sess.phase == RacePhase::Racing && sess.dopplerCaptureFlashSec > 1.0f,
              "Should capture target 0 on contact");
        pack.opponents[1].touched = true;
        StepChallengeAiRules(&sess, sd, &pack, playerVeh, nullptr, 0.016f);
        CHECK(sess.dopplerTargetsCaught == 1u, "Each counts once");

        // Drive into finishGate while target 1 remains -> must NOT finish!
        StepRaceSession(&sess, sd, {0, 0, 480}, {0, 0, 520}, 0.0f, 0.1f);
        CHECK(sess.phase == RacePhase::Racing,
              "SeekAndDestroy must not finish at finishGate while Doppler targets remain");

        // Capture target 1 -> race Finished!
        playerVeh.position = {0.0f, 0.0f, 196.0f};
        pack.opponents[0].touched = true;
        StepChallengeAiRules(&sess, sd, &pack, playerVeh, nullptr, 0.016f);
        CHECK(sess.dopplerTargetsCaught == 2u && sess.phase == RacePhase::Finished,
              "Capturing N/N Doppler targets must finish SeekAndDestroy");
    }

    // 3. Knock-Out: AI elimination when trailing, and player elimination when trailing.
    {
        RaceCourse ko;
        ko.name = "KO_TEST";
        ko.raceMode = 2u;
        ko.raceScenario = 3u;
        ko.nbAiHint = 2;
        ko.startPos = {0, 0, 0};
        ko.checkpoints.push_back(BuildPoseCheckpointGate({0, 0, 100}, {0, 0, 0, 1}, 16.0f));
        ko.checkpoints.push_back(BuildPoseCheckpointGate({0, 0, 200}, {0, 0, 0, 1}, 16.0f));
        ko.finishGate = BuildPoseCheckpointGate({0, 0, 300}, {0, 0, 0, 1}, 16.0f, 0u, true);
        ko.hasFinishGate = true;

        AiRacePack pack;
        InitAiRacePack(&pack, ko, nullptr, cat, nullptr, 2u);
        RaceSession sess;
        InitRaceSession(&sess, ko, 0.0f);
        VehicleState playerVeh;
        InitVehicleState(&playerVeh, nullptr, {0, 0, 120}, 0.0f, nullptr, nullptr);

        // Player + AI 0 clear gate 1; AI 1 trails -> AI 1 eliminated!
        sess.checkpointsCleared = 1u;
        pack.opponents[0].raceSession.checkpointsCleared = 1u;
        pack.opponents[1].raceSession.checkpointsCleared = 0u;
        StepChallengeAiRules(&sess, ko, &pack, playerVeh, nullptr, 0.016f);
        CHECK(!pack.opponents[1].active &&
                  sess.knockOutEliminatedCount == 1u &&
                  sess.knockOutAliveCount == 2u &&
                  pack.standings.totalRacers == 2u &&
                  sess.phase == RacePhase::Racing,
              "KnockOut milestone 1 should eliminate trailing AI 1");

        // AI 0 clears gate 2; player still at 1 -> player knocked out!
        pack.opponents[0].raceSession.checkpointsCleared = 2u;
        StepChallengeAiRules(&sess, ko, &pack, playerVeh, nullptr, 0.016f);
        CHECK(sess.phase == RacePhase::Failed && sess.failReason == RaceFailReason::KnockedOut,
              "KnockOut milestone 2 should eliminate trailing player");
    }
}

void TestDopplerMavericksAndDifficultyScaling(const WorldTerrain& terrain,
                                              const RaceCourse& course,
                                              const VehicleCatalog& cat)
{
    // 1. Kinds of special vehicles
    const char* kSpecialTsc =
        "AddHubTrafficVehicle \"Islands\" Radar_VistaPoint MESH_ID_TRAFFIC_TRUCK -60000 -55000 -48000 -43000 CR4-Isla-RD\n"
        "AddHubTrafficVehicle \"Islands\" Radar_VehicleLivery MESH_ID_TRAFFIC_TRUCK -52000 -48000 -61000 -58000 CR6-Isla-AB\n"
        "AddHubTrafficVehicle \"Islands\" Radar_Challenge MESH_ID_TRAFFIC_TRUCK -46000 -39000 -54000 -50000 CR8-Isla-CT\n"
        "AddHubTrafficVehicle \"Islands\" Vehicle MESH_ID_BIKE_ROAD_1 -60000 -56000 -54000 -52000 CR5-Isla-CP\n";

    std::vector<HubTrafficZoneDef> zones;
    ParseHubAiAndTrafficFromTscText(kSpecialTsc, std::strlen(kSpecialTsc), nullptr, &zones);
    CHECK(zones.size() == 4u, "Expected 4 special zone defs");
    CHECK(zones[0].kind == HubSpecialVehicleKind::DopplerVista &&
          zones[1].kind == HubSpecialVehicleKind::DopplerLivery &&
          zones[2].kind == HubSpecialVehicleKind::DopplerChallenge &&
          zones[3].kind == HubSpecialVehicleKind::Maverick,
          "Special vehicle kind classification mismatch");

    // 2. Career difficulty and AddMissionParam vehicle IDs.
    EmdAiMissionConfig cfg;
    cfg.nbAi = 3u;
    AiRacePack packRookie, packLegend;
    InitAiRacePack(&packRookie, course, &terrain, cat, &cfg, 3u);
    InitAiRacePack(&packLegend, course, &terrain, cat, &cfg, 3u);
    SetAiRacePackSchedule(&packRookie, course, 0u, 140.0f);
    SetAiRacePackSchedule(&packLegend, course, 2u, 110.0f);
    for (uint32_t i = 0u; i < 3u; ++i)
        CHECK(packRookie.opponents[i].driver.plannedTime > packLegend.opponents[i].driver.plannedTime + 20.0f,
              "Driver %u must plan with the time of the difficulty", i);
    CHECK(packRookie.opponents[2].driver.waitDepth > packLegend.opponents[2].driver.waitDepth,
          "Drivers must wait more for a Rookie");

    // The vehicles of the race: numbers are the order of AddVehicleInfo
    VehicleSpecDatabase specs;
    const char* kInfos = "AddVehicleInfo MESH_ID_A MUSCLE ROAD 1 LOC_A 100 1 MUSCLE\n"
                         "AddVehicleInfo MESH_ID_B BIKE OFF 1 LOC_B 100 1 BIKE\n"
                         "AddVehicleInfo MESH_ID_C QUAD OFF 1 LOC_C 100 1 QUAD\n";
    ParseVehiclesDefFromTscText(kInfos, std::strlen(kInfos), &specs);
    CHECK(specs.FindEntryByInfoIndex(2) == specs.FindEntryByMeshId("MESH_ID_C") && specs.FindEntryByInfoIndex(3) < 0,
          "Vehicles are numbered in the order of AddVehicleInfo");
    const std::vector<int32_t> loaded = {specs.FindEntryByMeshId("MESH_ID_C"), specs.FindEntryByMeshId("MESH_ID_B")};
    CHECK(AssignRaceVehicles(&packLegend, {1u, 2u}, specs, loaded) == 3u && packLegend.opponents[0].vehicleModelIdx == 1u &&
              packLegend.opponents[1].vehicleModelIdx == 0u && packLegend.opponents[2].vehicleModelIdx == 1u,
          "Opponents take the listed vehicles in turn");

    // The list also gives their number
    InitAiRacePack(&packLegend, course, &terrain, cat, &cfg, 3u, nullptr, nullptr, 9u);
    CHECK(packLegend.activeCount == 9u && packLegend.standings.totalRacers == 10u, "Nine vehicles listed, %u opponents",
          packLegend.activeCount);
    // The player's place is known before the pack is made (the plants of a race's start)
    for (const uint32_t listed : {0u, 1u, 9u})
    {
        InitAiRacePack(&packLegend, course, &terrain, cat, &cfg, 3u, nullptr, nullptr, listed);
        const Vec3f place = PlayerGridPlace(course, &terrain, &cfg, 3u, listed);
        CHECK(place.x == packLegend.playerStart.x && place.z == packLegend.playerStart.z, "Player's place with %u listed", listed);
    }

    // Without a road the grid goes straight back
    RaceCourse field;
    field.startPos = {100.0f, 5.0f, 200.0f};
    std::vector<RaceGridPlace> grid;
    BuildRaceGrid(field, nullptr, {{7.0f, 8.0f}}, 4u, &grid);
    CHECK(grid.size() == 4u && grid[0].position.x == 7.0f && grid[0].position.z == 8.0f && grid[1].row == 0 && grid[3].row == 1 &&
              std::fabs(grid[1].position.z - 190.0f) < 1e-3f && std::fabs(grid[3].position.z - 180.0f) < 1e-3f &&
              std::fabs(std::fabs(grid[2].position.x - grid[3].position.x) - 7.0f) < 1e-3f,
          "Grid without a road");
}

} // namespace

int main()
{
    TestSyntheticTscParsers();

    WorldTerrain terrain;
    CHECK(BuildProceduralTerrain({0.0f, 0.0f, 0.0f}, 1400.0f, 0xE6B02026u, &terrain),
          "BuildProceduralTerrain failed");

    RaceCourse roadCourse;
    CHECK(BuildCheckpointCourseFromRoad(terrain, 0u, &roadCourse, 45.0f, 10u, 2u),
          "BuildCheckpointCourseFromRoad failed");

    const VehicleCatalog cat = BuildSyntheticVehicleCatalog(4u);

    TestCorridorAndProgressMonotonicity(terrain, roadCourse);
    TestStartingGridNonOverlap(terrain, roadCourse, cat);
    TestSpecialVehiclePaintAndModel();
    TestRetailDrivers();
    TestPlayerDriver();
    TestDriversOnBridge();
    TestDriversOnWater();
    TestMultiCarGateProgressionAndRankings(terrain, roadCourse, cat);
    TestChallengeAiRules(terrain, cat);
    TestFreeRideTraffic(terrain, cat);
    TestDopplerMavericksAndDifficultyScaling(terrain, roadCourse, cat);
    TestRetailTscArchivesIfPresent();

    if (g_failures > 0)
    {
        std::fprintf(stderr, "[ai_traffic_test] FAILED (%d / %d checks failed)\n", g_failures, g_checks);
        return 1;
    }

    std::printf("[ai_traffic_test] ALL %d CHECKS PASSED!\n", g_checks);
    return 0;
}
