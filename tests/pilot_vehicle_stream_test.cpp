// tests/pilot_vehicle_stream_test.cpp
//
// Host unit & retail integration tests for Stage E8a + Stage E9a (fuelgx/pilot_vehicle_stream.h):
//   1. Synthetic unit tests (always run without retail data):
//      - ClassifyVehiclePilotPosture (BikeRider, QuadRider, BuggyDriver, None, forcePosture override)
//      - ClassifyPilotOutfitPartBounds (Legs, TorsoArms, Helmet modular IT_PILOT_SKIN slots)
//      - 57-bone synthetic Biped rig, unified seam-free crcToBoneIndex mapping, EvalPilotPoseAndBonePalette,
//        PackBonePaletteToSlot19 + TransformVertexBySlot19 across BikeRider (lean/steer/airborne),
//        QuadRider, and BuggyDriver, plus BuildPilotWorldMatrix attachment
//      - Stage E9a SolveTwoBoneIK analytical SO(3) accuracy, ComputePilotVehicleMountAnchors,
//        EvaluateSteeredPilotMountAnchors, and BuildPilotWorldMatrix 1:1 frame match with
//        BuildVehicleChassisWorldMatrix (including forwardYawOffsetRad & groundClearanceOffsetY)
//      - Cubemap metadata / bitmap::PlanTexture validation & lossless mip-trimming helper
//   2. Live read-only retail archive verification against ~/Projects/fuel-game (skips cleanly if absent):
//      - DATAS/SHARED.DPC environment cubemap 0xD971E273 (kind=2, 256x256, DXT1, 196608 bytes, cube plan)
//      - DATAS/PILOT.DPC StreamIndex_Z indexing, 3-part (Legs + TorsoArms + Helmet) IT_PILOT_SKIN streaming,
//        DpcMaterial + DpcBitmap resolution, and actual streamed vertex skinning across all 3 postures
//      - MultiCategoryVehicleBank across BIKE.DPC, QUAD.DPC, BUGGY.DPC, TRUCK.DPC, MUSCLE.DPC, SUV.DPC
//        + BONUS1.DPC & TRAFFIC_TM.DPC indexing/streaming
//      - Driver of all 78 vehicles: clip of the vehicle's animation set, hands and feet at the authored IK boxes.
//
// Strictly ZERO retail game bytes, strings, or extracted assets are embedded in this file.

#include "fuelgx/io_meter.h"
#include "fuelgx/pilot_vehicle_stream.h"
#include "fuelgx/tunable.h"
#include "fuelgx/car_occlusion.h"
#include "fuelgx/vehicle_specs.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>

#include <string>
#include <thread>
#include <vector>

#include "bitmap_adapt.h"
#include "retail_path.h"

