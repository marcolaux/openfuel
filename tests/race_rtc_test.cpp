// tests/race_rtc_test.cpp
//
// Host unit test for Stage E4b (fuelgx/race_rtc.h):
//   1. Synthetic tests:
//      - 0x0041D280 exponential-map rotation decoder & LH heading yaw
//      - 0x004F5A10 twin-post CP_LEFT/CP_RIGHT gate geometry builder & fallback
//      - Synthetic MISSION_COURSE scene-graph & .DPC BigFile extractor + conditional DEFAULTHIDE / UNHIDE_M_RUNNING
//      - Synthetic EMD_Begin .. EMD_End .tsc mission parser
//      - BuildCheckpointCourseFromRoad + full start-to-finish physical vehicle & multi-lap StepRaceSession
//      - Synthetic Rtc_Z (0x2A11CEE8) 10-section binary parse (0-byte drift) + multi-cut msgId 0x30 camera player
//   2. Live retail archive verification (read-only from $FUEL_GAME_DIR or $HOME/Projects/fuel-game when present):
//      - 19 Rtc_Z objects in DATAS/RTCSYS.DPC + all 26 RTC/*.DPC archives (45 / 45 Rtc_Z payloads, 0-byte drift)
//      - Multi-cut EvaluateRtcCamera across RTC/THE_INTRO.DPC & RTC/HUB_SALT_LAKE.DPC
//      - GameTsc/Story/miss_official.tsc (>= 55 career EMD courses) & missChallenge.tsc (>= 180 challenge EMD courses)
//      - All 15 MISSION_COURSE subtrees (72 CP_LEFT/CP_RIGHT gates incl. CR1-YELL-CP) from WORLD/USA1.DPC
//
// Strictly zero retail game bytes or extracted asset data are embedded in this file.

#include "fuelgx/dpc_loader.h"
#include "fuelgx/race_flight.h"
#include "fuelgx/race_rtc.h"
#include "fuelgx/world_animation.h"
#include "fuelgx/world_scene.h"
#include "retail_test_vehicle.h"

#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <algorithm>
#include <string>
#include <vector>
#include "retail_path.h"

namespace
{

const fuelgx::VehicleSpecEntry kCar = retail_test::CarSpec();

using namespace fuelgx;

constexpr float kPi = 3.14159265358979323846f;

int g_checks   = 0;
int g_failures = 0;

#define CHECK(cond, ...)                                                           \
    do                                                                             \
    {                                                                              \
        ++g_checks;                                                                \
        if (!(cond))                                                               \
        {                                                                          \
            fprintf(stderr, "FAIL [%s:%d]: ", __FILE__, __LINE__);                 \
            fprintf(stderr, __VA_ARGS__);                                          \
            fprintf(stderr, "\n");                                                 \
            ++g_failures;                                                          \
        }                                                                          \
    } while (0)

bool FileExists(const std::string& path)
{
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

bool DirExists(const std::string& path)
{
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

std::string FindRetailGameDir()
{
    const char* envDir = getenv("FUEL_GAME_DIR");
    if (envDir && envDir[0] != '\0' && DirExists(envDir))
        return std::string(envDir);

    const char* home = getenv("HOME");
    if (home && home[0] != '\0')
    {
        const std::string homeCandidate = std::string(home) + "/Projects/fuel-game";
        if (DirExists(homeCandidate))
            return homeCandidate;
    }

    if (DirExists(RetailRoot().c_str()))
        return RetailRoot();
    return std::string();
}

void AppendU8(std::vector<uint8_t>* buf, uint8_t v)
{
    buf->push_back(v);
}

void AppendLe16(std::vector<uint8_t>* buf, uint16_t v)
{
    buf->push_back(static_cast<uint8_t>(v & 0xFFu));
    buf->push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
}

void AppendLeI16(std::vector<uint8_t>* buf, int16_t v)
{
    AppendLe16(buf, static_cast<uint16_t>(v));
}

void AppendLe32(std::vector<uint8_t>* buf, uint32_t v)
{
    buf->push_back(static_cast<uint8_t>(v & 0xFFu));
    buf->push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    buf->push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    buf->push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
}

void AppendLeI32(std::vector<uint8_t>* buf, int32_t v)
{
    AppendLe32(buf, static_cast<uint32_t>(v));
}

void AppendLeF32(std::vector<uint8_t>* buf, float f)
{
    uint32_t bits = 0u;
    memcpy(&bits, &f, sizeof(float));
    AppendLe32(buf, bits);
}

void AppendVec3(std::vector<uint8_t>* buf, float x, float y, float z)
{
    AppendLeF32(buf, x);
    AppendLeF32(buf, y);
    AppendLeF32(buf, z);
}

void AppendMat4(std::vector<uint8_t>* buf, const Mat4& m)
{
    for (int i = 0; i < 16; ++i)
        AppendLeF32(buf, m.m[i]);
}

void AppendResourceRecord(std::vector<uint8_t>* block, uint32_t classCrc, uint32_t linkId,
                          uint32_t nameCrc, const std::vector<uint8_t>& body)
{
    const uint32_t headerSize = 4u;
    const uint32_t unpSize    = static_cast<uint32_t>(body.size());
    const uint32_t dataSize   = headerSize + unpSize;
    AppendLe32(block, dataSize);
    AppendLe32(block, headerSize);
    AppendLe32(block, unpSize);
    AppendLe32(block, 0u);
    AppendLe32(block, classCrc);
    AppendLe32(block, linkId);
    AppendLe32(block, nameCrc);
    block->insert(block->end(), body.begin(), body.end());
}

void AppendObjectRecord(std::vector<uint8_t>* block, uint32_t classCrc, uint32_t linkId,
                        uint32_t nameCrc, float nearZ, float farZ,
                        const std::vector<uint8_t>& body)
{
    std::vector<uint8_t> hdr(0x62u, 0u);
    memcpy(hdr.data() + 0x00u, &nameCrc, 4u);
    const float radius = 5.0f;
    memcpy(hdr.data() + 0x24u, &radius, 4u);
    memcpy(hdr.data() + 0x4Cu, &nearZ, 4u);
    memcpy(hdr.data() + 0x50u, &farZ, 4u);

    const uint32_t headerSize = static_cast<uint32_t>(hdr.size());
    const uint32_t unpSize    = static_cast<uint32_t>(body.size());
    const uint32_t dataSize   = headerSize + unpSize;
    AppendLe32(block, dataSize);
    AppendLe32(block, headerSize);
    AppendLe32(block, unpSize);
    AppendLe32(block, 0u);
    AppendLe32(block, classCrc);
    AppendLe32(block, linkId);
    block->insert(block->end(), hdr.begin(), hdr.end());
    block->insert(block->end(), body.begin(), body.end());
}

std::vector<uint8_t> BuildNodePayloadBytes(uint32_t parentLink, uint32_t headSonLink, uint32_t nextLink,
                                           uint32_t objectLink, uint32_t userDefLink,
                                           const Vec3f& pos, const Vec4f& rotQuat)
{
    std::vector<uint8_t> b;
    b.reserve(0xEAu);
    AppendLe32(&b, parentLink);
    AppendLe32(&b, headSonLink);
    AppendLe32(&b, 0u); // prevLinkId
    AppendLe32(&b, nextLink);
    AppendLe32(&b, objectLink);
    AppendLe32(&b, 0u); // objectDatasLinkId
    AppendLe32(&b, userDefLink);
    AppendLe32(&b, 0u); // lightLinkId
    AppendLe32(&b, 0u); // radiosity0
    AppendLe32(&b, 0u); // radiosity1

    // 0x82-byte node transform block.
    std::vector<uint8_t> blk(0x82u, 0u);
    memcpy(blk.data() + 0x00u, &rotQuat.x, 4u);
    memcpy(blk.data() + 0x04u, &rotQuat.y, 4u);
    memcpy(blk.data() + 0x08u, &rotQuat.z, 4u);
    memcpy(blk.data() + 0x0Cu, &rotQuat.w, 4u);
    memcpy(blk.data() + 0x10u, &pos.x, 4u);
    memcpy(blk.data() + 0x14u, &pos.y, 4u);
    memcpy(blk.data() + 0x18u, &pos.z, 4u);
    memcpy(blk.data() + 0x20u, &rotQuat.x, 4u);
    memcpy(blk.data() + 0x24u, &rotQuat.y, 4u);
    memcpy(blk.data() + 0x28u, &rotQuat.z, 4u);
    memcpy(blk.data() + 0x2Cu, &rotQuat.w, 4u);
    const float one = 1.0f;
    memcpy(blk.data() + 0x30u, &one, 4u);
    memcpy(blk.data() + 0x34u, &one, 4u);
    memcpy(blk.data() + 0x40u, &one, 4u);
    memcpy(blk.data() + 0x44u, &one, 4u);
    memcpy(blk.data() + 0x48u, &one, 4u);
    memcpy(blk.data() + 0x4Cu, &one, 4u);
    const float rad = 2.0f;
    memcpy(blk.data() + 0x5Cu, &rad, 4u);
    b.insert(b.end(), blk.begin(), blk.end());

    const Mat4 wm = BuildNodeLocalMatrix(pos, rotQuat, {1.0f, 1.0f, 1.0f});
    AppendMat4(&b, wm);
    return b;
}

std::vector<uint8_t> BuildUserDefineBytes(const char* text)
{
    const uint32_t len = static_cast<uint32_t>(strlen(text));
    std::vector<uint8_t> b;
    AppendLe32(&b, len);
    b.insert(b.end(), reinterpret_cast<const uint8_t*>(text), reinterpret_cast<const uint8_t*>(text) + len);
    return b;
}

std::vector<uint8_t> WrapSingleBlockDpc(uint32_t objCount, const std::vector<uint8_t>& blockBytes)
{
    std::vector<uint8_t> dpc(0x800u, 0u);
    const char* ver = "v1.381.67.09 - Synthetic Test Archive";
    memcpy(dpc.data(), ver, strlen(ver));
    const uint32_t blockCount = 1u;
    const uint32_t blkSize    = static_cast<uint32_t>(blockBytes.size());
    memcpy(dpc.data() + 0x104u, &blockCount, 4u);
    memcpy(dpc.data() + 0x120u, &objCount, 4u);
    memcpy(dpc.data() + 0x124u, &blkSize, 4u);
    dpc.insert(dpc.end(), blockBytes.begin(), blockBytes.end());
    const size_t pad = ((dpc.size() + 0x7FFu) & ~static_cast<size_t>(0x7FFu)) - dpc.size();
    dpc.insert(dpc.end(), pad, 0u);
    return dpc;
}

void TerrainSampleCallback(float x, float z, float* outY, Vec3f* outNormal, bool* outOnRoad, void* user)
{
    const WorldTerrain* t = static_cast<const WorldTerrain*>(user);
    SampleTerrainHeight(*t, x, z, outY, outNormal, outOnRoad);
}

// ---------------------------------------------------------------------------------------------------------
// 1. Synthetic Unit Tests
// ---------------------------------------------------------------------------------------------------------

void RunSyntheticMathAndParserTests()
{
    // 1A. 0x0041D280 exponential-map decoder.
    {
        const Vec4f qZero = DecodeEmdExpMapRotation(0.0f, 0.0f, 0.0f);
        CHECK(fabsf(qZero.x) < 1e-6f && fabsf(qZero.y) < 1e-6f && fabsf(qZero.z) < 1e-6f &&
                  fabsf(qZero.w - 1.0f) < 1e-6f,
              "Zero exp-map vector must decode to identity quaternion");

        const Vec4f qTiny = DecodeEmdExpMapRotation(1e-8f, -2e-8f, 3e-8f);
        CHECK(fabsf(qTiny.w - 1.0f) < 1e-6f, "Sub-threshold exp-map must decode to identity");

        const float yaw90 = 0.5f * kPi;
        const Vec4f qYaw  = DecodeEmdExpMapRotation(0.0f, yaw90, 0.0f);
        const float qNorm = sqrtf(qYaw.x * qYaw.x + qYaw.y * qYaw.y + qYaw.z * qYaw.z + qYaw.w * qYaw.w);
        CHECK(fabsf(qNorm - 1.0f) < 1e-5f, "Decoded exp-map quaternion must be unit length");
        CHECK(fabsf(qYaw.y - sinf(0.25f * kPi)) < 1e-5f && fabsf(qYaw.w - cosf(0.25f * kPi)) < 1e-5f,
              "90-deg +Y exp-map components mismatch");
        CHECK(fabsf(QuatToHeadingYaw(qYaw) - yaw90) < 1e-4f,
              "QuatToHeadingYaw must recover +90 deg heading");

        const Vec4f q3d = DecodeEmdExpMapRotation(0.4f, -1.1f, 0.7f);
        const float n3d = sqrtf(q3d.x * q3d.x + q3d.y * q3d.y + q3d.z * q3d.z + q3d.w * q3d.w);
        CHECK(fabsf(n3d - 1.0f) < 1e-5f, "Arbitrary 3D exp-map vector must produce unit quaternion");
    }

    // 1B. 0x004F5A10 CP_LEFT / CP_RIGHT gate builder.
    {
        const Vec3f posL = {-12.0f, 5.0f, 100.0f};
        const Vec3f posR = { 12.0f, 5.0f, 100.0f};
        const RaceCheckpointGate g = BuildTwinPostCheckpointGate(posL, posR);

        CHECK(g.hasTwinPosts, "Twin-post flag expected");
        CHECK(fabsf(g.center.x - 0.0f) < 1e-4f && fabsf(g.center.y - 5.0f) < 1e-4f &&
                  fabsf(g.center.z - 100.0f) < 1e-4f,
              "Gate center must be midpoint of CP_LEFT and CP_RIGHT");
        CHECK(fabsf(g.halfWidth - 12.0f) < 1e-4f, "halfWidth expected 12.0, got %.3f", g.halfWidth);

        const float expectedHalfYaw = 0.5f * atan2f(0.0f, -24.0f);
        CHECK(fabsf(g.rotationQuat.y - sinf(expectedHalfYaw)) < 1e-4f &&
                  fabsf(g.rotationQuat.w - cosf(expectedHalfYaw)) < 1e-4f,
              "0x004F5A10 gate quaternion mismatch");
        CHECK(fabsf(g.forwardNormal.x) < 1e-4f && fabsf(g.forwardNormal.z + 1.0f) < 1e-4f,
              "The left post in the west: the gate faces north");
        const RaceCheckpointGate gSwapped = BuildTwinPostCheckpointGate(posR, posL);
        CHECK(gSwapped.forwardNormal.z > 0.99f, "The left post in the east: the gate faces south");

        // Degenerate single-node fallback width = 16.0f.
        const RaceCheckpointGate gDegen = BuildTwinPostCheckpointGate(posL, posL);
        CHECK(fabsf(gDegen.halfWidth - 16.0f) < 1e-4f, "Single-node fallback halfWidth must be 16.0f");
    }

    // 1C. Synthetic MISSION_COURSE BigFile .DPC extractor & conditional visibility.
    {
        std::vector<uint8_t> blk;
        uint32_t objCount = 0u;

        auto addUd = [&](uint32_t linkId, const char* txt) {
            AppendResourceRecord(&blk, kClassCrcUserDefineZ, linkId, linkId, BuildUserDefineBytes(txt));
            ++objCount;
        };
        auto addNode = [&](uint32_t linkId, uint32_t parentLink, uint32_t headSon, uint32_t nextSib,
                           uint32_t udLink, const Vec3f& pos, const Vec4f& rot) {
            AppendResourceRecord(&blk, kClassCrcNodeZ, linkId, linkId,
                                 BuildNodePayloadBytes(parentLink, headSon, nextSib, 0u, udLink, pos, rot));
            ++objCount;
        };

        addUd(100u, "[MISSION_COURSE;EditRaceName SYNTH-MC-01;EditRaceNbLoop 2;editRaceMode 0;EditRaceScenario 3]");
        addUd(101u, "EditRaceStart");
        addUd(102u, "EditRaceCheck");
        addUd(103u, "CP_LEFT");
        addUd(104u, "CP_RIGHT");
        addUd(105u, "EditRaceEnd");

        const Vec4f qStart = DecodeEmdExpMapRotation(0.0f, 0.0f, 0.0f);
        addNode(10u, 0u,  11u, 0u,  100u, {0.0f, 0.0f, 0.0f},    {0.0f, 0.0f, 0.0f, 1.0f});
        addNode(11u, 10u, 0u,  12u, 101u, {0.0f, 2.0f, 10.0f},   qStart);
        addNode(12u, 10u, 13u, 15u, 102u, {0.0f, 0.0f, 0.0f},    {0.0f, 0.0f, 0.0f, 1.0f});
        addNode(13u, 12u, 0u,  14u, 103u, {-14.0f, 2.0f, 60.0f}, {0.0f, 0.0f, 0.0f, 1.0f});
        addNode(14u, 12u, 0u,  0u,  104u, { 14.0f, 2.0f, 60.0f}, {0.0f, 0.0f, 0.0f, 1.0f});
        addNode(15u, 10u, 0u,  0u,  105u, {0.0f, 2.0f, 120.0f},  qStart);

        const std::vector<uint8_t> dpc = WrapSingleBlockDpc(objCount, blk);
        std::vector<RaceCourse> courses;
        const uint32_t found = ExtractMissionCoursesFromDpcMemory(dpc.data(), dpc.size(), &courses);
        CHECK(found == 1u && courses.size() == 1u, "Expected 1 synthetic MISSION_COURSE, got %u", found);
        if (!courses.empty())
        {
            const RaceCourse& c = courses[0];
            CHECK(c.name == "SYNTH-MC-01", "Course name mismatch: %s", c.name.c_str());
            CHECK(c.lapCount == 2u && c.isCircuit, "Expected 2-lap circuit course");
            CHECK(c.raceScenario == 3u && c.raceMode == 0u, "Scenario/mode mismatch");
            CHECK(c.checkpoints.size() == 1u && c.hasFinishGate, "Expected 1 checkpoint + finish gate");
            CHECK(fabsf(c.checkpoints[0].halfWidth - 14.0f) < 1e-3f, "Twin-post halfWidth expected 14.0");
            CHECK(fabsf(c.finishGate.halfWidth - 18.0f) < 1e-3f, "EditRaceEnd default halfWidth expected 18.0");
        }

        // Conditional race prop visibility checks.
        const char* condProp = "CONDITION_OBJECT FLARE\nDEFAULTHIDE\nUNHIDE_M_RUNNING SYNTH-MC-01\n";
        CHECK(!ShouldDisplayConditionalRaceNode(condProp, nullptr), "DEFAULTHIDE prop must hide in free-roam");
        CHECK(!ShouldDisplayConditionalRaceNode(condProp, "OTHER-RACE"), "DEFAULTHIDE prop must hide in other race");
        CHECK(ShouldDisplayConditionalRaceNode(condProp, "synth-mc-01"),
              "UNHIDE_M_RUNNING prop must activate case-insensitively when matching race runs");
        CHECK(ShouldDisplayConditionalRaceNode("", nullptr), "Unconditional prop must always display");
    }

    // 1D. Synthetic EMD_Begin .. EMD_End .tsc parser.
    {
        const char* synthTsc =
            "// Synthetic mission definition\n"
            "EMD_Begin\n"
            "    EMD_SetName \"SYNTH_RAID_01\"\n"
            "    EMD_SetRaceMode 5\n"
            "    EMD_SetNbLap 1\n"
            "    EMD_SetTimer 95.0\n"
            "    EMD_SetStartPos 10.0 4.0 20.0\n"
            "    EMD_SetStartRot 0.0 0.0 0.0 1.0\n"
            "    EMD_SetCheckpoint 10.0 4.0 70.0 0.0 0.0 0.0 1.0 2\n"
            "    EMD_SetCheckpoint 35.0 5.0 120.0 0.0 0.52 0.0 1.0 0\n"
            "    EMD_SetEndPos 60.0 6.0 175.0\n"
            "    EMD_SetEndRot 0.0 0.52 0.0 1.0\n"
            "EMD_End\n";

        std::vector<RaceCourse> emdCourses;
        const uint32_t count = ParseEmdCoursesFromTscText(synthTsc, strlen(synthTsc), &emdCourses);
        CHECK(count == 1u, "Expected 1 synthetic EMD course, got %u", count);
        if (!emdCourses.empty())
        {
            const RaceCourse& c = emdCourses[0];
            CHECK(c.name == "SYNTH_RAID_01", "EMD name mismatch: %s", c.name.c_str());
            CHECK(c.raceMode == 5u && c.lapCount == 1u, "EMD mode/lap mismatch");
            CHECK(fabsf(c.timeLimitSec - 95.0f) < 1e-3f, "EMD timer mismatch");
            CHECK(c.checkpoints.size() == 2u && c.hasFinishGate, "Expected 2 checkpoints + finish gate");
            CHECK(c.checkpoints[0].typeFlag == 2u, "EMD checkpoint typeFlag mismatch");
            CHECK(c.checkpoints[1].typeFlag == 0u, "EMD checkpoint typeFlag 0 lost");
        }
        // Without a type a checkpoint has flags: the second kind for scenario 7 and 8 (0x005512C0).
        const char* bare = "EMD_Begin\n EMD_SetName \"B\"\n EMD_SetCheckpoint 1 2 3 0 0 0 1\n EMD_SetRaceScenario 7\nEMD_End\n"
                           "EMD_Begin\n EMD_SetName \"C\"\n EMD_SetCheckpoint 1 2 3 0 0 0 1\nEMD_End\n";
        ParseEmdCoursesFromTscText(bare, strlen(bare), &emdCourses);
        CHECK(emdCourses.size() == 2u && emdCourses[0].checkpoints[0].typeFlag == 2u &&
                  emdCourses[1].checkpoints[0].typeFlag == 1u,
              "EMD checkpoint default type");
    }
}

void RunSyntheticRoadRaceSimulationTest()
{
    WorldTerrain terrain;
    const bool builtTerrain = BuildProceduralTerrain({0.0f, 0.0f, 0.0f}, 1024.0f, 0xE4B02026u, &terrain);
    CHECK(builtTerrain && !terrain.roads.empty(), "Procedural terrain must provide a drivable road");
    if (!builtTerrain || terrain.roads.empty())
        return;

    // 2A. Single-lap point-to-point checkpoint race driven by physical VehicleState + ComputeAutopilotInput!
    {
        RaceCourse course;
        const bool ok = BuildCheckpointCourseFromRoad(terrain, 0u, &course, 32.0f, 5u, 1u);
        CHECK(ok, "BuildCheckpointCourseFromRoad must succeed");
        CHECK(course.checkpoints.size() >= 3u && course.hasFinishGate,
              "Expected >= 3 checkpoints + finish gate, got %zu", course.checkpoints.size());

        RaceSession session;
        InitRaceSession(&session, course, 1.5f); // 1.5s countdown -> Racing -> Finished
        CHECK(session.phase == RacePhase::Countdown, "Must start in Countdown when countdownSec > 0");
        CHECK(session.startCounted, "A start with a countdown is remembered for GO!");

        VehicleModel vehModel;
        vehModel.wheelbase  = 2.65f;
        vehModel.trackWidth = 1.65f;
        vehModel.wheelRadius = 0.38f;
        VehicleState veh;
        InitVehicleState(&veh, &vehModel, course.startPos, course.startYawRad, &TerrainSampleCallback, &terrain);

        // Step through 1.5s countdown while stationary at the start line.
        constexpr float dt = 1.0f / 60.0f;
        for (int f = 0; f < 95 && session.phase == RacePhase::Countdown; ++f)
            StepRaceSession(&session, course, veh.position, veh.position, veh.headingRad, dt);
        CHECK(session.phase == RacePhase::Racing, "Session must transition from Countdown to Racing");
        CHECK(fabsf(session.elapsedRaceSec) < 0.05f, "Elapsed race clock must start at 0 after countdown");

        // Drive the physical vehicle through every checkpoint to the finish line via GetActiveRaceWaypoint.
        for (int step = 0; step < 3600 && session.phase != RacePhase::Finished; ++step)
        {
            Vec3f targetPos = veh.position;
            const bool hasWp = GetActiveRaceWaypoint(session, course, &targetPos);
            CHECK(hasWp, "Active race waypoint must exist while Racing");

            Vec3f lookaheadPos = targetPos;
            if (const RaceCheckpointGate* nextG = GetCourseGateByIndex(course, session.nextGateIndex + 1u))
                lookaheadPos = nextG->center;

            const VehicleInput in = ComputeAutopilotInput(veh, targetPos, lookaheadPos, 95.0f);
            const Vec3f prevPos = veh.position;
            StepVehiclePhysicsWithSpec(&veh, &vehModel, &kCar, in, dt, &TerrainSampleCallback, &terrain);
            StepRaceSession(&session, course, prevPos, veh.position, veh.headingRad, dt);

            CHECK(isfinite(session.distanceToNextGateMeters) && isfinite(session.bearingToNextGateRad),
                  "Compass distance & bearing must stay finite");
            CHECK(session.bearingToNextGateRad >= -kPi - 1e-4f && session.bearingToNextGateRad <= kPi + 1e-4f,
                  "Compass bearing must stay wrapped in [-pi, +pi]");
        }

        CHECK(session.phase == RacePhase::Finished,
              "Autopilot vehicle must finish road race (cleared %u / %u)",
              session.checkpointsCleared, session.totalGates);
        CHECK(session.checkpointsCleared == course.GatesPerLap(),
              "All gates + finish line must be cleared (%u vs %u)",
              session.checkpointsCleared, course.GatesPerLap());
        CHECK(session.finishTimeSec > 1.0f && session.bestLapSec > 1.0f &&
                  fabsf(session.finishTimeSec - session.lastSplitSec) < 1e-4f,
              "Finish & split times must be recorded (finish=%.2fs, bestLap=%.2fs)",
              session.finishTimeSec, session.bestLapSec);
        Vec3f endWp = {};
        CHECK(!GetActiveRaceWaypoint(session, course, &endWp),
              "GetActiveRaceWaypoint must return false once Finished");
    }

    // 2B. 2-lap circuit wrapping + Baja off-angle proximity capture test.
    {
        RaceCourse circuit;
        circuit.name     = "SYNTH_CIRCUIT_2LAP";
        circuit.lapCount = 2u;
        circuit.isCircuit = true;
        circuit.startPos = {0.0f, 0.0f, 0.0f};
        circuit.checkpoints.push_back(
            BuildTwinPostCheckpointGate({-12.0f, 0.0f, 50.0f}, {12.0f, 0.0f, 50.0f}));
        circuit.checkpoints.push_back(
            BuildTwinPostCheckpointGate({38.0f, 0.0f, 100.0f}, {62.0f, 0.0f, 100.0f}));
        circuit.finishGate =
            BuildTwinPostCheckpointGate({-14.0f, 0.0f, 150.0f}, {14.0f, 0.0f, 150.0f});
        circuit.finishGate.isFinishLine = true;
        circuit.hasFinishGate = true;

        RaceSession s;
        InitRaceSession(&s, circuit, 0.0f);
        CHECK(!s.startCounted && s.phase == RacePhase::Racing, "No countdown, no GO!");
        CHECK(s.phase == RacePhase::Racing && s.totalLaps == 2u && s.totalGates == 3u,
              "2-lap circuit initial state mismatch");

        // Lap 1: cross gate 0 via corridor plane, gate 1 via Baja off-angle proximity sphere, gate 2 (lap line).
        StepRaceSession(&s, circuit, {0.0f, 0.0f, 40.0f}, {2.0f, 0.0f, 55.0f}, 0.0f, 1.0f);
        CHECK(s.nextGateIndex == 1u && s.currentLap == 1u, "Gate 0 plane crossing failed");

        // Driving along the line or past the post does not count, however near the centre; crossing the line does.
        StepRaceSession(&s, circuit, {45.0f, 0.0f, 97.0f}, {54.0f, 0.0f, 97.0f}, 0.5f * kPi, 0.4f);
        StepRaceSession(&s, circuit, {62.5f, 0.0f, 95.0f}, {62.5f, 0.0f, 105.0f}, 0.0f, 0.4f);
        CHECK(s.nextGateIndex == 1u, "Gate 1 passed without crossing its line");
        // The way of a step counts a tenth longer, and either direction is valid (0x005C1AD0).
        StepRaceSession(&s, circuit, {54.0f, 0.0f, 110.5f}, {54.0f, 0.0f, 100.5f}, kPi, 0.4f);
        CHECK(s.nextGateIndex == 2u && s.currentLap == 1u, "Gate 1 crossed from behind");

        StepRaceSession(&s, circuit, {0.0f, 0.0f, 140.0f}, {0.0f, 0.0f, 158.0f}, 0.0f, 1.3f);
        CHECK(s.currentLap == 2u && s.nextGateIndex == 0u && s.phase == RacePhase::Racing,
              "Crossing lap line on lap 1 must wrap to lap 2 gate 0");
        const float lap1Best = s.bestLapSec;
        CHECK(lap1Best > 2.0f, "Lap 1 time must be recorded");

        // Lap 2 (faster lap -> updates bestLapSec and finishes race!).
        StepRaceSession(&s, circuit, {0.0f, 0.0f, 42.0f}, {0.0f, 0.0f, 58.0f}, 0.0f, 0.7f);
        StepRaceSession(&s, circuit, {50.0f, 0.0f, 92.0f}, {50.0f, 0.0f, 108.0f}, 0.0f, 0.7f);
        StepRaceSession(&s, circuit, {0.0f, 0.0f, 142.0f}, {0.0f, 0.0f, 158.0f}, 0.0f, 0.8f);
        CHECK(s.phase == RacePhase::Finished && s.checkpointsCleared == 6u,
              "Lap 2 finish line must complete race (cleared=%u)", s.checkpointsCleared);
        CHECK(s.bestLapSec < lap1Best, "Faster lap 2 must update bestLapSec (%.2f < %.2f)", s.bestLapSec, lap1Best);
    }
}

// Every gate must face the way it was authored, whatever the next gate is, and be passed between its posts only.
void CheckGatesFaceAsAuthored(const std::vector<RaceCourse>& courses)
{
    uint32_t gates = 0u, awayFromNext = 0u;
    for (const RaceCourse& c : courses)
    {
        for (uint32_t i = 0u; i < c.GatesPerLap(); ++i)
        {
            const RaceCheckpointGate& g = *GetCourseGateByIndex(c, i);
            const Vec4f& q = g.rotationQuat;
            const float x = 2.0f * (q.x * q.z + q.w * q.y), z = 1.0f - 2.0f * (q.x * q.x + q.y * q.y);
            const float along = g.forwardNormal.x * x + g.forwardNormal.z * z;
            CHECK(along > 0.999f * sqrtf(x * x + z * z) && along > 0.0f, "%s gate %u is turned", c.name.c_str(), i);
            const auto at = [&](float ahead, float side) {
                return Vec3f{g.center.x + g.forwardNormal.x * ahead + g.rightAxis.x * side, g.center.y,
                             g.center.z + g.forwardNormal.z * ahead + g.rightAxis.z * side};
            };
            const float in = g.halfWidth - 0.2f, out = g.halfWidth + 0.2f;
            CHECK(TestSweptGateCrossing(g, at(-2.0f, in), at(2.0f, in), nullptr) &&
                      TestSweptGateCrossing(g, at(2.0f, -in), at(-2.0f, -in), nullptr) &&
                      !TestSweptGateCrossing(g, at(-2.0f, out), at(2.0f, out), nullptr) &&
                      !TestSweptGateCrossing(g, at(-2.0f, -out), at(2.0f, -out), nullptr),
                  "%s gate %u is not passed between its posts", c.name.c_str(), i);
            ++gates;
            if (i + 1u < c.GatesPerLap())
            {
                const Vec3f& next = GetCourseGateByIndex(c, i + 1u)->center;
                awayFromNext += (next.x - g.center.x) * g.forwardNormal.x + (next.z - g.center.z) * g.forwardNormal.z < 0.0f;
            }
        }
    }
    printf("  -> %u gates of %zu courses face as authored, %u of them away from the next one\n", gates, courses.size(),
           awayFromNext);
}

void RunSyntheticRtcParseAndCameraCutTest()
{
    const uint32_t kCam1NodeCrc   = DpcNameId("SYNTH_CAM_01");
    const uint32_t kCam1TargetCrc = DpcNameId("SYNTH_TGT_01");
    const uint32_t kCam2NodeCrc   = DpcNameId("SYNTH_CAM_02");
    const uint32_t kCam2TargetCrc = DpcNameId("SYNTH_TGT_02");

    // Build a complete 10-section Rtc_Z binary payload with 4 agent tracks, 2 camera tracks,
    // 4 25-byte nodeBindings, and 2 msgId==0x30 globalMsgs camera cuts at t=0.0s and t=2.0s.
    std::vector<uint8_t> rtcBody;
    AppendLeF32(&rtcBody, 4.0f); // 1. durationSec = 4.0s

    // 2. agentTrackCount = 4
    AppendLe32(&rtcBody, 4u);
    auto appendAgentTrack = [&](uint32_t nodeCrc, uint16_t bindIdx,
                                const Vec3f& p0, const Vec3f& p1) {
        AppendLe32(&rtcBody, nodeCrc);
        AppendLe16(&rtcBody, bindIdx);
        // 2 KeyRot12 keys (t=0 -> t=4)
        AppendLe32(&rtcBody, 2u);
        AppendLeF32(&rtcBody, 0.0f);
        AppendLeI16(&rtcBody, 0); AppendLeI16(&rtcBody, 0); AppendLeI16(&rtcBody, 0); AppendLeI16(&rtcBody, 2000);
        AppendLeF32(&rtcBody, 4.0f);
        AppendLeI16(&rtcBody, 0); AppendLeI16(&rtcBody, 0); AppendLeI16(&rtcBody, 0); AppendLeI16(&rtcBody, 2000);

        // scaleTrack: 1 KeyVec3Comp40 (1, 1, 1)
        AppendLe16(&rtcBody, 0x11u);
        AppendLe32(&rtcBody, 1u);
        AppendLe16(&rtcBody, 0u); AppendLe16(&rtcBody, 1u);
        AppendVec3(&rtcBody, 1.0f, 1.0f, 1.0f);
        AppendVec3(&rtcBody, 0.0f, 0.0f, 0.0f);
        AppendVec3(&rtcBody, 0.0f, 0.0f, 0.0f);

        // translationTrack: 2 KeyVec3Comp40 (ticks 0 -> 240 = 4.0s)
        AppendLe16(&rtcBody, 0x10u); // linear
        AppendLe32(&rtcBody, 2u);
        AppendLe16(&rtcBody, 0u); AppendLe16(&rtcBody, 1u);
        AppendVec3(&rtcBody, p0.x, p0.y, p0.z);
        AppendVec3(&rtcBody, 0.0f, 0.0f, 0.0f);
        AppendVec3(&rtcBody, p1.x - p0.x, p1.y - p0.y, p1.z - p0.z);

        AppendLe16(&rtcBody, 240u); AppendLe16(&rtcBody, 1u);
        AppendVec3(&rtcBody, p1.x, p1.y, p1.z);
        AppendVec3(&rtcBody, p1.x - p0.x, p1.y - p0.y, p1.z - p0.z);
        AppendVec3(&rtcBody, 0.0f, 0.0f, 0.0f);

        // agentMsgs = 0
        AppendLe32(&rtcBody, 0u);
    };

    appendAgentTrack(kCam1NodeCrc,   0u, {0.0f, 3.0f, -10.0f}, {10.0f, 4.0f, -10.0f});
    appendAgentTrack(kCam1TargetCrc, 1u, {0.0f, 1.5f,  20.0f}, { 5.0f, 1.5f,  20.0f});
    appendAgentTrack(kCam2NodeCrc,   2u, {50.0f, 8.0f,  0.0f}, {50.0f, 8.0f,  40.0f});
    appendAgentTrack(kCam2TargetCrc, 3u, {20.0f, 2.0f, 20.0f}, {20.0f, 2.0f,  60.0f});

    // 3. cameraTrackCount = 2
    AppendLe32(&rtcBody, 2u);
    auto appendCamTrack = [&](uint32_t camNodeCrc, uint16_t bindIdx, float fovRad, float rollRad) {
        AppendLe32(&rtcBody, camNodeCrc);
        AppendLe16(&rtcBody, bindIdx);

        // rollTrack (KeyFloatComp12)
        AppendLe16(&rtcBody, 0x10u);
        AppendLe32(&rtcBody, 1u);
        AppendLeF32(&rtcBody, 0.0f);
        AppendLeI16(&rtcBody, static_cast<int16_t>(rollRad * 4096.0f));
        AppendLeI16(&rtcBody, 0);
        AppendLeI16(&rtcBody, 0);
        AppendLe16(&rtcBody, 0xFFFFu);

        // fovTrack (KeyFloatComp12)
        AppendLe16(&rtcBody, 0x10u);
        AppendLe32(&rtcBody, 1u);
        AppendLeF32(&rtcBody, 0.0f);
        AppendLeI16(&rtcBody, static_cast<int16_t>(fovRad * 4096.0f));
        AppendLeI16(&rtcBody, 0);
        AppendLeI16(&rtcBody, 0);
        AppendLe16(&rtcBody, 0xFFFFu);

        // farTrack (KeyFloat16)
        AppendLe16(&rtcBody, 0x10u);
        AppendLe32(&rtcBody, 1u);
        AppendLeF32(&rtcBody, 0.0f);
        AppendLeF32(&rtcBody, 4200.0f);
        AppendLeF32(&rtcBody, 0.0f);
        AppendLeF32(&rtcBody, 0.0f);

        // nearTrack (KeyFloatComp12)
        AppendLe16(&rtcBody, 0x10u);
        AppendLe32(&rtcBody, 1u);
        AppendLeF32(&rtcBody, 0.0f);
        AppendLeI16(&rtcBody, static_cast<int16_t>(0.5f * 4096.0f));
        AppendLeI16(&rtcBody, 0);
        AppendLeI16(&rtcBody, 0);
        AppendLe16(&rtcBody, 0xFFFFu);
    };
    appendCamTrack(kCam1NodeCrc, 0u, 1.20f, 0.0f);
    appendCamTrack(kCam2NodeCrc, 2u, 1.45f, 0.15f);

    // 4. extraCrcs = 1
    AppendLe32(&rtcBody, 1u);
    AppendLe32(&rtcBody, 0x12345678u);

    // 5. omniTracks = 0
    AppendLe32(&rtcBody, 0u);

    // 6. nodeBindings = 4 (25 bytes each!)
    AppendLe32(&rtcBody, 4u);
    const uint32_t bindCrcs[4]  = {kCam1NodeCrc, kCam1TargetCrc, kCam2NodeCrc, kCam2TargetCrc};
    const uint32_t bindLinks[4] = {1001u, 1002u, 1003u, 1004u};
    for (int i = 0; i < 4; ++i)
    {
        AppendLe32(&rtcBody, 0u);
        AppendLe32(&rtcBody, bindCrcs[i]);
        AppendLe32(&rtcBody, 0u);
        AppendLeI32(&rtcBody, -1);
        AppendU8(&rtcBody, 0u);
        AppendLe32(&rtcBody, bindLinks[i]);
        AppendLe32(&rtcBody, 0u);
    }

    // 7. animBindings = 1 (24 bytes)
    AppendLe32(&rtcBody, 1u);
    for (int w = 0; w < 6; ++w)
        AppendLe32(&rtcBody, static_cast<uint32_t>(w));

    // 8 & 9. resLinks1 = 0, resLinks2 = 0
    AppendLe32(&rtcBody, 0u);
    AppendLe32(&rtcBody, 0u);

    // 10. globalMsgs: 2 time keys with msgId == 0x30 camera switches at t=0.0s and t=2.0s.
    AppendLe32(&rtcBody, 2u);
    AppendLeF32(&rtcBody, 0.0f);
    AppendLe32(&rtcBody, 1u);
    AppendLe32(&rtcBody, kRtcMsgSwitchCamera);
    AppendLe32(&rtcBody, 0u);
    AppendLe32(&rtcBody, 0u);
    AppendLe32(&rtcBody, 0u);
    AppendLe32(&rtcBody, kCam1NodeCrc);

    AppendLeF32(&rtcBody, 2.0f);
    AppendLe32(&rtcBody, 1u);
    AppendLe32(&rtcBody, kRtcMsgSwitchCamera);
    AppendLe32(&rtcBody, 0u);
    AppendLe32(&rtcBody, 0u);
    AppendLe32(&rtcBody, 0u);
    AppendLe32(&rtcBody, kCam2NodeCrc);

    // Direct 0-byte drift verification on ParseRtcPayload.
    RtcSequence seq;
    CHECK(ParseRtcPayload(rtcBody.data(), rtcBody.size(), &seq), "Synthetic Rtc_Z payload must parse with 0-byte drift");
    std::vector<uint8_t> drifted = rtcBody;
    drifted.push_back(0xAAu);
    RtcSequence badSeq;
    CHECK(!ParseRtcPayload(drifted.data(), drifted.size(), &badSeq),
          "ParseRtcPayload must reject payload with 1 trailing byte drift");

    // Package Rtc_Z + Node_Z + Camera_Z into a synthetic BigFile .DPC and evaluate camera cuts.
    std::vector<uint8_t> blk;
    uint32_t objCount = 0u;
    auto makeCamBody = [](float fov, float roll, uint32_t tgtLink) {
        std::vector<uint8_t> cb;
        AppendLeF32(&cb, fov);
        AppendLeF32(&cb, roll);
        AppendLe32(&cb, tgtLink);
        return cb;
    };

    AppendObjectRecord(&blk, kClassCrcCameraZ, 2001u, kCam1NodeCrc, 0.5f, 4000.0f, makeCamBody(1.1f, 0.0f, 1002u));
    ++objCount;
    AppendObjectRecord(&blk, kClassCrcCameraZ, 2002u, kCam2NodeCrc, 0.5f, 4000.0f, makeCamBody(1.1f, 0.0f, 1004u));
    ++objCount;

    const Vec4f qId = {0.0f, 0.0f, 0.0f, 1.0f};
    AppendResourceRecord(&blk, kClassCrcNodeZ, 1001u, kCam1NodeCrc,
                         BuildNodePayloadBytes(0u, 0u, 0u, 2001u, 0u, {0.0f, 3.0f, -10.0f}, qId));
    ++objCount;
    AppendResourceRecord(&blk, kClassCrcNodeZ, 1002u, kCam1TargetCrc,
                         BuildNodePayloadBytes(0u, 0u, 0u, 0u, 0u, {0.0f, 1.5f, 20.0f}, qId));
    ++objCount;
    AppendResourceRecord(&blk, kClassCrcNodeZ, 1003u, kCam2NodeCrc,
                         BuildNodePayloadBytes(0u, 0u, 0u, 2002u, 0u, {50.0f, 8.0f, 0.0f}, qId));
    ++objCount;
    AppendResourceRecord(&blk, kClassCrcNodeZ, 1004u, kCam2TargetCrc,
                         BuildNodePayloadBytes(0u, 0u, 0u, 0u, 0u, {20.0f, 2.0f, 20.0f}, qId));
    ++objCount;
    AppendResourceRecord(&blk, kClassCrcRtcZ, 3001u, DpcNameId("SYNTH_RTC"), rtcBody);
    ++objCount;

    const std::vector<uint8_t> dpc = WrapSingleBlockDpc(objCount, blk);
    RtcScene scene;
    CHECK(LoadRtcSceneFromMemory(dpc.data(), dpc.size(), &scene), "LoadRtcSceneFromMemory must succeed");
    CHECK(scene.sequences.size() == 1u && scene.worldScene.cameras.size() == 2u,
          "Synthetic RtcScene object counts mismatch");

    RtcCameraPose pCut0 = {};
    RtcCameraPose pCut1 = {};
    CHECK(EvaluateRtcCamera(scene, 0u, 1.0f, &pCut0) && pCut0.valid, "EvaluateRtcCamera at t=1.0s failed");
    CHECK(EvaluateRtcCamera(scene, 0u, 3.0f, &pCut1) && pCut1.valid, "EvaluateRtcCamera at t=3.0s failed");

    CHECK(pCut0.activeCameraNodeCrc == kCam1NodeCrc && pCut0.cutIndex == 0u, "t=1.0s must select Cam1 (cut 0)");
    CHECK(fabsf(pCut0.eye.x - 2.5f) < 1e-2f, "t=1.0s Cam1 interpolated eye.x expected 2.5, got %.3f", pCut0.eye.x);

    CHECK(pCut1.activeCameraNodeCrc == kCam2NodeCrc && pCut1.cutIndex == 1u, "t=3.0s must cut to Cam2 (cut 1)");
    CHECK(fabsf(pCut1.eye.x - 50.0f) < 1e-2f && fabsf(pCut1.eye.z - 30.0f) < 1e-2f,
          "t=3.0s Cam2 interpolated eye mismatch (%.2f, %.2f)", pCut1.eye.x, pCut1.eye.z);
    CHECK(fabsf(pCut1.farZ - 4200.0f) < 1e-2f && fabsf(pCut1.nearZ - 0.5f) < 1e-2f,
          "Cam2 clip planes mismatch (near=%.3f, far=%.1f)", pCut1.nearZ, pCut1.farZ);

    // ApplyRtcPoseToChaseCamera + worldOffset + PopulateViewportForRenderer integration.
    ChaseCameraState chaseCam;
    const Vec3f worldOffset = {1000.0f, 50.0f, -2000.0f};
    ApplyRtcPoseToChaseCamera(pCut1, &worldOffset, &chaseCam);
    CHECK(chaseCam.initialized, "ChaseCameraState must be initialized");
    CHECK(fabsf(chaseCam.eye.x - (pCut1.eye.x + 1000.0f)) < 1e-2f &&
              fabsf(chaseCam.target.z - (pCut1.target.z - 2000.0f)) < 1e-2f,
          "ApplyRtcPoseToChaseCamera must offset eye and target by worldOffset");

    ViewportZState vpZ;
    ViewportRecord vpRec;
    PopulateViewportForRenderer(chaseCam, 960, 544, &vpZ, &vpRec);
    CHECK(vpRec.hasEngineViewport && ResolveChaseCameraHandle(vpRec.targetHandle) != nullptr,
          "RTC-driven ChaseCameraState must resolve cleanly through PopulateViewportForRenderer");
}

// ---------------------------------------------------------------------------------------------------------
// 2. Live Retail Archive Verification (Read-Only when the retail install is present)
// ---------------------------------------------------------------------------------------------------------

void RunLiveRetailTests(const std::string& gameDir)
{
    printf("[race_rtc_test] Running live read-only retail checks against %s\n", gameDir.c_str());

    // 2A. Parse all 19 Rtc_Z records in DATAS/RTCSYS.DPC + all 26 RTC/*.DPC archives (45 / 45 with 0-byte drift!).
    {
        const std::string rtcSysPath = gameDir + "/DATAS/RTCSYS.DPC";
        CHECK(FileExists(rtcSysPath), "Missing %s", rtcSysPath.c_str());

        RtcScene sysScene;
        const bool sysOk = LoadRtcSceneFromFile(rtcSysPath.c_str(), &sysScene);
        CHECK(sysOk && sysScene.rtcParseErrors == 0u, "DATAS/RTCSYS.DPC must load with 0 errors");
        CHECK(sysScene.sequences.size() == 19u,
              "DATAS/RTCSYS.DPC expected 19 Rtc_Z objects, got %zu", sysScene.sequences.size());

        const std::string rtcDir = gameDir + "/RTC";
        std::vector<std::string> rtcFiles;
        if (DIR* d = opendir(rtcDir.c_str()))
        {
            while (struct dirent* ent = readdir(d))
            {
                const std::string name = ent->d_name;
                if (name.size() > 4u)
                {
                    const std::string ext = name.substr(name.size() - 4u);
                    if (ext == ".DPC" || ext == ".dpc")
                        rtcFiles.push_back(rtcDir + "/" + name);
                }
            }
            closedir(d);
        }
        std::sort(rtcFiles.begin(), rtcFiles.end());
        CHECK(rtcFiles.size() == 26u, "Expected 26 RTC/*.DPC files, found %zu", rtcFiles.size());

        size_t rtcDirPayloads = 0u;
        for (size_t i = 0u; i < rtcFiles.size(); ++i)
        {
            RtcScene sc;
            const bool ok = LoadRtcSceneFromFile(rtcFiles[i].c_str(), &sc);
            CHECK(ok && sc.rtcParseErrors == 0u && !sc.sequences.empty(),
                  "RTC archive %s failed Rtc_Z 0-byte drift load", rtcFiles[i].c_str());
            rtcDirPayloads += sc.sequences.size();
        }
        const size_t totalRtcPayloads = sysScene.sequences.size() + rtcDirPayloads;
        CHECK(totalRtcPayloads == 45u,
              "Expected 45 / 45 total retail Rtc_Z payloads with 0-byte drift, got %zu", totalRtcPayloads);
        printf("  -> Verified %zu / 45 Rtc_Z payloads across DATAS/RTCSYS.DPC + %zu RTC/*.DPC files (0-byte drift)\n",
               totalRtcPayloads, rtcFiles.size());
    }

    // 2B. Evaluate RTC/THE_INTRO.DPC & RTC/HUB_SALT_LAKE.DPC across camera cuts (msgId == 0x30) & timeline.
    {
        const std::string introPath = gameDir + "/RTC/THE_INTRO.DPC";
        RtcScene introScene;
        CHECK(LoadRtcSceneFromFile(introPath.c_str(), &introScene) && !introScene.sequences.empty(),
              "Failed to load RTC/THE_INTRO.DPC");
        if (!introScene.sequences.empty())
        {
            const float dur = introScene.sequences[0].durationSec;
            CHECK(dur > 25.0f, "THE_INTRO.DPC duration expected > 25s, got %.2fs", dur);

            RtcCameraPose p0 = {}, pMid = {}, pEnd = {};
            CHECK(EvaluateRtcCamera(introScene, 0u, 1.0f, &p0) && p0.valid, "THE_INTRO eval at 1.0s failed");
            CHECK(EvaluateRtcCamera(introScene, 0u, 12.0f, &pMid) && pMid.valid, "THE_INTRO eval at 12.0s failed");
            CHECK(EvaluateRtcCamera(introScene, 0u, 24.0f, &pEnd) && pEnd.valid, "THE_INTRO eval at 24.0s failed");

            CHECK(p0.activeCameraNodeCrc != pMid.activeCameraNodeCrc &&
                      pMid.activeCameraNodeCrc != pEnd.activeCameraNodeCrc,
                  "THE_INTRO.DPC must switch active camera across msgId==0x30 cuts (0x%08X -> 0x%08X -> 0x%08X)",
                  p0.activeCameraNodeCrc, pMid.activeCameraNodeCrc, pEnd.activeCameraNodeCrc);

            // Sample dense timeline to verify continuous motion & valid clip/FOV parameters.
            float cumulativeEyeTravel = 0.0f;
            float cumulativeTgtTravel = 0.0f;
            RtcCameraPose prevPose = {};
            for (int s = 0; s <= 36; ++s)
            {
                const float t = (dur * static_cast<float>(s)) / 36.0f;
                RtcCameraPose cur = {};
                CHECK(EvaluateRtcCamera(introScene, 0u, t, &cur) && cur.valid,
                      "THE_INTRO eval failed at t=%.2f", t);
                CHECK(isfinite(cur.eye.x) && isfinite(cur.eye.y) && isfinite(cur.eye.z) &&
                          isfinite(cur.target.x) && isfinite(cur.target.y) && isfinite(cur.target.z),
                      "Non-finite THE_INTRO camera eye/target at t=%.2f", t);
                CHECK(cur.fovRadians > 0.2f && cur.fovRadians < 2.8f &&
                          cur.nearZ >= 0.05f && cur.farZ > cur.nearZ + 10.0f,
                      "Invalid THE_INTRO camera frustum at t=%.2f (fov=%.3f near=%.3f far=%.1f)",
                      t, cur.fovRadians, cur.nearZ, cur.farZ);
                if (s > 0)
                {
                    const float dx = cur.eye.x - prevPose.eye.x;
                    const float dy = cur.eye.y - prevPose.eye.y;
                    const float dz = cur.eye.z - prevPose.eye.z;
                    cumulativeEyeTravel += sqrtf(dx * dx + dy * dy + dz * dz);

                    const float tx = cur.target.x - prevPose.target.x;
                    const float ty = cur.target.y - prevPose.target.y;
                    const float tz = cur.target.z - prevPose.target.z;
                    cumulativeTgtTravel += sqrtf(tx * tx + ty * ty + tz * tz);
                }
                prevPose = cur;
            }
            CHECK(cumulativeEyeTravel > 5.0f && cumulativeTgtTravel > 5.0f,
                  "THE_INTRO camera eye/target must move across cuts (eyeTravel=%.1fm, tgtTravel=%.1fm)",
                  cumulativeEyeTravel, cumulativeTgtTravel);
        }

        const std::string saltPath = gameDir + "/RTC/HUB_SALT_LAKE.DPC";
        RtcScene saltScene;
        CHECK(LoadRtcSceneFromFile(saltPath.c_str(), &saltScene) && !saltScene.sequences.empty(),
              "Failed to load RTC/HUB_SALT_LAKE.DPC");
        if (!saltScene.sequences.empty())
        {
            const float dur = saltScene.sequences[0].durationSec;
            RtcCameraPose pStart = {}, pEnd = {};
            CHECK(EvaluateRtcCamera(saltScene, 0u, 0.2f, &pStart) && pStart.valid, "HUB_SALT_LAKE t=0.2s failed");
            CHECK(EvaluateRtcCamera(saltScene, 0u, dur - 0.2f, &pEnd) && pEnd.valid, "HUB_SALT_LAKE end failed");
            const float eyeShift = sqrtf((pEnd.eye.x - pStart.eye.x) * (pEnd.eye.x - pStart.eye.x) +
                                         (pEnd.eye.y - pStart.eye.y) * (pEnd.eye.y - pStart.eye.y) +
                                         (pEnd.eye.z - pStart.eye.z) * (pEnd.eye.z - pStart.eye.z));
            const float tgtShift = sqrtf((pEnd.target.x - pStart.target.x) * (pEnd.target.x - pStart.target.x) +
                                         (pEnd.target.y - pStart.target.y) * (pEnd.target.y - pStart.target.y) +
                                         (pEnd.target.z - pStart.target.z) * (pEnd.target.z - pStart.target.z));
            CHECK(eyeShift > 5.0f && tgtShift > 5.0f,
                  "HUB_SALT_LAKE camera eye & target must animate (eyeShift=%.2fm, tgtShift=%.2fm)",
                  eyeShift, tgtShift);
        }
    }

    // 2C. Parse GameTsc/Story/miss_official.tsc (>= 55 career) & missChallenge.tsc (>= 180 challenge).
    {
        const std::string officialPath  = gameDir + "/GameTsc/Story/miss_official.tsc";
        const std::string challengePath = gameDir + "/GameTsc/Story/missChallenge.tsc";

        std::vector<RaceCourse> careerCourses;
        std::vector<RaceCourse> challengeCourses;
        const uint32_t careerCount    = ParseEmdCoursesFromTscFile(officialPath.c_str(), &careerCourses);
        const uint32_t challengeCount = ParseEmdCoursesFromTscFile(challengePath.c_str(), &challengeCourses);

        CHECK(careerCount >= 55u, "miss_official.tsc expected >= 55 EMD courses, got %u", careerCount);
        CHECK(challengeCount >= 180u, "missChallenge.tsc expected >= 180 EMD courses, got %u", challengeCount);

        for (size_t i = 0u; i < careerCourses.size(); ++i)
        {
            const RaceCourse& c = careerCourses[i];
            CHECK(!c.name.empty() && c.hasFinishGate && isfinite(c.startPos.x) && isfinite(c.startYawRad),
                  "Invalid career EMD course[%zu]", i);
        }
        for (size_t i = 0u; i < challengeCourses.size(); ++i)
        {
            const RaceCourse& c = challengeCourses[i];
            CHECK(!c.name.empty() && c.hasFinishGate && isfinite(c.startPos.x) && isfinite(c.startYawRad),
                  "Invalid challenge EMD course[%zu]", i);
        }
        CheckGatesFaceAsAuthored(careerCourses);
        CheckGatesFaceAsAuthored(challengeCourses);
        printf("  -> Parsed %u career EMD courses + %u challenge EMD courses\n", careerCount, challengeCount);
    }

    // 2D. Extract all 15 MISSION_COURSE subtrees (72 CP_LEFT/CP_RIGHT gates incl. CR1-YELL-CP) from WORLD/USA1.DPC.
    {
        const std::string usa1Path = gameDir + "/WORLD/USA1.DPC";
        std::vector<RaceCourse> usa1Courses;
        const uint32_t mcCount = ExtractMissionCoursesFromDpcFile(usa1Path.c_str(), &usa1Courses);
        CHECK(mcCount == 15u, "WORLD/USA1.DPC expected 15 MISSION_COURSE subtrees, got %u", mcCount);

        CheckGatesFaceAsAuthored(usa1Courses);

        uint32_t totalTwinGates = 0u;
        bool foundCr1YellCp     = false;
        for (size_t i = 0u; i < usa1Courses.size(); ++i)
        {
            const RaceCourse& c = usa1Courses[i];
            CHECK(!c.name.empty() && c.hasFinishGate && !c.checkpoints.empty(),
                  "USA1 MISSION_COURSE[%zu] incomplete", i);
            if (c.name == "CR1-YELL-CP")
                foundCr1YellCp = true;
            else
                CHECK(c.trackCurves.size() > 80u, "circuit %s has no track curves", c.name.c_str());
            CHECK(c.startHalfWidth > 8.0f && c.startHalfWidth < 60.0f && c.finishGate.hasOwnWidth,
                  "USA1 course %s: start %.1f m wide", c.name.c_str(), 2.0f * c.startHalfWidth);
            for (size_t g = 0u; g < c.checkpoints.size(); ++g)
            {
                const RaceCheckpointGate& gate = c.checkpoints[g];
                if (gate.hasTwinPosts)
                    ++totalTwinGates;
                CHECK(isfinite(gate.center.x) && isfinite(gate.center.y) && isfinite(gate.center.z) &&
                          gate.halfWidth > 1.0f && gate.halfWidth < 500.0f,
                      "USA1 course %s gate[%zu] invalid geometry (halfWidth=%.2f)",
                      c.name.c_str(), g, gate.halfWidth);
            }
        }
        CHECK(totalTwinGates == 72u,
              "WORLD/USA1.DPC expected 72 CP_LEFT/CP_RIGHT gates across 15 courses, got %u", totalTwinGates);
        CHECK(foundCr1YellCp, "WORLD/USA1.DPC MISSION_COURSE list must include CR1-YELL-CP");
        printf("  -> Extracted %u MISSION_COURSE subtrees (%u CP_LEFT/CP_RIGHT gates, CR1-YELL-CP=yes) from WORLD/USA1.DPC\n",
               mcCount, totalTwinGates);

        // Verify live conditional race prop visibility against WORLD/USA1_CR1_57AD4EF1.DPC if present.
        const std::string cr1OverlayPath = gameDir + "/WORLD/USA1_CR1_57AD4EF1.DPC";
        if (FileExists(cr1OverlayPath))
        {
            WorldScene cr1Scene;
            if (LoadWorldSceneFromFile(cr1OverlayPath.c_str(), &cr1Scene))
            {
                uint32_t defaultHiddenNodes = 0u;
                for (size_t ni = 0u; ni < cr1Scene.nodes.size(); ++ni)
                {
                    if (!ShouldDisplayConditionalRaceNode(cr1Scene, cr1Scene.nodes[ni], nullptr))
                        ++defaultHiddenNodes;
                }
                CHECK(defaultHiddenNodes > 0u,
                      "USA1_CR1_57AD4EF1.DPC expected conditional DEFAULTHIDE race overlay nodes");
            }
        }
    }
}

void RunNavigatorObjectiveTests()
{
    RaceCourse course;
    course.name = "SYNTH_NAV_TARGET";
    course.startPos = {0.0f, 0.0f, 0.0f};
    course.checkpoints.push_back(BuildTwinPostCheckpointGate({-12.0f, 0.0f, 80.0f}, {12.0f, 0.0f, 80.0f}));
    RaceSession session;
    InitRaceSession(&session, course, 0.0f);
    Vec3f at = {};
    CHECK(RaceGpsObjective(session, course, &at) && fabsf(at.z - 80.0f) < 0.5f, "The next gate is the objective");

    session.ruleMode = ChallengeRuleMode::SeekAndDestroy;
    session.hasActiveDopplerTarget = true;
    session.nearestDopplerPos = {100.0f, 0.0f, 0.0f};
    CHECK(RaceGpsObjective(session, course, &at) && at.x == 100.0f, "Seek and Destroy leads to the nearest truck");

    session.ruleMode = ChallengeRuleMode::HelicoChase;
    CHECK(!RaceGpsObjective(session, course, &at), "A Chopper Chase has no GPS (text 6016)");
    session.ruleMode = ChallengeRuleMode::SeekAndDestroy;
    for (RacePhase over : {RacePhase::Finished, RacePhase::Failed})
    {
        session.phase = over;
        CHECK(!RaceGpsObjective(session, course, &at), "A race that is over has no objective");
    }
}

void RunStageE8bChallengeModeTests(const std::string& gameDir)
{
    auto Near = [](float a, float b, float eps = 1e-3f) { return std::fabs(a - b) <= eps; };

    // 1. 1-arg degree rotation & extended EMD_* commands
    {
        const char* kEmd =
            "EMD_Begin\n"
            "  EMD_SetName \"DEG_AND_BONUS_TEST\"\n"
            "  EMD_SetRaceMode 3\n"
            "  EMD_SetRaceScenario 5\n"
            "  EMD_SetNbIA 0\n"
            "  EMD_SetWeatherScenario 4\n"
            "  EMD_HideStartEnd\n"
            "  EMD_AddReward 0 2500\n"
            "  EMD_SetTimer 20.0\n"
            "  EMD_SetTimerCheckBonus 5.0\n"
            "  EMD_SetCheckpointTimerBonus 12.0\n"
            "  EMD_SetCheckpointTimerBonus 18.0\n"
            "  EMD_ForceStartPosition 100.0 200.0\n"
            "  EMD_ForceStartPosition 300.0 400.0\n"
            "  EMD_SetStartPos 0.0 0.0 0.0\n"
            "  EMD_SetStartRot 135\n"
            "  EMD_SetCheckpoint 0.0 0.0 100.0 0.0 0.0 0.0 1.0 0\n"
            "  EMD_SetCheckpoint 0.0 0.0 200.0 0.0 0.0 0.0 1.0 0\n"
            "  EMD_SetEndPos 0.0 0.0 300.0\n"
            "  EMD_SetEndRot -45\n"
            "EMD_End\n";
        std::vector<RaceCourse> parsed;
        CHECK(ParseEmdCoursesFromTscText(kEmd, strlen(kEmd), &parsed) == 1u,
              "Stage E8b synthetic EMD parse failed");
        if (parsed.size() == 1u)
        {
            const RaceCourse& c = parsed[0];
            constexpr float kPi = 3.14159265358979323846f;
            CHECK(Near(c.startYawRad, 135.0f * (kPi / 180.0f), 1e-3f),
                  "1-arg EMD_SetStartRot 135 should convert to ~2.35619 rad, got %.5f", c.startYawRad);
            CHECK(Near(c.finishGate.headingYawRad, -45.0f * (kPi / 180.0f), 1e-3f),
                  "1-arg EMD_SetEndRot -45 should convert to ~-0.78540 rad, got %.5f", c.finishGate.headingYawRad);
            CHECK(c.weatherScenarioId == 4u, "EMD_SetWeatherScenario mismatch");
            CHECK(c.nbAiHint == 0, "EMD_SetNbIA 0 mismatch");
            CHECK(c.hideStartEnd, "EMD_HideStartEnd mismatch");
            CHECK(c.firstPlaceFuelReward == 2500u, "EMD_AddReward 0 mismatch");
            CHECK(Near(c.checkpointBonusSec, 5.0f), "EMD_SetTimerCheckBonus mismatch");
            CHECK(c.checkpointBonusesSec.size() == 2u &&
                      Near(c.checkpointBonusesSec[0], 12.0f) &&
                      Near(c.checkpointBonusesSec[1], 18.0f),
                  "EMD_SetCheckpointTimerBonus should append per-checkpoint bonuses");
            CHECK(Near(GetCourseCheckpointBonusSec(c, 0u), 12.0f) &&
                      Near(GetCourseCheckpointBonusSec(c, 1u), 18.0f) &&
                      Near(GetCourseCheckpointBonusSec(c, 2u), 5.0f),
                  "GetCourseCheckpointBonusSec fallback mismatch");
            CHECK(c.forcedStartPositionsXZ.size() == 2u &&
                      Near(c.forcedStartPositionsXZ[0].x, 100.0f) &&
                      Near(c.forcedStartPositionsXZ[1].y, 400.0f),
                  "EMD_ForceStartPosition parse mismatch");
            CHECK(ClassifyCourseRuleMode(c) == ChallengeRuleMode::CheckpointTimer,
                  "Expected CheckpointTimer rule mode");
            CHECK(strcmp(ChallengeRuleModeLabel(ChallengeRuleMode::CheckpointTimer), "CP ATTACK") == 0,
                  "Unexpected ChallengeRuleModeLabel for CheckpointTimer");

            // Buzzer-beater CheckpointTimer gate crossing adds bonus and survives!
            RaceSession sess;
            InitRaceSession(&sess, c, 0.0f);
            CHECK(sess.hasCountdownTimer && Near(sess.remainingTimeSec, 20.0f),
                  "CheckpointTimer init timer mismatch");
            StepRaceSession(&sess, c, {0, 0, 50}, {0, 0, 120}, 0.0f, 20.1f);
            CHECK(sess.phase == RacePhase::Racing && sess.checkpointsCleared == 1u,
                  "Buzzer-beater cp0 clear should extend timer instead of failing");
            CHECK(Near(sess.remainingTimeSec, 11.9f, 1e-2f),
                  "Expected 20 - 20.1 + 12 = 11.9s remaining, got %.3f", sess.remainingTimeSec);
            CHECK(Near(sess.lastTimeBonusAddedSec, 12.0f) && sess.timeBonusFlashSec > 1.0f,
                  "Expected bonus flash state");

            // Let timer expire without crossing cp1
            StepRaceSession(&sess, c, {0, 0, 120}, {0, 0, 125}, 0.0f, 15.0f);
            CHECK(sess.phase == RacePhase::Failed &&
                      sess.failReason == RaceFailReason::TimeExpired &&
                      Near(sess.remainingTimeSec, 0.0f),
                  "CheckpointTimer expiry should fail with TimeExpired");
        }
    }

    // 2. TimeTrial expiry & clear
    {
        RaceCourse tt;
        tt.name = "TT_TEST";
        tt.raceMode = 3u;
        tt.raceScenario = 4u;
        tt.timeLimitSec = 10.0f;
        tt.startPos = {0, 0, 0};
        tt.checkpoints.push_back(BuildPoseCheckpointGate({0, 0, 100}, {0, 0, 0, 1}, 16.0f));
        tt.finishGate = BuildPoseCheckpointGate({0, 0, 200}, {0, 0, 0, 1}, 16.0f, 0u, true);
        tt.hasFinishGate = true;
        CHECK(ClassifyCourseRuleMode(tt) == ChallengeRuleMode::TimeTrial, "Expected TimeTrial");

        RaceSession sClear;
        InitRaceSession(&sClear, tt, 0.0f);
        StepRaceSession(&sClear, tt, {0, 0, 0}, {0, 0, 120}, 0.0f, 4.0f);
        StepRaceSession(&sClear, tt, {0, 0, 120}, {0, 0, 220}, 0.0f, 4.0f);
        CHECK(sClear.phase == RacePhase::Finished, "TimeTrial clear before expiry should finish");

        RaceSession sFail;
        InitRaceSession(&sFail, tt, 0.0f);
        StepRaceSession(&sFail, tt, {0, 0, 0}, {0, 0, 50}, 0.0f, 10.5f);
        CHECK(sFail.phase == RacePhase::Failed && sFail.failReason == RaceFailReason::TimeExpired,
              "TimeTrial past limit should fail");
    }

    // 3. HelicoChase flight win & loss
    {
        RaceCourse hc;
        hc.name = "HELICO_TEST";
        hc.raceMode = 0u;
        hc.raceScenario = 11u;
        hc.startPos = {0, 0, 0};
        hc.forcedStartPositionsXZ.push_back({0.0f, 0.0f});
        hc.checkpoints.push_back(BuildPoseCheckpointGate({0, 0, 150}, {0, 0, 0, 1}, 16.0f));
        hc.finishGate = BuildPoseCheckpointGate({0, 0, 300}, {0, 0, 0, 1}, 16.0f, 0u, true);
        hc.hasFinishGate = true;
        CHECK(ClassifyCourseRuleMode(hc) == ChallengeRuleMode::HelicoChase, "Expected HelicoChase");

        hc.missionTimeSec = 20.0f;

        RaceSession sWin;
        InitRaceSession(&sWin, hc, 0.0f);
        CHECK(sWin.helicoActive && Near(sWin.helicoPos.y, 3.0f), "The helicopter starts 3 m over the ground");
        StepRaceSession(&sWin, hc, {0, 0, 0}, {0, 0, 180}, 0.0f, 3.0f);
        CHECK(sWin.helicoPos.z > 0.0f && sWin.helicoPos.z < 180.0f,
              "Helico should advance along path");
        StepRaceSession(&sWin, hc, {0, 0, 180}, {0, 0, 320}, 0.0f, 3.0f);
        CHECK(sWin.phase == RacePhase::Finished, "Player beating helico should win");

        // How far away the helicopter is does not matter (0x0062CFF0), and only the finish counts for the player (0x0062E650).
        RaceSession sAhead;
        InitRaceSession(&sAhead, hc, 0.0f);
        CHECK(sAhead.nextGateIndex == 1u && sAhead.totalGates == 2u, "The checkpoints of a Chopper Chase are the helicopter's");
        StepRaceSession(&sAhead, hc, {0, 0, 0}, {900, 0, 0}, 0.0f, 1.0f);
        CHECK(sAhead.phase == RacePhase::Racing, "Far from the helicopter the race goes on");
        StepRaceSession(&sAhead, hc, {900, 0, 0}, {0, 0, 299}, 0.0f, 1.0f);
        StepRaceSession(&sAhead, hc, {0, 0, 299}, {0, 0, 302}, 0.0f, 0.1f);
        CHECK(sAhead.phase == RacePhase::Finished, "First over the finish wins, whatever the way");

        // It is over the finish when the mission's time is over, wherever the player is (0x00620670); on the way it flies twice
        // as fast unless the player is more than 150 m behind.
        hc.checkpoints[0] = BuildPoseCheckpointGate({300, 0, 1000}, {0, 0, 0, 1}, 16.0f);
        hc.finishGate = BuildPoseCheckpointGate({0, 0, 2000}, {0, 0, 0, 1}, 16.0f, 0u, true);
        hc.missionTimeSec = 80.0f;
        float speeds[2];
        for (int near = 0; near < 2; ++near)
        {
            RaceSession s;
            InitRaceSession(&s, hc, 0.0f);
            const Vec3f player = {0.0f, 0.0f, near ? 1500.0f : -2000.0f};
            for (int i = 0; i < 300; ++i)
                StepRaceSession(&s, hc, player, player, 0.0f, 1.0f / 30.0f);
            speeds[near] = std::hypot(s.helicoVelocityXZ.x, s.helicoVelocityXZ.y);
            while (s.phase == RacePhase::Racing && s.elapsedRaceSec < 200.0f)
                StepRaceSession(&s, hc, player, player, 0.0f, 1.0f / 30.0f);
            CHECK(s.phase == RacePhase::Failed && s.failReason == RaceFailReason::HelicoBeatPlayer && Near(s.elapsedRaceSec, 80.0f, 0.5f),
                  "The helicopter should be there after 80 s, was after %.2f", s.elapsedRaceSec);
        }
        CHECK(speeds[0] > 24.0f && speeds[0] < 28.0f && speeds[1] > 40.0f, "Helicopter at %.1f and %.1f m/s", speeds[0], speeds[1]);
    }

    // The nose of the helicopter turns about the X axis of the map: down on the way north, a roll on the way east
    {
        RaceSession s;
        s.helicoPos = {10.0f, 20.0f, 30.0f};
        s.helicoSway = {1.0f, 0.5f, -1.0f};
        s.helicoNoseRad = 0.1f;
        const Mat4 north = HelicopterMatrix(s);
        CHECK(Near(north.m[9], -std::sin(0.1f), 1e-5f) && Near(north.m[10], std::cos(0.1f), 1e-5f) && Near(north.m[0], 1.0f, 1e-5f),
              "north: nose down");
        CHECK(Near(north.m[12], 11.0f) && Near(north.m[13], 20.5f) && Near(north.m[14], 29.0f), "drawn beside its way");
        s.helicoYawRad = 1.5707963f;
        const Mat4 east = HelicopterMatrix(s);
        CHECK(Near(east.m[8], 1.0f, 1e-5f) && Near(east.m[9], 0.0f, 1e-5f) && Near(east.m[1], std::sin(0.1f), 1e-5f), "east: a roll");
    }

    // Who wins a challenge that ended at the finish (0x0062CFF0)
    for (ChallengeRuleMode m : {ChallengeRuleMode::CareerCheckpoint, ChallengeRuleMode::CircuitRace, ChallengeRuleMode::Raid,
                                ChallengeRuleMode::KnockOut})
        CHECK(ChallengeWon(m, 1u) && !ChallengeWon(m, 2u), "%s is won by the first place only", ChallengeRuleModeLabel(m));
    for (ChallengeRuleMode m : {ChallengeRuleMode::TimeTrial, ChallengeRuleMode::CheckpointTimer, ChallengeRuleMode::SeekAndDestroy,
                                ChallengeRuleMode::HelicoChase})
        CHECK(ChallengeWon(m, 3u), "%s has no places", ChallengeRuleModeLabel(m));

    // 4. Raid & CircuitRace classification
    {
        RaceCourse raid;
        raid.raceMode = 6u;
        raid.raceScenario = 7u;
        CHECK(ClassifyCourseRuleMode(raid) == ChallengeRuleMode::Raid, "Expected Raid");

        RaceCourse circuit;
        circuit.raceMode = 4u;
        circuit.raceScenario = 6u;
        circuit.lapCount = 3u;
        CHECK(ClassifyCourseRuleMode(circuit) == ChallengeRuleMode::CircuitRace, "Expected CircuitRace");
    }

    // 5. Retail missChallenge.tsc full 190-course verification (skipped if retail dir absent)
    if (!gameDir.empty())
    {
        const std::string chalPath = gameDir + "/GameTsc/Story/missChallenge.tsc";
        std::vector<RaceCourse> courses;
        const uint32_t count = ParseEmdCoursesFromTscFile(chalPath.c_str(), &courses);
        CHECK(count == 190u && courses.size() == 190u,
              "Expected 190 retail missChallenge.tsc courses, got %u", count);

        uint32_t nSD = 0u, nHC = 0u, nKO = 0u, nCP = 0u, nTT = 0u, nRaid = 0u, nCirc = 0u, nCar = 0u;
        uint32_t cpBonusEntries = 0u, cpBonusCourses = 0u;
        uint32_t forceStartEntries = 0u, forceStartCourses = 0u;
        bool sawDeg135 = false;

        for (const RaceCourse& c : courses)
        {
            switch (ClassifyCourseRuleMode(c))
            {
                case ChallengeRuleMode::SeekAndDestroy:  ++nSD; break;
                case ChallengeRuleMode::HelicoChase:     ++nHC; break;
                case ChallengeRuleMode::KnockOut:        ++nKO; break;
                case ChallengeRuleMode::CheckpointTimer: ++nCP; break;
                case ChallengeRuleMode::TimeTrial:       ++nTT; break;
                case ChallengeRuleMode::Raid:            ++nRaid; break;
                case ChallengeRuleMode::CircuitRace:     ++nCirc; break;
                case ChallengeRuleMode::CareerCheckpoint:++nCar; break;
            }
            if (!c.checkpointBonusesSec.empty())
            {
                ++cpBonusCourses;
                cpBonusEntries += static_cast<uint32_t>(c.checkpointBonusesSec.size());
            }
            if (!c.forcedStartPositionsXZ.empty())
            {
                ++forceStartCourses;
                forceStartEntries += static_cast<uint32_t>(c.forcedStartPositionsXZ.size());
            }
            if (Near(c.startYawRad, 135.0f * (3.14159265358979323846f / 180.0f), 1e-3f))
                sawDeg135 = true;
        }

        CHECK(nSD == 19u && nHC == 19u && nKO == 19u && nCP == 19u &&
                  nTT == 38u && nRaid == 38u && nCirc == 19u && nCar == 19u,
              "Retail missChallenge mode counts mismatch: SD=%u HC=%u KO=%u CP=%u TT=%u Raid=%u Circ=%u Car=%u",
              nSD, nHC, nKO, nCP, nTT, nRaid, nCirc, nCar);
        CHECK(cpBonusEntries == 124u && cpBonusCourses == 12u,
              "Expected 124 EMD_SetCheckpointTimerBonus across 12 courses, got %u across %u",
              cpBonusEntries, cpBonusCourses);
        CHECK(forceStartEntries == 88u && forceStartCourses == 38u,
              "Expected 88 EMD_ForceStartPosition across 38 courses, got %u across %u",
              forceStartEntries, forceStartCourses);
        // The helicopter of every Chopper Chase is over the finish at the end of its time, with a player who stays behind and with
        // one who waits at the finish (first number of AddMissionTime, hubinfos.tsc).
        std::string hubInfos;
        if (FILE* f = std::fopen((gameDir + "/GameTsc/Story/hubinfos.tsc").c_str(), "rb"))
        {
            char part[4096];
            for (size_t n; (n = std::fread(part, 1, sizeof(part), f)) > 0u;)
                hubInfos.append(part, n);
            std::fclose(f);
        }
        for (RaceCourse& c : courses)
        {
            if (ClassifyCourseRuleMode(c) != ChallengeRuleMode::HelicoChase)
                continue;
            const std::string command = "AddMissionTime \"";
            for (size_t at = 0u; (at = hubInfos.find(command, at)) != std::string::npos;)
            {
                at += command.size();
                const size_t end = hubInfos.find('"', at);
                if (DpcNameId(hubInfos.substr(at, end - at).c_str()) == c.nameCrc)
                    c.missionTimeSec = std::strtof(hubInfos.c_str() + end + 1u, nullptr);
            }
            CHECK(c.missionTimeSec > 0.0f, "%s has no time", c.name.c_str());
            for (const Vec3f& player : {c.startPos, Vec3f{c.finishGate.center.x + 30.0f, 0.0f, c.finishGate.center.z}})
            {
                RaceSession s;
                InitRaceSession(&s, c, 0.0f);
                while (s.phase == RacePhase::Racing && s.elapsedRaceSec < 1000.0f)
                    StepRaceSession(&s, c, player, player, 0.0f, 1.0f / 30.0f);
                CHECK(s.phase == RacePhase::Failed && Near(s.elapsedRaceSec, c.missionTimeSec, 1.0f), "%s: helicopter after %.1f s of %.1f",
                      c.name.c_str(), s.elapsedRaceSec, c.missionTimeSec);
            }
        }
        CHECK(sawDeg135, "Expected retail 1-arg EMD_SetStartRot 135 -> ~2.35619 rad");
    }
}

void RunStageR1dGpsAndRtcPlayerTests(const std::string& gameDir)
{
    // 2. Live RtcCutscenePlayer: procedural fallback sweep + skip + letterbox easing.
    RtcCutscenePlayer player;
    RtcCutsceneOutput out0, outMid;
    CHECK(StartRtcCutscene(&player, RtcCutsceneKind::VictoryPodium, {100.0f, 10.0f, 200.0f}, 0.0f,
                           nullptr, nullptr, 0u, 4.0f),
          "StartRtcCutscene(VictoryPodium fallback) failed");
    CHECK(player.active && player.skippable && !player.hasLoadedScene, "Fallback player state mismatch");
    CHECK(StepRtcCutscene(&player, 0.0f, &out0) && !out0.usedRtcScene, "Expected procedural fallback output");
    CHECK(StepRtcCutscene(&player, 2.0f, &outMid) && outMid.letterboxRatio > 0.08f,
          "Mid-cutscene should display cinematic letterbox bars");
    CHECK(fabsf(outMid.eye.x - out0.eye.x) > 1.0f || fabsf(outMid.eye.z - out0.eye.z) > 1.0f,
          "Procedural VictoryPodium camera must orbit around anchor");
    CHECK(SkipRtcCutscene(&player) && !player.active && player.finished,
          "SkipRtcCutscene must finish skippable cutscene cleanly");

    // HeliportAirlift rises in Y over time.
    CHECK(StartRtcCutscene(&player, RtcCutsceneKind::HeliportAirlift, {0.0f, 0.0f, 0.0f}, 0.0f,
                           nullptr, nullptr, 0u, 4.0f), "StartRtcCutscene(HeliportAirlift) failed");
    RtcCutsceneOutput a0, a1;
    StepRtcCutscene(&player, 0.1f, &a0);
    StepRtcCutscene(&player, 3.0f, &a1);
    CHECK(a1.eye.y > a0.eye.y + 10.0f, "HeliportAirlift camera must ascend over time");

    // Live retail RTC/THE_INTRO.DPC playback through RtcCutscenePlayer when retail dir is available.
    if (!gameDir.empty() && FileExists(gameDir + "/RTC/THE_INTRO.DPC"))
    {
        const std::string introPath = gameDir + "/RTC/THE_INTRO.DPC";
        RtcCutscenePlayer retailPlayer;
        CHECK(StartRtcCutscene(&retailPlayer, RtcCutsceneKind::Intro, {0.0f, 0.0f, 0.0f}, 0.0f,
                               introPath.c_str()),
              "StartRtcCutscene(RTC/THE_INTRO.DPC) failed");
        RtcCutsceneOutput rout;
        CHECK(retailPlayer.hasLoadedScene && StepRtcCutscene(&retailPlayer, 1.0f, &rout) && rout.usedRtcScene,
              "Retail THE_INTRO.DPC should evaluate through RtcScene");
        StopRtcCutscene(&retailPlayer);
    }

    // A key shortly before the start is stored as the top of the tick range.
    {
        RtcKeyVec3Comp40 k;
        k.ticks60Hz = 65497u;
        CHECK(std::fabs(k.TimeSec() + 0.65f) < 0.001f, "negative key time %.3f", static_cast<double>(k.TimeSec()));
        k.ticks60Hz = 1000u;
        CHECK(std::fabs(k.TimeSec() - 16.6667f) < 0.001f, "key time %.3f", static_cast<double>(k.TimeSec()));
    }

    // The race start flight: without its file there is none; with it, it ends behind the start whatever its heading.
    {
        RtcCutscenePlayer flight;
        CHECK(!StartRtcCutscene(&flight, RtcCutsceneKind::RaceStart, {0.0f, 0.0f, 0.0f}, 0.0f, nullptr) && !flight.active,
              "RaceStart without a sequence must not start");
    }
    if (!gameDir.empty() && FileExists(gameDir + "/RTC/TELEPORT_HELICO.DPC"))
    {
        const std::string path = gameDir + "/RTC/TELEPORT_HELICO.DPC";
        for (const float yaw : {0.0f, 1.985f, -2.5f})
        {
            const Vec3f at = {100.0f, 20.0f, -300.0f};
            RtcCutscenePlayer flight;
            CHECK(StartRtcCutscene(&flight, RtcCutsceneKind::RaceStart, at, yaw, path.c_str()), "RaceStart failed");
            CHECK(std::fabs(flight.durationSec - 16.667f) < 0.01f, "RaceStart duration %.3f",
                  static_cast<double>(flight.durationSec));
            RtcCutsceneOutput out;
            StepRtcCutscene(&flight, 16.6f, &out);
            const float fx = std::sin(yaw), fz = std::cos(yaw);
            const float behind = (out.eye.x - at.x) * fx + (out.eye.z - at.z) * fz;
            const float aside = (out.eye.x - at.x) * fz - (out.eye.z - at.z) * fx;
            CHECK(behind < -6.4f && behind > -6.8f && std::fabs(aside) < 0.1f && out.eye.y - at.y > 2.5f &&
                      out.eye.y - at.y < 3.0f,
                  "RaceStart end behind %.2f aside %.2f", static_cast<double>(behind), static_cast<double>(aside));
            CHECK((out.target.x - out.eye.x) * fx + (out.target.z - out.eye.z) * fz > 6.0f, "RaceStart must look ahead");
            CHECK(std::fabs(out.fovDeg - 64.7f) < 0.3f, "RaceStart vertical angle %.2f", static_cast<double>(out.fovDeg));
            CHECK(out.letterboxRatio == 0.0f, "RaceStart has no bars");
            CHECK(!StepRtcCutscene(&flight, 1.0f, &out) || out.finished, "RaceStart must end");
            CHECK(!flight.active, "RaceStart still active after its end");
            CHECK(StartRtcCutscene(&flight, RtcCutsceneKind::RaceStart, at, yaw, path.c_str()) &&
                      SkipRtcCutscene(&flight) && !flight.active,
                  "RaceStart can be skipped");

            // The helicopter comes in high, the vehicle hangs below it and is set down on its place.
            CHECK(StartRtcCutscene(&flight, RtcCutsceneKind::RaceStart, at, yaw, path.c_str()), "RaceStart failed");
            RaceFlightPose pose;
            flight.timeSec = 0.0f;
            CHECK(EvaluateRaceFlight(flight, &pose), "flight pose");
            CHECK(pose.helicopter.m[13] - at.y > 30.0f && pose.vehicleOffset.y > 30.0f &&
                      pose.helicopter.m[13] - at.y > pose.vehicleOffset.y,
                  "start heights %.1f %.1f", static_cast<double>(pose.helicopter.m[13] - at.y),
                  static_cast<double>(pose.vehicleOffset.y));
            const float back = pose.vehicleOffset.x * fx + pose.vehicleOffset.z * fz;
            CHECK(back < -14.0f && back > -15.0f, "vehicle behind its place %.2f", static_cast<double>(back));
            flight.timeSec = 8.0f;
            CHECK(EvaluateRaceFlight(flight, &pose) && std::fabs(pose.helicopter.m[13] - at.y - 23.26f) < 0.1f,
                  "hover height %.2f", static_cast<double>(pose.helicopter.m[13] - at.y));
            flight.timeSec = 14.0f;
            CHECK(EvaluateRaceFlight(flight, &pose) && std::fabs(pose.vehicleOffset.x) < 0.05f &&
                      std::fabs(pose.vehicleOffset.y) < 0.05f && std::fabs(pose.vehicleOffset.z) < 0.05f,
                  "vehicle set down at %.2f %.2f %.2f", static_cast<double>(pose.vehicleOffset.x),
                  static_cast<double>(pose.vehicleOffset.y), static_cast<double>(pose.vehicleOffset.z));
            // The hook holds the vehicle while it hangs, at the file's own places, and winches back up without it.
            for (const float time : {1.0f, 6.0f, 9.0f, 11.5f})
            {
                flight.timeSec = time;
                CHECK(EvaluateRaceFlight(flight, &pose) && std::fabs(pose.hookOffset.x - pose.vehicleOffset.x) < 0.1f &&
                          std::fabs(pose.hookOffset.y - pose.vehicleOffset.y) < 0.1f &&
                          std::fabs(pose.hookOffset.z - pose.vehicleOffset.z) < 0.1f,
                      "hook off the vehicle at %.1f s", static_cast<double>(time));
            }
            flight.timeSec = 13.3f;
            CHECK(EvaluateRaceFlight(flight, &pose) && pose.hookOffset.y > 10.0f, "hook not winched up %.2f",
                  static_cast<double>(pose.hookOffset.y));
            // The rotors blow up dust where the vehicle is set down, for 15 s.
            Mat4 dust = {};
            flight.timeSec = 0.0f;
            CHECK(EvaluateFlightEffect(flight, kFlightDustEffect, &dust), "no dust at the start of the flight");
            const float along = (dust.m[12] - at.x) * fx + (dust.m[14] - at.z) * fz;
            const float beside = (dust.m[12] - at.x) * fz - (dust.m[14] - at.z) * fx;
            CHECK(std::fabs(along + 11.917f) < 0.01f && std::fabs(beside) < 0.05f && std::fabs(dust.m[13] - at.y - 0.357f) < 0.01f,
                  "dust at %.2f %.2f, %.2f up", static_cast<double>(along), static_cast<double>(beside),
                  static_cast<double>(dust.m[13] - at.y));
            CHECK(std::fabs(std::sqrt(dust.m[0] * dust.m[0] + dust.m[2] * dust.m[2]) - 1.0f) < 0.01f, "the dust takes the size of its node");
            flight.timeSec = 14.9f;
            CHECK(EvaluateFlightEffect(flight, kFlightDustEffect, &dust), "dust must last");
            flight.timeSec = 15.1f;
            CHECK(!EvaluateFlightEffect(flight, kFlightDustEffect, &dust), "dust must end");
            CHECK(!EvaluateFlightEffect(flight, 0x12345678u, &dust), "an effect the file does not name");
            CHECK(pose.ropesFree > 0.4f && pose.ropesFree < 1.0f, "ropes half drawn in %.2f", static_cast<double>(pose.ropesFree));
            // It turns as its node: 5 degrees to a side at 2.5 s, upright; on the ground it stands as it stood before.
            flight.timeSec = 2.5f;
            CHECK(EvaluateRaceFlight(flight, &pose) && pose.ropesFree == 0.0f, "flight pose");
            Vec3f left = {fz, 0.0f, -fx}, up = {0.1f, 0.995f, 0.0f}, forward = {fx, 0.0f, fz};
            FlightVehicleAxes(pose, &left, &up, &forward);
            CHECK(std::fabs(forward.x * fz - forward.z * fx - 0.09f) < 0.005f && up.y > 0.9999f &&
                      std::fabs(left.x * forward.z - left.z * forward.x - 1.0f) < 0.001f,
                  "vehicle turned by %.3f", static_cast<double>(forward.x * fz - forward.z * fx));
            flight.timeSec = 14.0f;
            CHECK(EvaluateRaceFlight(flight, &pose) && pose.ropesFree == 1.0f, "ropes drawn in %.2f", static_cast<double>(pose.ropesFree));
            const Vec3f stood = {0.1f, 0.995f, 0.0f};
            up = stood;
            FlightVehicleAxes(pose, &left, &up, &forward);
            CHECK(std::fabs(up.x - stood.x) < 0.001f && std::fabs(up.z) < 0.001f, "the vehicle on the ground was turned");
            // The flight to a heliport is the same one.
            CHECK(StartRtcCutscene(&flight, RtcCutsceneKind::HeliportAirlift, at, yaw, path.c_str()), "airlift failed");
            StepRtcCutscene(&flight, 16.6f, &out);
            CHECK((out.eye.x - at.x) * fx + (out.eye.z - at.z) * fz < -6.4f && out.letterboxRatio == 0.0f &&
                      std::fabs(out.fovDeg - 64.7f) < 0.3f,
                  "airlift does not end behind the vehicle");
        }
    }
}

void RunFlightRopeTest()
{
    // A helicopter three times its model, turned by a quarter, its ropes' ends 5 m under it; the vehicle 20 m below.
    Mat4 heli = {};
    heli.m[2] = -3.0f, heli.m[5] = 3.0f, heli.m[8] = 3.0f, heli.m[15] = 1.0f;
    heli.m[12] = 10.0f, heli.m[13] = 100.0f, heli.m[14] = 20.0f;
    const Vec3f rest[4] = {{0.5f, -1.7f, 0.1f}, {0.5f, -1.7f, -0.6f}, {-0.5f, -1.7f, 0.1f}, {-0.5f, -1.7f, -0.6f}};
    const FlightLoad load = {{10.0f, 80.0f, 20.0f}, {0.0f, 0.0f, -1.0f}, {0.0f, 1.0f, 0.0f}, {1.0f, 0.0f, 0.0f},
                             {2.0f, 1.5f, 4.0f}};
    Vec3f shift[4];
    FlightRopeShifts(heli, load, rest, shift);
    for (int i = 0; i < 4; ++i)
    {
        const float m[3] = {rest[i].x + shift[i].x, rest[i].y + shift[i].y, rest[i].z + shift[i].z};
        float w[3];
        for (int k = 0; k < 3; ++k)
            w[k] = m[0] * heli.m[k] + m[1] * heli.m[4 + k] + m[2] * heli.m[8 + k] + heli.m[12 + k];
        const float along = w[0] - load.at.x, side = load.at.z - w[2];
        CHECK(std::fabs(w[1] - 80.9f) < 0.001f && std::fabs(std::fabs(side) - 0.7f) < 0.001f &&
                  std::fabs(std::fabs(along) - 1.2f) < 0.001f && (side > 0.0f) == (rest[i].x > 0.0f) &&
                  (along > 0.0f) == (rest[i].z > -0.25f),
              "rope %d ends at %.2f %.2f %.2f", i, static_cast<double>(w[0]), static_cast<double>(w[1]),
              static_cast<double>(w[2]));
    }
}

void RunStageR2bCustomWaypointsTest()
{
    auto heightFn = [](float x, float z, void*) -> float {
        return 10.0f + 0.01f * x + 0.02f * z;
    };

    // 1. Reject invalid inputs (< 2 waypoints or null)
    {
        RaceCourse dummy;
        const float onePt[1][2] = {{0.0f, 0.0f}};
        CHECK(!BuildRaceCourseFromWaypointsXZ(nullptr, 4u, false, 1u, 0.0f, "BAD", &dummy),
              "Null waypoints must fail");
        CHECK(!BuildRaceCourseFromWaypointsXZ(onePt, 1u, false, 1u, 0.0f, "BAD", &dummy),
              "Single waypoint must fail");
    }

    // 2. Point-to-point 4-waypoint course with height callback & tangent verification
    {
        const float pts[4][2] = {
            {0.0f, 0.0f},
            {100.0f, 0.0f},
            {100.0f, 150.0f},
            {200.0f, 150.0f},
        };
        RaceCourse p2p;
        CHECK(BuildRaceCourseFromWaypointsXZ(pts, 4u, false, 1u, 0.0f, "TEST_P2P", &p2p, heightFn, nullptr),
              "BuildRaceCourseFromWaypointsXZ point-to-point failed");
        CHECK(!p2p.isCircuit && p2p.lapCount == 1u && p2p.hasFinishGate && p2p.checkpoints.size() == 2u,
              "P2P course shape mismatch (cp=%zu)", p2p.checkpoints.size());
        CHECK(fabsf(p2p.startPos.y - heightFn(0.0f, 0.0f, nullptr)) < 1e-3f, "startPos height mismatch");
        CHECK(fabsf(p2p.startYawRad - atan2f(100.0f, 0.0f)) < 1e-3f, "startYawRad tangent mismatch");
        CHECK(fabsf(p2p.checkpoints[0].center.x - 100.0f) < 1e-3f &&
                  fabsf(p2p.checkpoints[0].center.z - 0.0f) < 1e-3f &&
                  fabsf(p2p.checkpoints[0].center.y - heightFn(100.0f, 0.0f, nullptr)) < 1e-3f,
              "cp0 position mismatch");
        CHECK(fabsf(p2p.checkpoints[0].headingYawRad - atan2f(0.0f, 150.0f)) < 1e-3f,
              "cp0 tangent mismatch");
        CHECK(fabsf(p2p.finishGate.center.x - 200.0f) < 1e-3f &&
                  fabsf(p2p.finishGate.center.z - 150.0f) < 1e-3f &&
                  fabsf(p2p.finishGate.headingYawRad - atan2f(100.0f, 0.0f)) < 1e-3f,
              "finishGate position/tangent mismatch");
    }

    // 3. Closed-loop 4-waypoint Circuit course (lapCount = 3) + live RaceSession gate crossing
    {
        const float sq[4][2] = {
            {0.0f, 0.0f},
            {0.0f, 100.0f},
            {100.0f, 100.0f},
            {100.0f, 0.0f},
        };
        RaceCourse circ;
        CHECK(BuildRaceCourseFromWaypointsXZ(sq, 4u, true, 3u, 5.0f, "TEST_CIRCUIT", &circ, nullptr, nullptr),
              "BuildRaceCourseFromWaypointsXZ circuit failed");
        CHECK(circ.isCircuit && circ.lapCount == 3u && circ.GatesPerLap() == 4u &&
                  circ.checkpoints.size() == 3u && circ.hasFinishGate,
              "Circuit course metadata mismatch");
        CHECK(fabsf(circ.finishGate.center.x - 0.0f) < 1e-3f && fabsf(circ.finishGate.center.z - 0.0f) < 1e-3f,
              "Circuit finishGate must close back to waypoint 0");
        CHECK(fabsf(circ.finishGate.headingYawRad - atan2f(-100.0f, 0.0f)) < 1e-3f,
              "Circuit finishGate tangent must face from last waypoint into waypoint 0");

        RaceSession sess;
        InitRaceSession(&sess, circ, 0.0f);
        CHECK(StepRaceSession(&sess, circ, {-2.0f, 5.0f, 90.0f}, {10.0f, 5.0f, 102.0f}, 0.0f, 3.0f) == 1u,
              "Custom circuit gate 0 crossing failed");
        CHECK(StepRaceSession(&sess, circ, {90.0f, 5.0f, 102.0f}, {102.0f, 5.0f, 90.0f}, 0.5f * kPi, 3.0f) == 1u,
              "Custom circuit gate 1 crossing failed");
        CHECK(StepRaceSession(&sess, circ, {102.0f, 5.0f, 10.0f}, {90.0f, 5.0f, -2.0f}, kPi, 3.0f) == 1u,
              "Custom circuit gate 2 crossing failed");
        CHECK(StepRaceSession(&sess, circ, {10.0f, 5.0f, 0.0f}, {-10.0f, 5.0f, 0.0f}, -0.5f * kPi, 3.0f) == 1u &&
                  sess.currentLap == 2u,
              "Custom circuit finish line should advance to lap 2");
    }
}

void RunSandStormTests(const std::string& gameDir)
{
    // A storm below a start box, and a node whose text only begins like the word
    WorldScene ws;
    RaceCourseObjects objects;
    objects.volumes.resize(2u);
    objects.volumes[0].linkId = 11u; // the box of the storm: 50 x 6 x 40, 8 beside its node
    objects.volumes[0].box.m[0] = 50.0f, objects.volumes[0].box.m[5] = 6.0f, objects.volumes[0].box.m[10] = 40.0f;
    objects.volumes[0].box.m[14] = 8.0f, objects.volumes[0].box.m[15] = 1.0f;
    objects.volumes[1].linkId = 12u;
    objects.volumes[1].box.m[0] = objects.volumes[1].box.m[5] = objects.volumes[1].box.m[10] = objects.volumes[1].box.m[15] = 1.0f;
    const auto node = [&](uint32_t id, uint32_t parent, uint32_t object, const char* text, float scale, Vec3f at) {
        WorldNode n;
        n.linkId = id, n.parentLinkId = parent, n.objectLinkId = object, n.userDefineLinkId = 100u + id;
        n.worldMatrix = {};
        n.worldMatrix.m[0] = n.worldMatrix.m[5] = n.worldMatrix.m[10] = scale;
        n.worldMatrix.m[12] = at.x, n.worldMatrix.m[13] = at.y, n.worldMatrix.m[14] = at.z, n.worldMatrix.m[15] = 1.0f;
        ws.nodes.push_back(n);
        WorldUserDefine u;
        u.linkId = 100u + id, u.text = text;
        ws.userDefines.push_back(u);
    };
    node(1u, 0u, 12u, "CONDITION_OBJECT SONS\n\rDEFAULTHIDE\n\rSTARTFX", 100.0f, {0.0f, 0.0f, 0.0f});
    node(2u, 1u, 0u, "TIME 60", 1.0f, {0.0f, 0.0f, 0.0f});
    node(3u, 2u, 11u, "SAND", 20.0f, {1000.0f, 0.0f, 500.0f});
    node(4u, 1u, 11u, "SANDDUNES", 20.0f, {0.0f, 0.0f, 0.0f});
    std::vector<SandStormPlace> places;
    CHECK(ExtractSandStormPlaces(ws, objects, &places) == 1u && places[0].hasStartBox, "one storm with its start box");
    CHECK(std::fabs(places[0].halfX - 400.0f) < .01f && std::fabs(places[0].halfZ - 320.0f) < .01f &&
              std::fabs(places[0].centre.z - 660.0f) < .01f, "size and middle come from the box in its node");
    CHECK(PointInPlacedBox(places[0].startBox, {49.0f, 0.0f, -49.0f}) && !PointInPlacedBox(places[0].startBox, {51.0f, 0.0f, 0.0f}),
          "start box is 100 m wide");

    namespace ss = sandstorm;
    std::vector<ss::Vertex> wall(ss::kVertices);
    std::vector<uint16_t> index(ss::kIndices);
    float foot[ss::kColumns];
    std::fill(foot, foot + ss::kColumns, 30.0f);
    ss::BuildWall(400.0f, 320.0f, foot, {.4f, .3f, .2f}, 30.0f, wall.data());
    ss::BuildIndices(index.data());
    CHECK(wall[0].pos[1] == -20.0f && std::fabs(wall[ss::kRows - 1u].pos[1] - 160.0f) < .01f, "from 20 m in the ground to 160 m");
    bool closed = true, unit = true, outwards = true;
    for (uint32_t r = 0u; r < ss::kRows; ++r)
        closed = closed && wall[r].pos[0] == wall[ss::kVertices - ss::kRows + r].pos[0];
    for (const ss::Vertex& v : wall)
    {
        const auto length = [](const float* a) { return std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]); };
        unit = unit && std::fabs(length(v.tangentV) - 1.0f) < 1e-3f && std::fabs(length(v.normalU) - 1.0f) < 1e-3f;
        outwards = outwards && v.normalU[0] * v.pos[0] + v.normalU[2] * v.pos[2] > 0.0f;
    }
    CHECK(closed && unit && outwards, "closed ring, normals outwards");
    CHECK(*std::max_element(index.begin(), index.end()) == ss::kVertices - 1u, "indices reach the last vertex");
    CHECK(ss::DistanceToWall(400.0f, 320.0f, 0.0f, 0.0f) == 0.0f, "inside is no distance");
    CHECK(std::fabs(ss::DistanceToWall(400.0f, 400.0f, 1000.0f, 0.0f) - (1000.0f - 400.0f * 1.41421f * 1.14266f)) < 2.0f, "outside");
    CHECK(ss::WallAlpha(5.0f) == 0.0f && ss::WallAlpha(55.0f) == .5f && ss::WallAlpha(2000.0f) == 1.0f, "fades from 100 m to 10 m");
    CHECK(ss::FadeIn(0.0f) == 0.0f && ss::FadeIn(1.0f) == .5f && ss::FadeIn(60.0f) == 1.0f, "comes up in two seconds");
    CHECK(ss::StormAmount(250.0f) == 0.0f && ss::StormAmount(135.0f) == .5f && ss::StormAmount(0.0f) == 1.0f, "from 250 m, all at 20 m");
    CHECK(ss::RootFogAmount(0.0f) == 0.0f && std::fabs(ss::RootFogAmount(1.0f) - 1.0f) < 1e-5f, "no fog outside, full fog inside");
    const auto thick = [](float a) { return .7f + 500.0f * std::sqrt(ss::RootFogAmount(a)); };
    CHECK(std::fabs(thick(.4f) / thick(.2f) - thick(.8f) / thick(.6f)) < .01f, "thicker by the same factor every metre");

    if (gameDir.empty())
        return;
    WorldScene race;
    RaceCourseObjects raceObjects;
    CHECK(LoadCourseSceneFromDpcFile((gameDir + "/WORLD/USA1_CR54_9F099175.DPC").c_str(), &race, &raceObjects) &&
              ExtractSandStormPlaces(race, raceObjects, &places) == 4u, "CR54 holds four storms");
    for (const SandStormPlace& p : places)
    {
        CHECK(p.hasStartBox && p.halfX > 350.0f && p.halfX < 550.0f, "each with a start box");
        printf("[race_rtc_test] storm at %.0f %.0f, half %.0f x %.0f, starts at %.0f %.0f (%.0f m wide)\n", static_cast<double>(p.centre.x),
               static_cast<double>(p.centre.z), static_cast<double>(p.halfX), static_cast<double>(p.halfZ), static_cast<double>(p.startBox.m[12]),
               static_cast<double>(p.startBox.m[14]), static_cast<double>(std::hypot(p.startBox.m[0], p.startBox.m[2])));
    }
}

// The body of the only Animation_Z of an archive
std::vector<uint8_t> AnimationBody(const std::string& path)
{
    std::vector<uint8_t> file;
    if (FILE* f = fopen(path.c_str(), "rb"))
    {
        uint8_t part[65536];
        for (size_t n; (n = fread(part, 1u, sizeof(part), f)) != 0u;)
            file.insert(file.end(), part, part + n);
        fclose(f);
    }
    const auto at = [&file](size_t offset) {
        uint32_t v = 0u;
        if (offset + 4u <= file.size())
            memcpy(&v, &file[offset], 4u);
        return v;
    };
    size_t block = 0x800u;
    for (uint32_t b = 0u; b < std::min(at(0x104u), 64u); ++b)
    {
        size_t object = block;
        for (uint32_t i = 0u; i < at(0x120u + b * 24u) && object + 24u <= file.size(); ++i)
        {
            const uint32_t header = at(object + 4u), size = at(object + 8u), packed = at(object + 12u);
            const size_t data = object + 24u + header;
            if (at(object + 16u) == kClassCrcAnimationZ && data + (packed ? packed : size) <= file.size())
            {
                std::vector<uint8_t> body(size);
                if (packed)
                    dpc::UnpackDecodeRS(&file[data], packed, body.data(), size);
                else
                    memcpy(body.data(), &file[data], size);
                return body;
            }
            object += 24u + at(object);
        }
        block += at(0x124u + b * 24u);
    }
    return {};
}

// The swing of the ropes: none while they hold the vehicle, up to 0.4 m to the side after that.
void RunFlightSwingTest(const std::string& gameDir)
{
    const std::string path = gameDir + "/RTC/TELEPORT_HELICO.DPC";
    static DpcScene scene;
    FlightRopes ropes;
    CHECK(LoadDpcSceneFromFile(path.c_str(), &scene) && LoadFlightRopes(path.c_str(), scene, &ropes), "ropes of the flight");
    CHECK(ropes.rig.clip.tracks.size() <= 23u, "%zu tracks kept", ropes.rig.clip.tracks.size());
    const Vec3f rest[4] = {{0.44f, -1.68f, 0.13f}, {0.44f, -1.68f, -0.56f}, {-0.47f, -1.68f, 0.13f}, {-0.47f, -1.68f, -0.56f}};
    float most = 0.0f;
    for (float time = 0.0f; time < 16.6f; time += 0.1f)
    {
        Vec3f swing[4];
        FlightRopeSwing(ropes, time, rest, swing);
        for (const Vec3f& s : swing)
        {
            const float moved = 3.0f * std::sqrt(s.x * s.x + s.y * s.y + s.z * s.z); // in the world
            CHECK(moved < 1.5f && (time > 11.0f || moved < 0.05f), "rope moved %.2f m at %.1f s", static_cast<double>(moved),
                  static_cast<double>(time));
            most = std::max(most, moved);
        }
    }
    printf("ropes swing by up to %.2f m\n", static_cast<double>(most));
    CHECK(most > 0.3f, "the ropes do not swing");
}

// The rotors against the file's clip
void RunFlightRotorTest(const std::string& gameDir)
{
    const std::vector<uint8_t> body = AnimationBody(gameDir + "/RTC/TELEPORT_HELICO.DPC");
    WorldClip clip;
    CHECK(ParseWorldClip(body.data(), body.size(), &clip), "clip of the helicopter");
    for (int rotor = 0; rotor < 2; ++rotor)
    {
        const FlightRotor& r = kFlightRotors[rotor];
        const auto track = std::find_if(clip.tracks.begin(), clip.tracks.end(), [&](const WorldClip::Track& t) { return t.boneCrc == r.bone; });
        CHECK(track != clip.tracks.end() && track->angles.count == 2u && track->move.count == 1u, "rotor %d turns", rotor);
        if (track == clip.tracks.end() || track->angles.count != 2u)
            continue;
        const WorldClip::CurveKey &from = clip.angles[track->angles.start], &to = clip.angles[track->angles.start + 1u];
        CHECK(fabsf((to.value.y - from.value.y) / (to.time - from.time) - r.radPerSec) < 0.01f && fabsf(from.out.y - to.value.y) < 0.1f,
              "rotor %d turns evenly", rotor);
        const Vec3f axle = clip.moves[track->move.start].value;
        CHECK(axle.x == 0.0f && fabsf(axle.z - r.axleZ) < 0.001f, "rotor %d at %.3f", rotor, static_cast<double>(axle.z));

        Mat4 helicopter = {};
        helicopter.m[0] = helicopter.m[5] = helicopter.m[10] = 3.0f;
        helicopter.m[13] = 20.0f;
        helicopter.m[15] = 1.0f;
        const float quarter = 1.5707963f / fabsf(r.radPerSec);
        const Mat4 m = FlightRotorMatrix(rotor, quarter, helicopter);
        const auto put = [&m](float x, float z) { return Vec3f{x * m.m[0] + z * m.m[8] + m.m[12], m.m[13], x * m.m[2] + z * m.m[10] + m.m[14]}; };
        const Vec3f middle = put(0.0f, r.axleZ), tip = put(0.0f, r.axleZ + 1.0f);
        CHECK(fabsf(middle.x) < 0.001f && fabsf(middle.z - 3.0f * r.axleZ) < 0.001f && middle.y == 20.0f, "the axle stays");
        CHECK(fabsf(tip.x - (r.radPerSec > 0.0f ? 3.0f : -3.0f)) < 0.01f && fabsf(tip.z - middle.z) < 0.01f, "a quarter turn");
    }
}

} // namespace