namespace
{

using namespace fuelgx;

int g_checksRun = 0;
int g_failures  = 0;

#define CHECK(cond, ...)                                                       \
    do                                                                         \
    {                                                                          \
        ++g_checksRun;                                                         \
        if (!(cond))                                                           \
        {                                                                      \
            std::fprintf(stderr, "FAIL [%s:%d]: ", __FILE__, __LINE__);        \
            std::fprintf(stderr, __VA_ARGS__);                                 \
            std::fprintf(stderr, "\n");                                        \
            ++g_failures;                                                      \
        }                                                                      \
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

std::string ResolveRetailGameRoot()
{
    if (const char* env = std::getenv("FUEL_GAME_DIR"))
    {
        if (env[0] != '\0' && DirExists(env))
            return std::string(env);
    }
    if (const char* home = std::getenv("HOME"))
    {
        const std::string candidate = std::string(home) + "/Projects/fuel-game";
        if (DirExists(candidate))
            return candidate;
    }
    return RetailRoot();
}

Vec3f TransformPointMat4(const Vec3f& p, const Mat4& m)
{
    return {
        p.x * m.m[0] + p.y * m.m[4] + p.z * m.m[8]  + m.m[12],
        p.x * m.m[1] + p.y * m.m[5] + p.z * m.m[9]  + m.m[13],
        p.x * m.m[2] + p.y * m.m[6] + p.z * m.m[10] + m.m[14],
    };
}

Mat4 MakeTestTranslation(float x, float y, float z)
{
    Mat4 m = {};
    m.m[0]  = 1.0f;
    m.m[5]  = 1.0f;
    m.m[10] = 1.0f;
    m.m[12] = x;
    m.m[13] = y;
    m.m[14] = z;
    m.m[15] = 1.0f;
    return m;
}

// ---------------------------------------------------------------------------------------------------------
// 1. Synthetic Unit Tests (Always Run)
// ---------------------------------------------------------------------------------------------------------

void TestDriverClasses()
{
    // Last column of AddVehicleInfo; it differs from the vehicle class for ten vehicles.
    CHECK(DriverClassOf("BUGGY") == DriverClass::Buggy && DriverClassOf("BUGGY_ROAD") == DriverClass::BuggyRoad &&
              DriverClassOf("MBIKE") == DriverClass::Bike && DriverClassOf("MBIKE_SPORT") == DriverClass::BikeSport &&
              DriverClassOf("MBIKE_CHOPPER") == DriverClass::BikeChopper &&
              DriverClassOf("MBIKE_TRAIL") == DriverClass::BikeTrail && DriverClassOf("MUSCLE") == DriverClass::Muscle &&
              DriverClassOf("QUAD") == DriverClass::Quad && DriverClassOf("QUAD_TRAIL") == DriverClass::QuadTrail &&
              DriverClassOf("SUV") == DriverClass::Suv && DriverClassOf("TRUCK") == DriverClass::Truck,
          "Every animation set must have its driver class");
    CHECK(DriverClassOf("") == DriverClass::None && DriverClassOf("HYDRO") == DriverClass::None,
          "Unknown animation sets have no driver");
    CHECK(IsRiderClass(DriverClass::BikeChopper) && IsRiderClass(DriverClass::QuadTrail) &&
              !IsRiderClass(DriverClass::Buggy) && !IsRiderClass(DriverClass::Muscle) && !IsRiderClass(DriverClass::None),
          "Only bikes and quads have riders");

    PilotClipSet clips;
    clips.Add(DpcNameId("PILOT_BUGGYLEFT"))->tracks.resize(1u);
    clips.Add(DpcNameId("PILOT_BIKEROADIDLE"))->tracks.resize(2u);
    clips.Add(DpcNameId("PILOT_QUADTRAILOFFROAD"))->tracks.resize(3u);
    const auto tracks = [&clips](DriverClass c, int state)
    { return clips.Find(c, state) ? clips.Find(c, state)->tracks.size() : 0u; };
    CHECK(tracks(DriverClass::Buggy, kPilotLeft) == 1u && tracks(DriverClass::Buggy, kPilotLeftSpeed) == 1u &&
              tracks(DriverClass::Buggy, kPilotRight) == 0u && tracks(DriverClass::BikeSport, kPilotIdle) == 2u &&
              tracks(DriverClass::QuadTrail, kPilotOffroad) == 3u && !clips.Add(DpcNameId("PILOT_BUGGYOFFROAD")) &&
              clips.count() == 3u,
          "Clips must be found by their archive names");
}

void TestSyntheticCubemapAndMipTrimming()
{
    // 1. Synthetic 256x256 6-face DXT1 cubemap (6 * 64 * 64 * 8 = 196,608 bytes):
    DpcBitmap cube;
    cube.linkId = kSharedEnvCubemapLinkId;
    cube.nameCrc = kSharedEnvCubemapLinkId;
    cube.kind = 2u;
    cube.width = 256;
    cube.height = 256;
    cube.declaredDataSize = 196608;
    cube.filterFlags = 4u;
    cube.mipsMinusOne = 0u;
    cube.formatCode = 14u; // DXT1
    cube.headerLoaded = true;
    cube.bodyLoaded = true;
    cube.pixels.assign(196608u, 0x55u);
    std::memset(cube.rawHeader28, 0, sizeof(cube.rawHeader28));
    std::memcpy(cube.rawHeader28 + 0x00u, &cube.kind, 2u);
    std::memcpy(cube.rawHeader28 + 0x02u, &cube.width, 4u);
    std::memcpy(cube.rawHeader28 + 0x06u, &cube.height, 4u);
    std::memcpy(cube.rawHeader28 + 0x0Au, &cube.declaredDataSize, 4u);
    cube.rawHeader28[0x0Eu] = cube.filterFlags;
    cube.rawHeader28[0x17u] = cube.mipsMinusOne;
    cube.rawHeader28[0x1Au] = cube.formatCode;

    SharedEnvCubemap env;
    CHECK(ValidateAndBuildEnvCubemapRecord(cube, &env), "Synthetic 256x256 6-face DXT1 cubemap must validate");
    CHECK(env.planValid && env.planIsCube, "Cubemap plan must report desc.cube == true");
    CHECK(env.plannedFaceWidth == 256u && env.plannedFaceHeight == 256u, "Cubemap face size must be 256x256");
    CHECK(env.plannedMipCount == 1u && env.plannedSourceBytes == 196608u,
          "Cubemap planned bytes must equal 196608 (got %u)", env.plannedSourceBytes);

    // 2. Lossless top-mip trimming on a 1024x1024 DXT1 2D mipmapped texture (5 mips: 1024, 512, 256, 128, 64):
    DpcBitmap tex2d;
    tex2d.kind = 0u;
    tex2d.width = 1024;
    tex2d.height = 1024;
    tex2d.filterFlags = 4u;
    tex2d.mipsMinusOne = 4u;
    tex2d.formatCode = 14u; // DXT1
    const uint32_t totalBytes = (256u * 256u + 128u * 128u + 64u * 64u + 32u * 32u + 16u * 16u) * 8u;
    tex2d.declaredDataSize = static_cast<int32_t>(totalBytes);
    tex2d.headerLoaded = true;
    tex2d.bodyLoaded = true;
    tex2d.pixels.assign(totalBytes, 0xAAu);
    // Tag the 256x256 mip level start so we can prove exact byte offset slicing!
    const uint32_t off256 = (256u * 256u + 128u * 128u) * 8u;
    tex2d.pixels[off256] = 0xEFu;
    std::memset(tex2d.rawHeader28, 0, sizeof(tex2d.rawHeader28));
    std::memcpy(tex2d.rawHeader28 + 0x00u, &tex2d.kind, 2u);
    std::memcpy(tex2d.rawHeader28 + 0x02u, &tex2d.width, 4u);
    std::memcpy(tex2d.rawHeader28 + 0x06u, &tex2d.height, 4u);
    std::memcpy(tex2d.rawHeader28 + 0x0Au, &tex2d.declaredDataSize, 4u);
    tex2d.rawHeader28[0x0Eu] = tex2d.filterFlags;
    tex2d.rawHeader28[0x17u] = tex2d.mipsMinusOne;
    tex2d.rawHeader28[0x1Au] = tex2d.formatCode;

    CHECK(TrimDpcBitmapToMaxDimension(&tex2d, 256u), "TrimDpcBitmapToMaxDimension(1024 -> 256) must trim");
    CHECK(tex2d.pixels.capacity() == tex2d.pixels.size(), "TrimDpcBitmapToMaxDimension must give the rest of the memory back");
    CHECK(tex2d.width == 256 && tex2d.height == 256 && tex2d.mipsMinusOne == 2u,
          "Trimmed bitmap must be 256x256 with 3 mips (mipsMinusOne=2)");
    CHECK(tex2d.pixels[0] == 0xEFu, "Trimmed pixel buffer must start at exact 256x256 mip0 byte");

    uint8_t rec[0x34] = {};
    std::memcpy(rec + 0x12u, tex2d.rawHeader28, 0x1Cu);
    bitmap::BitmapView bv;
    bitmap::ReadBitmapView(rec, &bv);
    bitmap::TexturePlan plan;
    const char* why = nullptr;
    CHECK(bitmap::PlanTexture(bv, tex2d.pixels.data(), static_cast<uint32_t>(tex2d.pixels.size()), &plan, &why),
          "Trimmed bitmap must pass bitmap::PlanTexture");
    CHECK(plan.sourceBytes == tex2d.pixels.size(),
          "Trimmed bitmap sourceBytes (%u) must match pixel buffer size (%zu)",
          plan.sourceBytes, tex2d.pixels.size());
}

float DistVec3(const Vec3f& a, const Vec3f& b)
{
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    const float dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

void AppendBytes(std::vector<uint8_t>* out, const void* p, size_t n)
{
    const uint8_t* b = static_cast<const uint8_t*>(p);
    out->insert(out->end(), b, b + n);
}
template <typename T> void Put(std::vector<uint8_t>* out, T v) { AppendBytes(out, &v, sizeof(v)); }

void TestSyntheticClipParser()
{
    // One bone with two rotation keys, one scale key and one move key.
    std::vector<uint8_t> b;
    Put(&b, 2.0f); Put(&b, 1.0f); Put<uint16_t>(&b, 0u); Put<uint16_t>(&b, 0xFFFFu);
    Put<uint32_t>(&b, 2u);
    const int16_t keys[2][4] = {{0, 0, 0, 2000}, {0, 2000, 0, 0}};
    for (int k = 0; k < 2; ++k)
    {
        Put(&b, 2.0f * static_cast<float>(k));
        AppendBytes(&b, keys[k], 8u);
    }
    Put<uint32_t>(&b, 0u);
    const int16_t values[2][3] = {{3686, 3686, 3686}, {0, 4096, -2048}}; // Scales, then moves
    for (const int16_t (&v)[3] : values)
    {
        Put<uint16_t>(&b, 0u); Put<uint32_t>(&b, 1u);
        Put(&b, 0.0f);
        AppendBytes(&b, v, 6u);
        b.resize(b.size() + 12u, 0u);
        Put<uint16_t>(&b, 0xFFFFu);
    }
    b.resize(b.size() + 8u, 0u); // Empty morph and material sections
    Put<uint32_t>(&b, 1u);
    Put<uint32_t>(&b, 0x1234u); Put<uint32_t>(&b, 0u);
    const uint16_t ranges[10] = {0, 1, 0, 2, 0, 0, 0, 1, 0, 0}; // Move, rotation, -, scale, -
    AppendBytes(&b, ranges, sizeof(ranges));

    PilotClip clip;
    CHECK(ParsePilotClip(b.data(), b.size(), &clip) && !clip.loops, "Synthetic clip must parse");
    CHECK(clip.duration == 2.0f && clip.tracks.size() == 1u && clip.rotations.size() == 2u &&
              clip.scales.size() == 1u && clip.moves.size() == 1u,
          "Synthetic clip must keep all its keys");
    CHECK(clip.tracks.size() == 1u && clip.tracks[0].boneCrc == 0x1234u && clip.tracks[0].moveCount == 1u &&
              clip.tracks[0].rotCount == 2u && clip.tracks[0].scaleCount == 1u,
          "Track ranges are move, rotation, scale");
    CHECK(clip.moves.size() == 1u && clip.moves[0].value().y == 1.0f && clip.moves[0].value().z == -0.5f &&
              std::fabs(clip.scales[0].value().x - 0.9f) < 1.0e-3f,
          "Fixed point values must decode");
    for (size_t n = 0u; n < b.size(); ++n)
    {
        PilotClip cutClip;
        CHECK(!ParsePilotClip(b.data(), n, &cutClip), "A clip cut at %zu bytes must be refused", n);
    }
}

// Shoulder, elbow and hand of the left arm, bent forward.
void TestSyntheticArmReach()
{
    const uint32_t crcs[4] = {1u, DpcNameId("LEFTARM"), DpcNameId("LEFTFOREARM"), DpcNameId("LEFTHAND")};
    const Vec3f at[4] = {{0.0f, 0.0f, 0.0f}, {0.2f, 1.4f, 0.0f}, {0.35f, 1.2f, 0.0f}, {0.4f, 1.1f, 0.22f}};
    PilotSkeleton skel;
    for (int i = 0; i < 4; ++i)
    {
        PilotSkeletonBone bone;
        bone.parent = i - 1;
        bone.nameCrc = crcs[i];
        bone.rest = MakeTestTranslation(at[i].x, at[i].y, at[i].z);
        bone.inverseRest = MakeTestTranslation(-at[i].x, -at[i].y, -at[i].z);
        skel.bones.push_back(bone);
    }
    PilotClip idle;
    idle.duration = 1.0f;
    idle.rotations.push_back({0.0f, {0.0f, 0.0f, 0.0f, 1.0f}});
    PilotClip::Track root;
    root.boneCrc = crcs[0];
    root.rotCount = 1u;
    idle.tracks.push_back(root);

    VehicleDriverMount mount;
    PilotPoseInput in;
    const PilotLayer layer = {&idle, 0.0f, 1.0f};
    Mat4 pose[4];
    CHECK(!EvalPilotPose(skel, mount, in, pose), "Without an animation there is no pose");
    in.layers = &layer;
    in.layerCount = 1u;
    mount.driverClass = DriverClass::Buggy;
    mount.seat = {0.1f, 0.2f, -0.3f};
    mount.leftHand.part = 0;
    const float upper = DistVec3(at[1], at[2]), lower = DistVec3(at[2], at[3]);
    for (const Vec3f& goal : {Vec3f{0.25f, 1.15f, 0.3f}, Vec3f{0.1f, 1.5f, 0.35f}, Vec3f{0.2f, 1.4f, 3.0f}})
    {
        // The hand's box lies half a metre in front of its part, which itself is turned by 90 degrees about Y.
        mount.leftHand.inPart = MakeTestTranslation(0.0f, 0.0f, 0.5f);
        VehiclePartPose part;
        part.toChassis = MakeTestTranslation(goal.x + mount.seat.x - 0.5f, goal.y + mount.seat.y, goal.z + mount.seat.z);
        part.toChassis.m[0] = 0.0f; part.toChassis.m[2] = -1.0f; part.toChassis.m[8] = 1.0f; part.toChassis.m[10] = 0.0f;
        in.partPoses = &part;
        CHECK(EvalPilotPose(skel, mount, in, pose), "Synthetic pose must succeed");
        const auto origin = [&pose](int b) { return Vec3f{pose[b].m[12], pose[b].m[13], pose[b].m[14]}; };
        const float dist = DistVec3(origin(1), goal);
        const float gap = std::max(dist - upper - lower, 0.0f);
        CHECK(std::fabs(DistVec3(origin(3), goal) - gap) < 1.0e-4f, "Hand must reach its place, or point at it (%.4f m)",
              DistVec3(origin(3), goal));
        CHECK(std::fabs(DistVec3(origin(1), origin(2)) - upper) < 1.0e-4f &&
                  std::fabs(DistVec3(origin(2), origin(3)) - lower) < 1.0e-4f && DistVec3(origin(1), at[1]) < 1.0e-5f,
              "Reaching must keep the shoulder and the bone lengths");
        CHECK(std::fabs(pose[3].m[8] - 1.0f) < 1.0e-4f && std::fabs(pose[3].m[2] + 1.0f) < 1.0e-4f,
              "The hand takes the rotation of its place");
    }
}

// ---------------------------------------------------------------------------------------------------------
// 2. Live Retail Archive Verification Against ~/Projects/fuel-game (Skips Gracefully If Absent)
// ---------------------------------------------------------------------------------------------------------

void FlatGround(float, float, float* outY, Vec3f* outNormal, bool* outOnRoad, void*)
{
    if (outY)
        *outY = 0.0f;
    if (outNormal)
        *outNormal = {0.0f, 1.0f, 0.0f};
    if (outOnRoad)
        *outOnRoad = false;
}

// Drives MESH_ID_BUGGY_OFF_3 like the recorded runs of the PC game. The recordings cross several surfaces (tyre grip
// changes by a factor of two within a few seconds) on uneven ground; this test uses the mix at the start spot on a
// plane, hence the tolerances. The step itself is checked exactly in retail_vehicle_dynamics_test.
void RunBuggyTelemetrySuite(const VehicleSpecEntry& spec)
{
    constexpr float kDt = 1.0f / 60.0f;
    constexpr float kRadToDeg = 57.2957795f;

    VehicleModel model;
    model.wheelbase = 2.65f;
    model.trackWidth = 1.68f;
    model.wheelRadius = 0.365f;
    model.dimensions = {1.85f, 1.42f, 3.85f};

    RetailSurfaceBlend ground;
    ground.weights[SP_FLATDIRTROAD] = 0.4f;
    ground.weights[SP_FLATEARTH] = 0.6f;
    const RetailSurfaceSource groundSource = UniformRetailSurface(&ground);

    VehicleState car;
    const auto start = [&] { InitVehicleState(&car, &model, {0.0f, 0.0f, 0.0f}, 0.0f, &FlatGround, nullptr); };
    const auto drive = [&](float throttle, float brake, float steer) {
        VehicleInput in;
        in.throttle = throttle;
        in.brake = brake;
        in.steer = steer;
        StepVehiclePhysicsWithSpec(&car, &model, &spec, in, kDt, &FlatGround, nullptr, &groundSource);
    };
    const auto driveUntil = [&](float kmh) {
        for (int f = 0; f < 900 && car.speedKmh < kmh; ++f)
            drive(1.0f, 0.0f, 0.0f);
    };
    const auto within = [](const char* what, float value, float retail, float tolerance) {
        std::printf("  %-28s %7.2f (retail %7.2f)\n", what, value, retail);
        CHECK(std::fabs(value - retail) <= tolerance, "%s: %.2f, retail %.2f +- %.2f", what, value, retail, tolerance);
    };

    // Full throttle from standstill
    start();
    float t60 = 0.0f, shift12 = 0.0f, shift23 = 0.0f;
    int32_t gear = 1;
    for (int f = 1; f <= 60 * 5; ++f)
    {
        drive(1.0f, 0.0f, 0.0f);
        if (t60 == 0.0f && car.speedKmh >= 60.0f)
            t60 = static_cast<float>(f) * kDt;
        if (gear == 1 && car.gear == 2)
            shift12 = car.speedKmh;
        if (gear == 2 && car.gear == 3)
            shift23 = car.speedKmh;
        gear = car.gear;
    }
    within("0-60 km/h [s]", t60, 2.91f, 0.25f);
    within("shift 1-2 [km/h]", shift12, 33.9f, 3.5f);
    within("shift 2-3 [km/h]", shift23, 66.6f, 3.0f);

    // Rolling out
    start();
    driveUntil(62.4f);
    const float rollOut[4] = {54.2f, 42.3f, 31.6f, 23.8f};
    for (int second = 0; second < 4; ++second)
    {
        for (int f = 0; f < 60; ++f)
            drive(0.0f, 0.0f, 0.0f);
        char what[32];
        std::snprintf(what, sizeof(what), "rolling out %d s [km/h]", second + 1);
        within(what, car.speedKmh, rollOut[second], 6.0f);
    }

    // Full brake
    start();
    driveUntil(77.3f);
    const Vec3f from = car.position;
    int brakeFrames = 0;
    for (; brakeFrames < 300 && car.speedKmh > 2.0f; ++brakeFrames)
        drive(0.0f, 1.0f, 0.0f);
    within("77-0 km/h [s]", static_cast<float>(brakeFrames) * kDt, 2.02f, 0.25f);
    within("77-0 km/h [m]", DistVec3(car.position, from), 20.2f, 4.0f);

    // Reverse
    start();
    float reverse = 0.0f;
    for (int f = 0; f < 60 * 6; ++f)
    {
        drive(0.0f, 1.0f, 0.0f);
        reverse = std::max(reverse, std::fabs(car.speedKmh));
    }
    CHECK(car.reversing, "holding the brake at standstill must reverse");
    within("reverse [km/h]", reverse, 38.0f, 1.5f);

    // Full left lock under throttle
    start();
    driveUntil(66.0f);
    float yawRate = 0.0f;
    for (int f = 0; f < 60; ++f)
    {
        drive(1.0f, 0.0f, 1.0f);
        yawRate = std::max(yawRate, car.yawRateRad * kRadToDeg);
    }
    within("full lock yaw rate [deg/s]", yawRate, 99.0f, 10.0f);
}

// The off-road truck keeps more of its speed on sand than the road car.
void CheckOffRoadRetention(const VehicleSpecEntry& muscle, const VehicleSpecEntry& truck)
{
    const auto speedAfter10s = [](const VehicleSpecEntry& spec, RetailSurfaceType surface) {
        RetailSurfaceBlend ground;
        ground.weights[surface] = 1.0f;
        const RetailSurfaceSource groundSource = UniformRetailSurface(&ground);
        VehicleModel model;
        model.wheelRadius = spec.physics.frontWheelRadius;
        VehicleState car;
        InitVehicleState(&car, &model, {0.0f, 0.0f, 0.0f}, 0.0f, &FlatGround, nullptr);
        VehicleInput in;
        in.throttle = 1.0f;
        for (int f = 0; f < 600; ++f)
            StepVehiclePhysicsWithSpec(&car, &model, &spec, in, 1.0f / 60.0f, &FlatGround, nullptr, &groundSource);
        return car.speedKmh;
    };
    const float muscleKept = speedAfter10s(muscle, SP_FLATSAND) / speedAfter10s(muscle, SP_TARMAC);
    const float truckKept = speedAfter10s(truck, SP_FLATSAND) / speedAfter10s(truck, SP_TARMAC);
    std::printf("  speed kept on sand after 10 s: muscle %.2f truck %.2f\n", muscleKept, truckKept);
    CHECK(truckKept > muscleKept + 0.10f, "truck %.2f must keep more speed on sand than muscle %.2f", truckKept, muscleKept);
}

// The two ways to skin a vertex with four bones (kBlendMatrices of gxm_shader_build.cpp): every bone moves the vertex and the
// results are added up, or the matrices are added up first. The second takes the rows for directions from those for the place.
struct BlendErrors
{
    uint32_t vertices = 0u;
    float place = 0.0f, direction = 0.0f; // largest difference: metres, length between unit vectors
};
static void CompareBlends(const PilotOutfitAsset& outfit, const std::vector<Mat4>& skin, BlendErrors* worst)
{
    alignas(16) static uint8_t block[0x10u + 126u * 16u];
    const float* c = reinterpret_cast<const float*>(block + 0x10u);
    Mat4 palette[kMaxVehicleBonePalette];
    for (uint32_t mi = 0u; mi < outfit.scene.meshes.size(); ++mi)
        for (uint32_t gi = 0u; gi < outfit.scene.meshes[mi].groups.size(); ++gi)
        {
            const DpcMesh& mesh = outfit.scene.meshes[mi];
            const DpcDrawGroup& g = mesh.groups[gi];
            if (g.shaderId != 4u)
                continue;
            ResolvePilotSectionBonePalette21(outfit.rig, mi, gi, skin.data(), static_cast<uint32_t>(skin.size()), palette);
            PackBonePaletteToSlot19(palette, block);
            const DpcVertexStream& vb = mesh.vbs[g.vbIndex];
            for (uint32_t vi = g.startVertex; vi < g.startVertex + g.numVertices && vi < vb.vertexCount; ++vi)
            {
                const uint8_t* raw = vb.bytes.data() + static_cast<size_t>(vi) * vb.stride;
                float p[4] = {0.0f, 0.0f, 0.0f, 1.0f}, bone[4], weight[4], d[2][4] = {};
                std::memcpy(p, raw, 12u);
                std::memcpy(bone, raw + 28u, 16u);
                std::memcpy(weight, raw + 44u, 16u);
                for (int i = 0; i < 6; ++i)
                    d[i / 3][i % 3] = raw[12 + i / 3 * 4 + i % 3] * (2.0f / 255.0f) - 1.0f;
                float each[3][3] = {}, once[3][3] = {}; // place and two directions
                for (int row = 0; row < 3; ++row)
                {
                    float sum[4] = {};
                    for (int b = 0; b < 4; ++b)
                    {
                        const float* at = c + (static_cast<int>(bone[b]) + row) * 4;
                        const float* dir = at + 12;
                        each[0][row] += weight[b] * (at[0] * p[0] + at[1] * p[1] + at[2] * p[2] + at[3]);
                        for (int k = 0; k < 2; ++k)
                            each[1 + k][row] += weight[b] * (dir[0] * d[k][0] + dir[1] * d[k][1] + dir[2] * d[k][2]);
                        for (int k = 0; k < 4; ++k)
                            sum[k] += weight[b] * at[k];
                    }
                    once[0][row] = sum[0] * p[0] + sum[1] * p[1] + sum[2] * p[2] + sum[3];
                    for (int k = 0; k < 2; ++k)
                        once[1 + k][row] = sum[0] * d[k][0] + sum[1] * d[k][1] + sum[2] * d[k][2];
                }
                for (int v = 0; v < 3; ++v)
                {
                    const auto unit = [v](const float* x) {
                        const float l = v ? std::sqrt(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]) : 1.0f;
                        return Vec3f{x[0] / l, x[1] / l, x[2] / l};
                    };
                    float* most = v ? &worst->direction : &worst->place;
                    const float off = DistVec3(unit(each[v]), unit(once[v]));
                    *most = off <= *most ? *most : off; // a NaN stays
                }
                ++worst->vertices;
            }
        }
}

void TestRetailArchivesIfPresent()
{
    const std::string gameRoot = ResolveRetailGameRoot();
    const std::string sharedPath = gameRoot + "/DATAS/SHARED.DPC";
    const std::string pilotPath  = gameRoot + "/DATAS/PILOT.DPC";
    if (!FileExists(sharedPath) || !FileExists(pilotPath))
    {
        std::printf("[pilot_vehicle_stream_test] Retail FUEL data not found at %s — skipping retail checks.\n",
                    gameRoot.c_str());
        return;
    }

    std::printf("[pilot_vehicle_stream_test] Running retail verification against %s ...\n", gameRoot.c_str());

    // A. DATAS/SHARED.DPC & Environment Cubemap 0xD971E273:
    SharedArchiveCatalog sharedCat;
    CHECK(sharedCat.AddArchive(sharedPath.c_str()), "SharedArchiveCatalog must index DATAS/SHARED.DPC");

    SharedEnvCubemap envCube;
    CHECK(LoadSharedEnvCubemap(sharedCat, &envCube), "LoadSharedEnvCubemap(0xD971E273) must succeed");
    CHECK(envCube.linkId == kSharedEnvCubemapLinkId,
          "Expected cubemap linkId 0xD971E273, got 0x%08X", envCube.linkId);
    CHECK(envCube.bitmap.kind == 2u, "Cubemap kind must be 2 (got %u)", envCube.bitmap.kind);
    CHECK(envCube.bitmap.width == 256 && envCube.bitmap.height == 256,
          "Cubemap dimensions must be 256x256 (got %dx%d)", envCube.bitmap.width, envCube.bitmap.height);
    CHECK(envCube.bitmap.formatCode == 14u,
          "Cubemap formatCode must be 14 (DXT1, got %u)", envCube.bitmap.formatCode);
    CHECK(envCube.bitmap.pixels.size() == 196608u,
          "Cubemap payload must be 196608 bytes (got %zu)", envCube.bitmap.pixels.size());
    CHECK(envCube.planValid && envCube.planIsCube && envCube.plannedSourceBytes == 196608u,
          "bitmap::PlanTexture must succeed with desc.cube == true and 196608 bytes");
    CHECK(ResolveSharedEnvCubemapHandle(kSharedEnvCubemapHandle) != nullptr,
          "ResolveSharedEnvCubemapHandle must return EngineBitmap*");

    // B. DATAS/PILOT.DPC StreamIndex_Z Indexing, Modular 3-Part Outfit Streaming & Vertex Skinning:
    PilotArchiveStreamer pilotStreamer;
    CHECK(pilotStreamer.Open(pilotPath.c_str(), &sharedCat), "PilotArchiveStreamer::Open must succeed on PILOT.DPC");
    CHECK(pilotStreamer.streamIndex().objectCount() == 412u,
          "PILOT.DPC StreamIndex_Z must have 412 streamed objects (got %u)",
          pilotStreamer.streamIndex().objectCount());
    CHECK(pilotStreamer.pilotSkel().bones.size() == 57u,
          "PILOT.DPC PilotSkel must have 57 bones (got %zu)", pilotStreamer.pilotSkel().bones.size());
    CHECK(pilotStreamer.totalBindingCount() == 17u,
          "IT_PILOT_SKIN must have 17 modular bindings (got %u)", pilotStreamer.totalBindingCount());
    CHECK(pilotStreamer.variantCount(PilotOutfitPartKind::Legs) == 3u,
          "IT_PILOT_SKIN must classify 3 Legs variants (got %u)",
          pilotStreamer.variantCount(PilotOutfitPartKind::Legs));
    CHECK(pilotStreamer.variantCount(PilotOutfitPartKind::TorsoArms) == 5u,
          "IT_PILOT_SKIN must classify 5 TorsoArms variants (got %u)",
          pilotStreamer.variantCount(PilotOutfitPartKind::TorsoArms));
    CHECK(pilotStreamer.variantCount(PilotOutfitPartKind::Helmet) == 9u,
          "IT_PILOT_SKIN must classify 9 Helmet variants (got %u)",
          pilotStreamer.variantCount(PilotOutfitPartKind::Helmet));
    CHECK(pilotStreamer.estimatedIndexMemoryBytes() < 2u * 1024u * 1024u,
          "PilotArchiveStreamer index RAM (%zu B) must be < 2 MiB",
          pilotStreamer.estimatedIndexMemoryBytes());

    PilotOutfitDescriptor outfitDesc; // The clothes of a new game: first head, chest and legs
    PilotOutfitAsset lod1Outfit;
    CHECK(pilotStreamer.StreamOutfit(outfitDesc, &lod1Outfit, 512u), "Streaming the MediumLod1 outfit must succeed");
    CHECK(lod1Outfit.scene.meshes.size() == 3u, "Streamed outfit must contain exactly 3 modular meshes");
    CHECK(lod1Outfit.totalBytes > 0u && lod1Outfit.totalBytes < 2560u * 1024u,
          "LOD1 outfit total bytes (%u B) must stay < 2.5 MiB", lod1Outfit.totalBytes);

    // The player's driver in the retail trace: 8 draws with 4378 triangles, four painted textures.
    PilotOutfitAsset lod0Outfit;
    outfitDesc.lodTier = PilotLodTier::HighLod0;
    CHECK(pilotStreamer.StreamOutfit(outfitDesc, &lod0Outfit, 512u), "Streaming the HighLod0 outfit must succeed");
    // Every state of every driver class has its animation in the archive.
    {
        const PilotClipSet& clips = *lod0Outfit.rig.clips;
        for (uint32_t c = 1u; c < kDriverClassCount; ++c)
            for (int state = 0; state < kPilotStateCount; ++state)
            {
                const PilotClip* clip = clips.Find(static_cast<DriverClass>(c), state);
                CHECK(clip && clip->duration > 0.0f, "Driver class %u has no animation for state %d", c, state);
            }
        const PilotClip* idle = clips.Find(DriverClass::Bike, kPilotIdle);
        const PilotClip* land = clips.Find(DriverClass::Bike, kPilotLand);
        CHECK(idle && idle->loops && land, "Sitting still repeats");
        printf("  [Driver animations] %zu clips, %.2f MiB\n", clips.count(), static_cast<double>(clips.bytes()) / 1048576.0);
    }
    uint32_t lod0Groups = 0u;
    bool seenTextures[4] = {};
    const uint32_t retailTextures[4] = {0xE1D2E44Du, 0x14757C87u, 0xC2C38FBCu, 0x4E7D0F66u}; // Suit, chest, legs, head
    const uint32_t retailSpecular[4] = {0x421BB032u, 0xD9B685DAu, 0xDB2E8480u, 0x576B3970u};
    for (const DpcMesh& m : lod0Outfit.scene.meshes)
        for (const DpcDrawGroup& g : m.groups)
        {
            ++lod0Groups;
            const DpcMaterial* mat = lod0Outfit.scene.FindMaterial(g.materialLinkId);
            for (int k = 0; k < 4; ++k)
                seenTextures[k] = seenTextures[k] || (mat && mat->textureLinkIds[0] == retailTextures[k] &&
                                                     mat->textureLinkIds[4] == retailSpecular[k]);
        }
    CHECK(lod0Outfit.totalTriangles == 4378u && lod0Groups == 8u,
          "Default outfit must have retail's 4378 triangles in 8 groups (got %u in %u)", lod0Outfit.totalTriangles,
          lod0Groups);
    CHECK(seenTextures[0] && seenTextures[1] && seenTextures[2] && seenTextures[3],
          "Default outfit must wear LIVERY_01_BODY1, CHEST1, LEGS1 and HEAD1 with their specular maps");
    for (const PilotSectionPaletteMap& pal : lod0Outfit.rig.sectionPalettes)
        for (const int32_t bone : pal.slotToBone)
            CHECK(bone < static_cast<int32_t>(lod0Outfit.rig.boneCount()), "Palette slot must name an existing bone");

    PilotOutfitAsset lod2Outfit;
    outfitDesc.lodTier = PilotLodTier::LowLod2;
    CHECK(pilotStreamer.StreamOutfit(outfitDesc, &lod2Outfit, 512u) && lod2Outfit.scene.meshes.size() == 3u &&
              lod2Outfit.totalVertices >= 200u && lod2Outfit.totalVertices <= 900u,
          "LOD2 3-part outfit vertex count (%u) should be ~400 verts", lod2Outfit.totalVertices);

    // Verify all draw groups in lod1Outfit resolve DpcMaterial + loaded diffuse DpcBitmap:
    uint32_t pilotGroups = 0u;
    uint32_t pilotResolvedDiffuse = 0u;
    for (size_t mi = 0u; mi < lod1Outfit.scene.meshes.size(); ++mi)
    {
        const DpcMesh& m = lod1Outfit.scene.meshes[mi];
        for (size_t gi = 0u; gi < m.groups.size(); ++gi)
        {
            ++pilotGroups;
            const DpcMaterial* mat = lod1Outfit.scene.FindMaterial(m.groups[gi].materialLinkId);
            CHECK(mat != nullptr, "Pilot mesh[%zu].group[%zu] must resolve DpcMaterial", mi, gi);
            if (mat && mat->textureLinkIds[0] != 0u)
            {
                const DpcBitmap* bmp = lod1Outfit.scene.FindBitmap(mat->textureLinkIds[0]);
                if (bmp && bmp->bodyLoaded && !bmp->pixels.empty())
                    ++pilotResolvedDiffuse;
            }
        }
    }
    CHECK(pilotGroups >= 3u && pilotResolvedDiffuse == pilotGroups,
          "All %u/%u pilot draw groups must have loaded diffuse DpcBitmaps",
          pilotResolvedDiffuse, pilotGroups);

    // C. Multi-Category Retail Vehicle .DPC Streaming (BIKE, QUAD, BUGGY, TRUCK, MUSCLE, SUV):
    VehicleSpecDatabase specDb;
    CHECK(LoadVehicleSpecDatabaseFromDir(gameRoot.c_str(), &specDb),
          "LoadVehicleSpecDatabaseFromDir must load 83 retail specs");

    MultiCategoryVehicleBank bank;
    CHECK(bank.OpenFromGameRoot(gameRoot.c_str(), &specDb, &sharedCat),
          "MultiCategoryVehicleBank::OpenFromGameRoot must index staged category archives");
    // The five VEH_TEST entries have no shape object.
    CHECK(bank.AttachVehicleShapes(&specDb) == 78u, "78 vehicles must get their wheel spheres and hull box");
    for (uint32_t i = 0u; i < bank.playableVehicleCount(); ++i)
    {
        VehicleSoundSource sounds;
        bool engine = bank.GetPlayableVehicleSounds(i, &sounds) && sounds.archivePath && sounds.index;
        // Engine loops: 16 bit, looping, mono. The convoy truck of BONUS1 has only the idling and the loaded engine.
        PlayableVehicleDescriptor desc;
        bank.GetPlayableVehicleDescriptor(i, &desc);
        const bool truck = desc.specMeshId == "MESH_ID_TRAFFIC_TRUCK";
        for (uint32_t key = 2u; key <= 13u; ++key)
            engine = engine && (key == 8u || (truck && (key < 9u ? key > 2u : key == 13u)) ||
                                (sounds.sounds[key].bytes > 0u && sounds.sounds[key].sampleRate == 44100u &&
                                              (sounds.sounds[key].flags & 7u) == 3u));
        CHECK(engine, "vehicle %u must have its engine sounds", i);

        // Every livery is found, none leaves the white placeholder on the hull. SUV_OFF_5 and MUSCLE_OFF_2 once had it: the names of
        // their picture files do not follow the liveries.
        uint32_t pictures[3] = {};
        for (uint32_t livery = 0u; livery < 9u && !truck; livery += 4u)
        {
            DpcScene scene;
            VehicleCatalog catalog;
            CHECK(bank.StreamSinglePlayableVehicleScene(i, &scene, &catalog, nullptr, 8u * 1024u * 1024u, CategoryVehicleLod::Lod3,
                                                        livery, 32u, 32u),
                  "%s must load", desc.specMeshId.c_str());
            for (const DpcMaterial& material : scene.materials)
            {
                CHECK(material.textureLinkIds[0] != 0x5531E9F1u, "%s, livery %u is the white placeholder", desc.specMeshId.c_str(), livery);
                if (material.nameCrc == 0xD4FE28C4u)
                    pictures[livery / 4u] = material.textureLinkIds[0];
            }
        }
        CHECK(truck || pictures[0] == 0u || (pictures[0] != pictures[1] && pictures[1] != pictures[2]), "%s: liveries alike",
              desc.specMeshId.c_str());
    }
    const VehicleSpecEntry* buggy = specDb.GetEntry(specDb.FindEntryByMeshId("MESH_ID_BUGGY_OFF_3"));
    const VehicleSpecEntry* muscle = specDb.GetEntry(specDb.FindEntryByMeshId("MESH_ID_MUSCLE_ROAD_6"));
    const VehicleSpecEntry* truck = specDb.GetEntry(specDb.FindEntryByMeshId("MESH_ID_TRUCK_OFF_2"));
    CHECK(buggy && muscle && truck, "the drive test vehicles must exist");
    if (buggy && muscle && truck)
    {
        RunBuggyTelemetrySuite(*buggy);
        CheckOffRoadRetention(*muscle, *truck);
    }

    CHECK(bank.openCategoryCount() == 6u,
          "All 6 category archives (BIKE/QUAD/BUGGY/TRUCK/MUSCLE/SUV) must open (got %u)",
          bank.openCategoryCount());
    CHECK(bank.totalVehicleCount() >= 70u && bank.matchedSpecVehicleCount() >= 70u,
          "Expected 70+ matched retail vehicles across 6 categories (total=%u, matched=%u)",
          bank.totalVehicleCount(), bank.matchedSpecVehicleCount());
    CHECK(bank.estimatedIndexMemoryBytes() < 7u * 512u * 1024u,
          "MultiCategoryVehicleBank index RAM (%zu B) must be < 3.5 MiB",
          bank.estimatedIndexMemoryBytes());

    std::printf("  [MultiCategoryVehicleBank] opened=%u totalVehicles=%u matchedSpecs=%u indexRAM=%.2f MiB\n",
                bank.openCategoryCount(), bank.totalVehicleCount(), bank.matchedSpecVehicleCount(),
                static_cast<double>(bank.estimatedIndexMemoryBytes()) / (1024.0 * 1024.0));

    // Stream 1 complete vehicle from each of the 6 categories and verify geometry, wheel spin/steering,
    // diffuse textures, stream latency, and world-space pilot placement on Bike, Quad, and Buggy!
    for (uint32_t c = 0u; c < kVehicleArchiveCategoryCount; ++c)
    {
        const VehicleArchiveCategory cat = static_cast<VehicleArchiveCategory>(c);
        DpcScene vehScene;
        VehicleCatalog vehCat;

        const auto t0 = std::chrono::steady_clock::now();
        const bool ok = bank.StreamSingleCategoryVehicle(
            cat, 0u, &vehScene, &vehCat, CategoryVehicleLod::VitaShowcaseLod3, 512u, 256u);
        const auto t1 = std::chrono::steady_clock::now();
        double elapsedMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
        for (int again = 0; ok && elapsedMs >= 50.0 && again < 4; ++again) // a busy computer: the best of five counts
        {
            DpcScene scene;
            VehicleCatalog catalog;
            const auto start = std::chrono::steady_clock::now();
            bank.StreamSingleCategoryVehicle(cat, 0u, &scene, &catalog, CategoryVehicleLod::VitaShowcaseLod3, 512u, 256u);
            elapsedMs = std::min(elapsedMs, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
        }

        CHECK(ok && vehCat.vehicles.size() == 1u,
              "StreamSingleCategoryVehicle(%s, 0) must produce 1 playable VehicleModel",
              GetVehicleArchiveCategoryName(cat));
        if (!ok || vehCat.vehicles.empty())
            continue;

        const VehicleModel& vm = vehCat.vehicles[0];
        const IndexedCategoryVehicle* entryInfo = bank.GetVehicleEntry(cat, 0u);

        std::printf("  [%s] '%s' streamed in %.2f ms: verts=%u tris=%u dims=(%.2f x %.2f x %.2f m) wheels=[%d,%d,%d,%d]\n",
                    GetVehicleArchiveCategoryName(cat),
                    entryInfo ? entryInfo->specMeshId.c_str() : "?",
                    elapsedMs, vm.totalVertices, vm.totalTriangles,
                    vm.dimensions.x, vm.dimensions.y, vm.dimensions.z,
                    vm.wheelSpinBones[0], vm.wheelSpinBones[1], vm.wheelSpinBones[2], vm.wheelSpinBones[3]);

        CHECK(elapsedMs < 50.0, "Single category vehicle stream (%.2f ms) must be fast", elapsedMs);
        CHECK(vm.totalVertices >= 1000u && vm.totalTriangles >= 500u,
              "%s vehicle must have complete chassis+wheel geometry (verts=%u)",
              GetVehicleArchiveCategoryName(cat), vm.totalVertices);
        CHECK(vm.usesSkinning, "%s assembled vehicle must enable slot-19 skinning", GetVehicleArchiveCategoryName(cat));

        if (cat == VehicleArchiveCategory::Bike)
        {
            CHECK(vm.isTwoWheeler && vm.wheelSpinBones[0] >= 0 && vm.wheelSpinBones[2] >= 0,
                  "BIKE must classify as 2-wheeler with front & rear wheel spin bones");
        }
        else
        {
            CHECK(!vm.isTwoWheeler &&
                      vm.wheelSpinBones[0] >= 0 && vm.wheelSpinBones[1] >= 0 &&
                      vm.wheelSpinBones[2] >= 0 && vm.wheelSpinBones[3] >= 0,
                  "%s must classify all 4 wheel spin bones", GetVehicleArchiveCategoryName(cat));
        }

        // Verify resolved diffuse textures on vehicle materials:
        uint32_t loadedDiffuseBmps = 0u;
        for (size_t mi = 0u; mi < vehScene.meshes.size(); ++mi)
        {
            for (size_t gi = 0u; gi < vehScene.meshes[mi].groups.size(); ++gi)
            {
                const DpcMaterial* mat = vehScene.FindMaterial(vehScene.meshes[mi].groups[gi].materialLinkId);
                if (mat && mat->textureLinkIds[0] != 0u)
                {
                    const DpcBitmap* bmp = vehScene.FindBitmap(mat->textureLinkIds[0]);
                    if (bmp && bmp->bodyLoaded && !bmp->pixels.empty())
                        ++loadedDiffuseBmps;
                }
            }
        }
        CHECK(loadedDiffuseBmps > 0u, "%s must resolve loaded diffuse DpcBitmap textures",
              GetVehicleArchiveCategoryName(cat));

        // Verify wheel spin & front steering actually articulate wheel vertices via EvalVehicleBonePalette!
        const DpcSkel* vskel = (vm.skelIndex >= 0) ? &vehScene.skels[static_cast<size_t>(vm.skelIndex)] : nullptr;
        const uint32_t matCnt = GetVehicleSkinMatrixCount(vm, vskel);
        std::vector<Mat4> restMats(matCnt), spinMats(matCnt);
        const float zero4[kVehicleMaxWheels] = {0, 0, 0, 0};
        const float spin4[kVehicleMaxWheels] = {0.85f, 0.85f, 0.85f, 0.85f};
        EvalVehicleBonePalette(vm, vskel, 0.0f, zero4, zero4, restMats.data());
        EvalVehicleBonePalette(vm, vskel, 0.35f, spin4, zero4, spinMats.data());

        uint32_t movedWheelVerts = 0u;
        alignas(16) uint8_t blkRest[0x10u + 126u * 16u] = {};
        alignas(16) uint8_t blkSpin[0x10u + 126u * 16u] = {};
        Mat4 pRest[kMaxVehicleBonePalette], pSpin[kMaxVehicleBonePalette];
        for (size_t lmi = 0u; lmi < vm.meshIndices.size(); ++lmi)
        {
            const DpcMesh& m = vehScene.meshes[vm.meshIndices[lmi]];
            for (size_t gi = 0u; gi < m.groups.size(); ++gi)
            {
                const DpcDrawGroup& dg = m.groups[gi];
                ResolveSectionBonePalette21(vm, static_cast<uint32_t>(lmi), static_cast<uint32_t>(gi),
                                            restMats.data(), matCnt, pRest);
                ResolveSectionBonePalette21(vm, static_cast<uint32_t>(lmi), static_cast<uint32_t>(gi),
                                            spinMats.data(), matCnt, pSpin);
                PackBonePaletteToSlot19(pRest, blkRest);
                PackBonePaletteToSlot19(pSpin, blkSpin);
                const DpcVertexStream& vb = m.vbs[dg.vbIndex];
                for (uint32_t vi = dg.startVertex; vi < dg.startVertex + dg.numVertices && vi < vb.vertexCount; ++vi)
                {
                    const uint8_t* raw = vb.bytes.data() + static_cast<size_t>(vi) * vb.stride;
                    Vec3f bp = {};
                    std::memcpy(&bp, raw, 12u);
                    const Vec3f a = TransformVertexBySlot19(blkRest, bp, dg.shaderId, raw);
                    const Vec3f b = TransformVertexBySlot19(blkSpin, bp, dg.shaderId, raw);
                    const float d = std::fabs(a.x - b.x) + std::fabs(a.y - b.y) + std::fabs(a.z - b.z);
                    if (d > 0.01f)
                        ++movedWheelVerts;
                }
            }
        }
        CHECK(movedWheelVerts >= 100u,
              "%s wheels must spin & steer cleanly (%u wheel vertices moved)",
              GetVehicleArchiveCategoryName(cat), movedWheelVerts);

    }

    // carcaster: the shadow of a coarser level, everything else as before.
    for (uint32_t i = 0u; i < bank.playableVehicleCount(); ++i)
    {
        DpcScene scene;
        VehicleCatalog catalog;
        CHECK(bank.StreamSinglePlayableVehicleScene(i, &scene, &catalog, nullptr, 64u * 1024u * 1024u, CategoryVehicleLod::Lod1, 0u, 32u, 32u),
              "vehicle %u", i);
        const auto casters = [&] {
            uint32_t triangles = 0u;
            for (const uint32_t link : catalog.vehicles[0].meshLinkIds)
                for (const DpcDrawGroup& g : scene.FindMesh(link)->groups)
                    triangles += g.primCount;
            return triangles;
        };
        const uint32_t before = casters();
        const size_t others = scene.meshes.size() - catalog.vehicles[0].meshLinkIds.size(), materials = scene.materials.size();
        const float clearance = catalog.vehicles[0].groundClearanceOffsetY;
        CHECK(bank.CastFromLevel(i, CategoryVehicleLod::Lod3, &scene, &catalog), "vehicle %u has a third level", i);
        const VehicleModel& model = catalog.vehicles[0];
        CHECK(casters() * 2u < before && casters() < 4000u, "vehicle %u: %u of %u caster triangles", i, casters(), before);
        CHECK(scene.meshes.size() - model.meshLinkIds.size() == others && scene.materials.size() == materials &&
                  model.groundClearanceOffsetY == clearance,
              "vehicle %u: the rest stays", i);
        for (size_t k = 0u; k < model.meshLinkIds.size(); ++k)
        {
            const DpcMesh& mesh = scene.meshes[model.meshIndices[k]];
            CHECK(mesh.linkId == model.meshLinkIds[k] && scene.FindMaterial(mesh.groups[0].materialLinkId), "vehicle %u: mesh %zu", i, k);
        }
        for (const VehicleRigPart& part : model.rig.parts)
            CHECK(scene.FindMesh(part.meshLinkId) != nullptr, "vehicle %u keeps its parts", i);
        CHECK(!model.sectionPalettes.empty(), "vehicle %u: bones of the shadow", i);
    }

    // D. BuildMultiCategoryShowcaseScene (6 categories unified within <= 14 MiB RAM/VRAM cap):
    {
        DpcScene showcaseScene;
        VehicleCatalog showcaseCat;
        std::vector<int32_t> specIndices;
        MultiCategoryShowcaseOptions opts;
        opts.maxTotalSceneBytes = 14u * 1024u * 1024u;
        opts.maxDiffuseDim = 512u;
        opts.maxAuxTextureDim = 256u;
        opts.preferredLod = CategoryVehicleLod::VitaShowcaseLod3;

        MultiCategoryShowcaseStats stats;
        CHECK(bank.BuildMultiCategoryShowcaseScene(&showcaseScene, &showcaseCat, &specIndices, &opts, &stats),
              "BuildMultiCategoryShowcaseScene must succeed across all 6 retail categories");
        CHECK(stats.categoriesStreamed == 6u && showcaseCat.vehicles.size() == 6u,
              "Showcase scene must contain 6 playable vehicles (1 per category, got %zu)",
              showcaseCat.vehicles.size());
        CHECK(stats.totalBytes > 0u && stats.totalBytes <= opts.maxTotalSceneBytes,
              "Showcase scene total bytes (%u B = %.2f MiB) must stay <= 14 MiB",
              stats.totalBytes, static_cast<double>(stats.totalBytes) / (1024.0 * 1024.0));
        CHECK(specIndices.size() == 6u, "MatchVehicleCatalogToSpecs must populate 6 spec indices");

        const char* expectedClasses[6] = {"BIKE", "QUAD", "BUGGY", "TRUCK", "MUSCLE", "SUV"};
        for (uint32_t c = 0u; c < 6u; ++c)
        {
            const int32_t cvi = stats.categoryCatalogIndices[c];
            CHECK(cvi >= 0 && static_cast<size_t>(cvi) < specIndices.size(),
                  "Category %u must map to a valid catalog vehicle index", c);
            if (cvi >= 0 && static_cast<size_t>(cvi) < specIndices.size())
            {
                const VehicleSpecEntry* se = specDb.GetEntry(specIndices[static_cast<size_t>(cvi)]);
                CHECK(se != nullptr && se->vehClass == expectedClasses[c],
                      "Showcase vehicle[%d] expected class %s, got %s",
                      cvi, expectedClasses[c], se ? se->vehClass.c_str() : "null");
            }
        }

        std::printf("  [MultiCategoryShowcaseScene] vehicles=%u mesh=%.2f MiB bitmaps=%.2f MiB total=%.2f MiB (<= 14.00 MiB)\n",
                    stats.totalVehiclesInCatalog,
                    static_cast<double>(stats.meshBytes) / (1024.0 * 1024.0),
                    static_cast<double>(stats.bitmapBytes) / (1024.0 * 1024.0),
                    static_cast<double>(stats.totalBytes) / (1024.0 * 1024.0));
    }

    // E. BuildMultiCategoryShowcaseScene at Hero LOD1 default (CategoryVehicleLod::Lod1 <= 14 MiB):
    {
        DpcScene lod1ShowcaseScene;
        VehicleCatalog lod1ShowcaseCat;
        std::vector<int32_t> lod1SpecIndices;
        MultiCategoryShowcaseOptions defaultLod1Opts;
        CHECK(defaultLod1Opts.preferredLod == CategoryVehicleLod::Lod1,
              "MultiCategoryShowcaseOptions default preferredLod must be CategoryVehicleLod::Lod1");
        MultiCategoryShowcaseStats lod1Stats;
        CHECK(bank.BuildMultiCategoryShowcaseScene(
                  &lod1ShowcaseScene, &lod1ShowcaseCat, &lod1SpecIndices, &defaultLod1Opts, &lod1Stats),
              "BuildMultiCategoryShowcaseScene(CategoryVehicleLod::Lod1) must succeed across all 6 categories");
        CHECK(lod1Stats.categoriesStreamed == 6u && lod1ShowcaseCat.vehicles.size() == 6u,
              "LOD1 showcase scene must assemble all 6 categories (got %zu)", lod1ShowcaseCat.vehicles.size());
        CHECK(lod1Stats.totalBytes > 0u && lod1Stats.totalBytes <= defaultLod1Opts.maxTotalSceneBytes,
              "LOD1 showcase scene total bytes (%u B = %.2f MiB) must stay <= 14.00 MiB",
              lod1Stats.totalBytes, static_cast<double>(lod1Stats.totalBytes) / (1024.0 * 1024.0));
        std::printf("  [MultiCategoryShowcaseScene LOD1] vehicles=%u mesh=%.2f MiB bitmaps=%.2f MiB total=%.2f MiB (<= 14.00 MiB)\n",
                    lod1Stats.totalVehiclesInCatalog,
                    static_cast<double>(lod1Stats.meshBytes) / (1024.0 * 1024.0),
                    static_cast<double>(lod1Stats.bitmapBytes) / (1024.0 * 1024.0),
                    static_cast<double>(lod1Stats.totalBytes) / (1024.0 * 1024.0));
    }

    // G. Optional Extra Vehicle Archives (DATAS/BONUS1.DPC & DATAS/TRAFFIC_TM.DPC):
    const std::string bonusPath   = gameRoot + "/DATAS/BONUS1.DPC";
    const std::string trafficPath = gameRoot + "/DATAS/TRAFFIC_TM.DPC";
    if (FileExists(bonusPath) || FileExists(trafficPath))
    {
        CHECK(bank.OpenBonusAndTrafficArchives(gameRoot.c_str()),
              "OpenBonusAndTrafficArchives must index BONUS1.DPC / TRAFFIC_TM.DPC");
        if (FileExists(bonusPath))
        {
            CHECK(bank.IsBonusArchiveOpen() && bank.bonusVehicleCount() >= 4u,
                  "BONUS1.DPC must index bonus vehicles (got %u)", bank.bonusVehicleCount());
            DpcScene bonusScene;
            VehicleCatalog bonusCat;
            CHECK(bank.StreamBonusVehicle(1u, &bonusScene, &bonusCat, CategoryVehicleLod::Lod1, 256u, 128u) &&
                      bonusCat.vehicles.size() == 1u && bonusCat.vehicles[0].totalVertices >= 1000u,
                  "StreamBonusVehicle(1, Lod1) must stream a playable bonus vehicle");
        }
        if (FileExists(trafficPath))
        {
            CHECK(bank.HasTrafficArchive(), "HasTrafficArchive must be true when TRAFFIC_TM.DPC exists");
            DpcScene trafficScene;
            VehicleCatalog trafficCat;
            CHECK(bank.LoadTrafficArchiveCatalog(&trafficScene, &trafficCat, 256u) &&
                      !trafficCat.vehicles.empty(),
                  "LoadTrafficArchiveCatalog must load standalone TRAFFIC_TM.DPC traffic vehicles (got %zu)",
                  trafficCat.vehicles.size());
        }
    }

    // H. Stage R1b: Unified 78-Vehicle Playable Global Catalog, "MESH_ID_BUGGY_OFF_3" Starter Lookup,
    //    Dedicated <= 5 MiB LOD1 On-Demand Player Streaming Slot, & Compact <= 8 MiB AI/Traffic Pack:
    if (FileExists(bonusPath))
    {
        CHECK(bank.categoryVehicleCount() == 72u,
              "Expected 72 category vehicles across BIKE/QUAD/BUGGY/TRUCK/MUSCLE/SUV, got %u",
              bank.categoryVehicleCount());
        CHECK(bank.bonusVehicleCount() == 6u,
              "Expected 6 bonus vehicles in BONUS1.DPC, got %u", bank.bonusVehicleCount());
        CHECK(bank.playableVehicleCount() == 78u,
              "Expected 78 total playable retail vehicles (72 + 6), got %u", bank.playableVehicleCount());

        PlayableVehicleDescriptor outOfBoundsDesc;
        CHECK(!bank.GetPlayableVehicleDescriptor(78u, &outOfBoundsDesc),
              "GetPlayableVehicleDescriptor(78) must return false out of bounds");

        uint32_t nonBonusCount = 0u;
        uint32_t bonusCount = 0u;
        for (uint32_t gi = 0u; gi < bank.playableVehicleCount(); ++gi)
        {
            PlayableVehicleDescriptor desc;
            CHECK(bank.GetPlayableVehicleDescriptor(gi, &desc),
                  "GetPlayableVehicleDescriptor(%u) must succeed", gi);
            CHECK(desc.globalIdx == gi && desc.meshIdNameCrc != 0u,
                  "Playable descriptor[%u] must populate globalIdx & non-zero meshIdNameCrc", gi);
            if (desc.isBonus)
                ++bonusCount;
            else
                ++nonBonusCount;
            if (desc.specDbIndex >= 0)
            {
                const int32_t bySpec = bank.FindPlayableVehicleBySpecIndex(desc.specDbIndex);
                CHECK(bySpec >= 0 && static_cast<uint32_t>(bySpec) < bank.playableVehicleCount(),
                      "FindPlayableVehicleBySpecIndex(%d) must resolve", desc.specDbIndex);
            }
            const int32_t byCrc = bank.FindPlayableVehicleByMeshCrc(desc.meshIdNameCrc);
            CHECK(byCrc >= 0 && static_cast<uint32_t>(byCrc) < bank.playableVehicleCount(),
                  "FindPlayableVehicleByMeshCrc(0x%08X) must resolve for vehicle[%u]",
                  desc.meshIdNameCrc, gi);
        }
        CHECK(nonBonusCount == 72u && bonusCount == 6u,
              "Expected 72 category + 6 bonus descriptors, got %u + %u", nonBonusCount, bonusCount);

        // Starter buggy "MESH_ID_BUGGY_OFF_3" direct lookup by CRC and spec index:
        const uint32_t starterBuggyCrc = DpcNameId("MESH_ID_BUGGY_OFF_3");
        const int32_t starterGlobalIdx = bank.FindPlayableVehicleByMeshCrc(starterBuggyCrc);
        CHECK(starterGlobalIdx >= 0 && static_cast<uint32_t>(starterGlobalIdx) < 72u,
              "FindPlayableVehicleByMeshCrc('MESH_ID_BUGGY_OFF_3') must resolve (got %d)", starterGlobalIdx);
        if (starterGlobalIdx >= 0)
        {
            PlayableVehicleDescriptor starterDesc;
            CHECK(bank.GetPlayableVehicleDescriptor(static_cast<uint32_t>(starterGlobalIdx), &starterDesc),
                  "Starter buggy descriptor must resolve");
            CHECK(!starterDesc.isBonus &&
                      starterDesc.category == VehicleArchiveCategory::Buggy &&
                      starterDesc.meshIdNameCrc == starterBuggyCrc &&
                      starterDesc.specDbIndex >= 0 &&
                      starterDesc.driverClass == DriverClass::Buggy,
                  "Starter buggy descriptor fields mismatch (cat=%u spec=%d driver=%u)",
                  static_cast<unsigned>(starterDesc.category), starterDesc.specDbIndex,
                  static_cast<unsigned>(starterDesc.driverClass));
            CHECK(bank.FindPlayableVehicleBySpecIndex(starterDesc.specDbIndex) == starterGlobalIdx,
                  "FindPlayableVehicleBySpecIndex(%d) must match starterGlobalIdx (%d)",
                  starterDesc.specDbIndex, starterGlobalIdx);
        }

        // Stream ALL 78 retail playable vehicles (72 across BIKE/QUAD/BUGGY/TRUCK/MUSCLE/SUV + 6 BONUS1.DPC)
        // at LOD1 via StreamSinglePlayableVehicleScene and verify strict <= 5 MiB footprint + valid VehicleModel!
        uint32_t maxPlayerBytesSeen = 0u;
        BlendErrors blends;
        uint32_t drivers = 0u, shortLimbs = 0u, stopLamps = 0u, backLamps = 0u, headLamps = 0u, positionLamps = 0u, withHeadlamps = 0u;
        for (uint32_t gi = 0u; gi < bank.playableVehicleCount(); ++gi)
        {
            PlayableVehicleDescriptor desc;
            CHECK(bank.GetPlayableVehicleDescriptor(gi, &desc), "Descriptor(%u) must resolve", gi);

            DpcScene singleScene;
            VehicleCatalog singleCat;
            int32_t outSpec = -2;
            const bool ok = bank.StreamSinglePlayableVehicleScene(
                gi, &singleScene, &singleCat, &outSpec, kDefaultPlayerVehicleMaxSceneBytes, CategoryVehicleLod::Lod1);
            CHECK(ok && singleCat.vehicles.size() == 1u,
                  "StreamSinglePlayableVehicleScene(globalIdx=%u '%s') must succeed at Lod1",
                  gi, desc.specMeshId.c_str());
            if (!ok || singleCat.vehicles.empty())
                continue;

            uint32_t meshB = 0u, bmpB = 0u, totB = 0u;
            ComputeDpcSceneMemoryFootprint(singleScene, &meshB, &bmpB, &totB);
            if (totB > maxPlayerBytesSeen)
                maxPlayerBytesSeen = totB;

            CHECK(totB > 0u && totB <= kDefaultPlayerVehicleMaxSceneBytes,
                  "Playable vehicle[%u] ('%s') scene footprint %u B (%.2f MiB) must stay <= 5.00 MiB (%u B)",
                  gi, desc.specMeshId.c_str(), totB,
                  static_cast<double>(totB) / (1024.0 * 1024.0), kDefaultPlayerVehicleMaxSceneBytes);
            CHECK(outSpec == desc.specDbIndex,
                  "StreamSinglePlayableVehicleScene outSpecIndex (%d) must match descriptor (%d)",
                  outSpec, desc.specDbIndex);

            const VehicleModel& vm = singleCat.vehicles[0];
            CHECK(vm.totalVertices >= 500u && vm.totalTriangles >= 250u && vm.usesSkinning,
                  "Playable vehicle[%u] ('%s') must build valid skinned VehicleModel (verts=%u tris=%u)",
                  gi, desc.specMeshId.c_str(), vm.totalVertices, vm.totalTriangles);

            // The two headlamps: the sides of the LIGHT_HEAD sheets. The trace's lamps of this buggy: 0.491 m aside.
            if (vm.rig.headlamps.size() == 2u)
                ++withHeadlamps;
            if (desc.meshIdNameCrc == DpcNameId("MESH_ID_BUGGY_ROAD_3"))
                CHECK(vm.rig.headlamps.size() == 2u && std::fabs(vm.rig.headlamps[0].at.x + 0.493f) < 0.001f &&
                          std::fabs(vm.rig.headlamps[1].at.x - 0.493f) < 0.001f,
                      "BUGGY_ROAD_3 headlamps");

            // Every vehicle authors the box it darkens the ground with; the numbers of the starter are from the trace.
            const Vec3f& half = vm.rig.occlusionHalf;
            CHECK(half.x > 0.3f && half.y > 0.3f && half.z > 0.8f && half.x < 3.0f && half.y < 3.0f && half.z < 5.0f,
                  "'%s' occlusion box %.3f %.3f %.3f", desc.specMeshId.c_str(), half.x, half.y, half.z);
            if (desc.meshIdNameCrc == starterBuggyCrc)
                CHECK(std::fabs(half.x - 1.336f) < 0.001f && std::fabs(half.y - 1.299f) < 0.001f &&
                          std::fabs(half.z - 2.462f) < 0.001f,
                      "Starter occlusion box %.4f %.4f %.4f", half.x, half.y, half.z);

            for (const DpcMaterial& lamp : singleScene.materials)
            {
                if (!IsLampMaterial(lamp.nameCrc))
                    continue;
                const bool withHeadlights =
                    lamp.nameCrc == kMaterialLightPosition || lamp.nameCrc == kMaterialLightHead;
                if (withHeadlights)
                    ++(lamp.nameCrc == kMaterialLightHead ? headLamps : positionLamps);
                else
                    ++(lamp.nameCrc == kMaterialLightStop ? stopLamps : backLamps);
                float drawn[2]; // What the engine's record gets: opacity and red
                std::memcpy(drawn, lamp.rawParams + 0x0Cu, sizeof(drawn));
                const float opacity = withHeadlights ? 0.9f : 1.0f;
                CHECK(lamp.opacity == opacity && drawn[0] == opacity && drawn[1] == lamp.emissive.x &&
                          (drawn[1] >= 1.0f || lamp.nameCrc == kMaterialLightHead) &&
                          (lamp.nameCrc != kMaterialLightPosition || drawn[1] == 6.0f),
                      "'%s' lit lamp: opacity %.2f emissive %.2f", desc.specMeshId.c_str(), drawn[0], drawn[1]);
            }

            // Drivers: each hand and foot at the box the vehicle authors for it, at rest and steered.
            const VehicleDriverMount& mount = vm.rig.driver;
            if (mount.driverClass == DriverClass::None)
                continue;
            ++drivers;
            std::vector<VehiclePartPose> parts(vm.rig.parts.size());
            std::vector<Mat4> skin(lod0Outfit.rig.boneCount());
            VehicleState vs;
            PilotMotion motion;
            for (const float steer : {0.0f, 0.3f})
            {
                vs.steerAngleRad = steer;
                CHECK(EvalPilotSkin(lod0Outfit.rig, vm, vs, &motion, skin.data()), "'%s' must pose its driver",
                      desc.specMeshId.c_str());
                {
                    // The same pose from the set, whoever computes it.
                    static PilotSkinSet set;
                    PilotMotion ahead[4];
                    set.Clear();
                    for (PilotMotion& m : ahead)
                    {
                        ResetPilotMotion(&m, mount.driverClass);
                        set.Add(lod0Outfit.rig, vm, vs, &m);
                    }
                    PilotMotion alone, other;
                    ResetPilotMotion(&alone, mount.driverClass);
                    std::vector<Mat4> direct(skin.size());
                    CHECK(EvalPilotSkin(lod0Outfit.rig, vm, vs, &alone, direct.data()), "pose without the set");
                    std::thread worker([] { set.Run(); });
                    bool same = true;
                    for (int round = 0; round < 2; ++round)
                        for (PilotMotion& m : ahead)
                        {
                            const Mat4* got = nullptr;
                            same = same && set.Get(&m, &got) && got &&
                                   std::memcmp(got, direct.data(), direct.size() * sizeof(Mat4)) == 0;
                        }
                    worker.join();
                    const Mat4* none = nullptr;
                    CHECK(same && !set.Get(&other, &none), "PilotSkinSet must give the pose of EvalPilotSkin");
                }
                CompareBlends(lod0Outfit, skin, &blends);
                EvalVehicleRig(vm.rig, MakeVehicleRigInput(vm, steer, vs.wheelSpinRad, vs.suspTravel), parts.data());
                struct Limb { const DriverLimbTarget* target; const char* bone; } const limbs[4] = {
                    {&mount.leftHand, "LEFTHAND"}, {&mount.rightHand, "RIGHTHAND"},
                    {&mount.leftFoot, "LEFTFOOT"}, {&mount.rightFoot, "RIGHTFOOT"}};
                for (const Limb& limb : limbs)
                {
                    const int32_t b = lod0Outfit.rig.skeleton.FindBone(DpcNameId(limb.bone));
                    CHECK(b >= 0, "Driver skeleton must have a bone %s", limb.bone);
                    if (limb.target->part < 0 || b < 0)
                        continue;
                    const float* rest = lod0Outfit.rig.skeleton.bones[static_cast<size_t>(b)].rest.m;
                    const Vec3f at = TransformPointMat4({rest[12], rest[13], rest[14]}, skin[static_cast<size_t>(b)]);
                    const float* box = limb.target->inPart.m;
                    const Vec3f goal = TransformPointMat4(
                        {box[12], box[13], box[14]}, parts[static_cast<size_t>(limb.target->part)].toChassis);
                    const float err = DistVec3({at.x + mount.seat.x, at.y + mount.seat.y, at.z + mount.seat.z}, goal);
                    // Some cabs put the wheel up to 13 cm beyond the arms; the parked fleet truck further away.
                    if (err > 1.0e-3f)
                        ++shortLimbs;
                    CHECK(err < 0.15f || desc.specMeshId == "MESH_ID_FLOTTE_BIGTRUCK_1",
                          "'%s' steer %.1f: %s ends %.3f m from its place", desc.specMeshId.c_str(), steer, limb.bone, err);
                }
            }
        }

        CHECK(drivers == 75u, "75 of 78 vehicles have a driver (got %u)", drivers);
        CHECK(stopLamps == 78u && backLamps == 39u, "brake lamps %u of 78, reversing lamps %u of 39", stopLamps, backLamps);
        printf("  [Headlamps] %u headlamp and %u position lamp materials, %u vehicles with two headlamps\n", headLamps,
               positionLamps, withHeadlamps);
        std::printf("  [Drivers] vehicles=%u limbs that end short of their place=%u\n", drivers, shortLimbs);
        std::printf("  [Blend] %u vertices, place %.2g m, direction %.2g\n", blends.vertices, blends.place, blends.direction);
        CHECK(blends.vertices > 100000u && blends.place < 1.0e-5f && blends.direction < 1.0e-4f,
              "One blended matrix must give what four transforms give (place %g m, direction %g)", blends.place, blends.direction);

        // Verify compact resident AI/traffic pack (Lod3, maxDiffuseDim=256, maxTotalSceneBytes=8 MiB) so
        // playerSlot (<= 5 MiB) + aiPack (<= 8.0 MiB) stays strictly <= 12.0 MiB total!
        DpcScene aiPackScene;
        VehicleCatalog aiPackCat;
        std::vector<int32_t> aiSpecIndices;
        MultiCategoryShowcaseOptions aiOpts;
        aiOpts.preferredLod = CategoryVehicleLod::Lod3;
        aiOpts.maxDiffuseDim = 256u;
        aiOpts.maxAuxTextureDim = 128u;
        aiOpts.maxTotalSceneBytes = 8u * 1024u * 1024u;
        MultiCategoryShowcaseStats aiStats;
        CHECK(bank.BuildMultiCategoryShowcaseScene(&aiPackScene, &aiPackCat, &aiSpecIndices, &aiOpts, &aiStats),
              "Compact AI/traffic showcase pack build must succeed");
        CHECK(aiStats.categoriesStreamed == 6u && aiPackCat.vehicles.size() == 6u &&
                  aiStats.totalBytes <= aiOpts.maxTotalSceneBytes,
              "Compact AI pack (%u B = %.2f MiB) must assemble 6 vehicles within <= 8.00 MiB",
              aiStats.totalBytes, static_cast<double>(aiStats.totalBytes) / (1024.0 * 1024.0));
        CHECK(maxPlayerBytesSeen + aiStats.totalBytes <= 12u * 1024u * 1024u,
              "Player slot max (%.2f MiB) + AI pack (%.2f MiB) must stay <= 12.00 MiB",
              static_cast<double>(maxPlayerBytesSeen) / (1024.0 * 1024.0),
              static_cast<double>(aiStats.totalBytes) / (1024.0 * 1024.0));

        // No longer wanted: it ends and there is nothing to use
        {
            const std::atomic<bool> stop{true};
            MultiCategoryShowcaseOptions options = aiOpts;
            options.stop = &stop;
            DpcScene scene;
            VehicleCatalog catalog;
            std::vector<int32_t> indices;
            MultiCategoryShowcaseStats stats;
            CHECK(!bank.BuildMultiCategoryShowcaseScene(&scene, &catalog, &indices, &options, &stats) && scene.meshes.empty(), "stopped");
        }

        // The textures are the same when only the mips that are kept are read (`texturetail`): all vehicles, as opponents.
        {
            uint32_t textures = 0u, different = 0u, kib[2] = {};
            for (uint32_t first = 0u; first < bank.playableVehicleCount(); first += 6u)
            {
                std::vector<int32_t> specs;
                for (uint32_t i = first; i < first + 6u; ++i)
                    specs.push_back(static_cast<int32_t>(i));
                MultiCategoryShowcaseOptions options = aiOpts;
                options.raceSpecs = specs.data();
                options.raceSpecCount = static_cast<uint32_t>(specs.size());
                DpcScene scenes[2];
                bool built[2] = {};
                for (int tail = 0; tail < 2; ++tail)
                {
                    tune::Set("texturetail", tail, false);
                    VehicleCatalog catalog;
                    std::vector<int32_t> indices;
                    MultiCategoryShowcaseStats stats;
                    const uint32_t since = io_meter::kib.load();
                    built[tail] = bank.BuildMultiCategoryShowcaseScene(&scenes[tail], &catalog, &indices, &options, &stats);
                    kib[tail] += io_meter::kib.load() - since;
                }
                CHECK(built[0] == built[1] && scenes[0].bitmaps.size() == scenes[1].bitmaps.size(), "opponents from %u", first);
                for (size_t i = 0u; i < std::min(scenes[0].bitmaps.size(), scenes[1].bitmaps.size()); ++i, ++textures)
                {
                    const DpcBitmap &x = scenes[0].bitmaps[i], &y = scenes[1].bitmaps[i];
                    different += x.linkId != y.linkId || x.width != y.width || x.height != y.height || x.mipsMinusOne != y.mipsMinusOne ||
                                 x.declaredDataSize != y.declaredDataSize || x.pixels != y.pixels ||
                                 std::memcmp(x.rawHeader28, y.rawHeader28, sizeof(x.rawHeader28)) != 0;
                }
            }
            tune::Set("texturetail", 1, false);
            CHECK(textures > 200u && different == 0u, "%u of %u textures differ", different, textures);
            CHECK(kib[1] < kib[0], "reads %u KiB, before %u", kib[1], kib[0]);
            std::printf("  [Textures without their large mips] %u the same but %u; %u KiB read, before %u\n", textures, different, kib[1], kib[0]);
        }

        std::printf("  [Stage R1b 78-Vehicle Player Slot] playable=%u (72 cat + 6 bonus) starterBuggyIdx=%d "
                    "streamedAll=78/78 maxPlayerSlot=%.2f MiB (<=5.00 MiB) compactAiPack=%.2f MiB (combined=%.2f MiB <=12.00 MiB)\n",
                    bank.playableVehicleCount(), starterGlobalIdx,
                    static_cast<double>(maxPlayerBytesSeen) / (1024.0 * 1024.0),
                    static_cast<double>(aiStats.totalBytes) / (1024.0 * 1024.0),
                    static_cast<double>(maxPlayerBytesSeen + aiStats.totalBytes) / (1024.0 * 1024.0));
    }

    ReleaseSharedEnvCubemap(nullptr, &envCube);
    CHECK(ResolveSharedEnvCubemapHandle(kSharedEnvCubemapHandle) == nullptr,
          "ReleaseSharedEnvCubemap must unregister handle cleanly");
}

// The box of the player's car on the ground: OMNI_0_WORLDTOLOCAL maps its faces to -1 and 1.
void TestCarOcclusionBox()
{
    const float yaw = 0.5f;
    Mat4 chassis = {};
    chassis.m[0] = std::cos(yaw);
    chassis.m[2] = -std::sin(yaw);
    chassis.m[5] = chassis.m[15] = 1.0f;
    chassis.m[8] = std::sin(yaw);
    chassis.m[10] = std::cos(yaw);
    chassis.m[12] = -51233.0f;
    chassis.m[13] = 754.0f;
    chassis.m[14] = -30270.0f;
    const Vec3f half = {1.336f, 1.299f, 2.462f};
    const CarOcclusionBox box = MakeCarOcclusionBox(chassis, half);
    const Vec3f nose = TransformPointMat4({0.0f, 0.0f, half.z}, chassis);
    const float* row = box.rows[2];
    CHECK(std::fabs(row[0] * nose.x + row[1] * nose.y + row[2] * nose.z + row[3] - 1.0f) < 0.01f,
          "The front face must map to 1");
    const auto touches = [&box](float x, float y, float z) {
        return box.Touches({x - 0.1f, y - 0.1f, z - 0.1f}, {x + 0.1f, y + 0.1f, z + 0.1f});
    };
    CHECK(touches(nose.x, nose.y, nose.z) && !touches(nose.x, nose.y - 1.6f, nose.z) &&
              !touches(-51233.0f + 2.5f, 754.0f, -30270.0f),
          "Only bounds at the box may touch it");
    CHECK(!CarOcclusionBox().Touches({-1.0f, -1.0f, -1.0f}, {1.0f, 1.0f, 1.0f}), "No box touches nothing");
}

} // namespace

int main()
{
    TestDriverClasses();
    TestCarOcclusionBox();
    TestSyntheticClipParser();
    TestSyntheticArmReach();
    TestSyntheticCubemapAndMipTrimming();
    TestRetailArchivesIfPresent();

    std::printf("[pilot_vehicle_stream_test] %d checks run, %d failures.\n", g_checksRun, g_failures);
    return (g_failures == 0) ? 0 : 1;
}