int main()
{
    RunSyntheticMathAndParserTests();
    RunSyntheticRoadRaceSimulationTest();
    RunNavigatorObjectiveTests();
    RunSyntheticRtcParseAndCameraCutTest();

    const std::string gameDir = FindRetailGameDir();
    RunSandStormTests(gameDir);
    RunStageE8bChallengeModeTests(gameDir);
    RunStageR1dGpsAndRtcPlayerTests(gameDir);
    RunFlightRopeTest();
    CHECK(FlightBeamsShown(5.0f) && FlightBeamsShown(6.2f) && !FlightBeamsShown(6.4f) && !FlightBeamsShown(12.0f) &&
              !FlightBeamsShown(17.6f) && FlightBeamsShown(17.8f) && FlightBeamsShown(23.0f),
          "beams of the flight");
    RunStageR2bCustomWaypointsTest();
    if (!gameDir.empty())
    {
        RunLiveRetailTests(gameDir);
        RunFlightRotorTest(gameDir);
        RunFlightSwingTest(gameDir);
    }
    else
        printf("[race_rtc_test] Retail game dir not found; skipped live archive checks.\n");

    printf("[race_rtc_test] Completed %d checks with %d failures.\n", g_checks, g_failures);
    return (g_failures == 0) ? 0 : 1;
}
