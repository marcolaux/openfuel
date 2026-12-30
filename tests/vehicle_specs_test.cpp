// tests/vehicle_specs_test.cpp
//
// Host unit tests for Stage E6a: retail vehicle spec parsers, liveries,
// unlock progression, .DPC VehicleCatalog matching, slot-13 livery tinting,
// and spec-driven MVehicle_G physics.

#include "fuelgx/vehicle_specs.h"
#include "retail_test_vehicle.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <set>
#include <string>
#include <vector>
#include "retail_path.h"

using namespace fuelgx;

namespace
{

int g_failures = 0;

void Check(bool cond, const char* expr, int line)
{
    if (!cond)
    {
        std::fprintf(stderr, "FAIL [line %d]: %s\n", line, expr);
        ++g_failures;
    }
}

#define CHECK(expr) Check((expr), #expr, __LINE__)

bool NearF(float a, float b, float eps = 1.0e-3f)
{
    return std::fabs(a - b) <= eps;
}

float Dot3(const Vec3f& a, const Vec3f& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

Vec3f Cross3(const Vec3f& a, const Vec3f& b)
{
    return {
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x,
    };
}

struct FlatTerrainCtx
{
    float groundY = 0.0f;
    bool onRoad = true;
};

void FlatTerrainFn(float x, float z, float* outY, Vec3f* outNormal, bool* outOnRoad, void* user)
{
    (void)x;
    (void)z;
    const FlatTerrainCtx* ctx = static_cast<const FlatTerrainCtx*>(user);
    if (outY)
        *outY = ctx ? ctx->groundY : 0.0f;
    if (outNormal)
        *outNormal = {0.0f, 1.0f, 0.0f};
    if (outOnRoad)
        *outOnRoad = ctx ? ctx->onRoad : true;
}

void VerifyOrthonormalBasis(const VehicleState& s)
{
    CHECK(NearF(Dot3(s.left, s.left), 1.0f, 1.0e-3f));
    CHECK(NearF(Dot3(s.up, s.up), 1.0f, 1.0e-3f));
    CHECK(NearF(Dot3(s.forward, s.forward), 1.0f, 1.0e-3f));
    CHECK(NearF(Dot3(s.left, s.up), 0.0f, 1.0e-3f));
    CHECK(NearF(Dot3(s.left, s.forward), 0.0f, 1.0e-3f));
    CHECK(NearF(Dot3(s.up, s.forward), 0.0f, 1.0e-3f));
    // Object space with +X = left side: Cross(left, up) == forward
    const Vec3f c = Cross3(s.left, s.up);
    CHECK(NearF(c.x, s.forward.x, 1.0e-3f));
    CHECK(NearF(c.y, s.forward.y, 1.0e-3f));
    CHECK(NearF(c.z, s.forward.z, 1.0e-3f));
}

void TestSyntheticParsers()
{
    const std::string paramTsc =
        "DisableConsole On\r\n"
        "// Comment line\r\n"
        "VehiclePP 0 \"MESH_ID_MUSCLE_ROAD_6\"\r\n"
        "VehiclePP 2 1500 // mass\r\n"
        "VehiclePP 3 1480\r\n"
        "VehiclePP 32 195\r\n"
        "VehiclePP 49 0.39\r\n"
        "VehiclePP 50 0.41\r\n"
        "VehiclePP 71 0.24\r\n"
        "VehiclePP 72 0.26\r\n"
        "VehiclePP 95\r\n" // Empty value -> 0.0f
        "VehiclePP 324 7400\r\n"
        "VehiclePP 325 1100\r\n"
        "VehiclePP 327 185000\r\n"
        "VehiclePP 349 6\r\n"
        "VehiclePP 350 6.2\r\n"
        "VehiclePP 351 -5.2\r\n"
        "VehiclePP 352 3.1\r\n"
        "VehiclePP 353 2.1\r\n"
        "VehiclePP 354 1.5\r\n"
        "VehiclePP 355 1.15\r\n"
        "VehiclePP 356 0.92\r\n"
        "VehiclePP 357 0.78\r\n"
        "VehiclePP 369 520\r\n"
        "VehiclePP 370 780\r\n"
        "VehiclePP 379 62000\r\n"
        "VehiclePP 380 2800\r\n"
        "VehiclePP 413 80\r\n"
        "VehiclePP 414 105\r\n"
        "VehiclePP 415 110\r\n"
        "VehiclePP 446 72\r\n"
        "VehiclePP 447 92\r\n"
        "VehiclePP 448 96\r\n"
        "VehiclePP 479 68\r\n"
        "VehiclePP 480 86\r\n"
        "VehiclePP 481 94\r\n"
        "VehiclePP 512 60\r\n"
        "VehiclePP 513 76\r\n"
        "VehiclePP 514 82\r\n"
        "VehiclePP 545 55\r\n"
        "VehiclePP 546 70\r\n"
        "VehiclePP 547 78\r\n"
        "VehiclePP 636 2200\r\n"
        "VehiclePP 642 7400\r\n"
        "EndOfVehiclePP\r\n"
        // Second block with extreme values
        "VehiclePP 0 MESH_ID_BIKE_OFF_3\r\n"
        "VehiclePP 2 50\r\n"
        "VehiclePP 32 999\r\n"
        "VehiclePP 324 20000\r\n"
        "VehiclePP 325 200\r\n"
        "VehiclePP 327 999999\r\n"
        "VehiclePP 349 4\r\n"
        "VehiclePP 352 0\r\n"
        "EndOfVehiclePP\r\n";

    const std::string defTsc =
        "DisableConsole On\r\n"
        "AddVehicleInfo MESH_ID_MUSCLE_ROAD_6 MUSCLE ROAD 6 VEH_MUSCLE_ROAD_6 15000 3 MUSCLE\r\n"
        "AddVehicleParams MESH_ID_MUSCLE_ROAD_6 MUSCLE_ROAD_6_DYN MUSCLE_ROAD_6_SKEL IT_PILOT_SKIN NAME_NULL NAME_NULL NAME_NULL\r\n"
        "AddVehicleGPS MESH_ID_MUSCLE_ROAD_6 BUGGY\r\n"
        "AddVehicleUnlock MESH_ID_MUSCLE_ROAD_6 1215 \"NONE\" \"NONE\"\r\n"
        "AddVehicleInterfaceParams MESH_ID_MUSCLE_ROAD_6 0.6 0.4 0.7 0.8 1.2 -0.1 0.5\r\n"
        "AddVehicleColor MESH_ID_MUSCLE_ROAD_6 R0G0B40\r\n"
        "AddVehicleColor MESH_ID_MUSCLE_ROAD_6 R255G255B255\r\n"
        "AddVehicleColor MESH_ID_MUSCLE_ROAD_6 R3G35B120\r\n"
        "AddVehicleInfo MESH_ID_BIKE_OFF_3 BIKE OFF 3 VEH_BIKE_OFF_3 1000 1 BIKE\r\n"
        "AddVehicleParams MESH_ID_BIKE_OFF_3 BIKE_OFF_3_DYN BIKE_OFF_3_SKEL IT_PILOT_SKIN WF WR HULL\r\n"
        "AddVehicleUnlock MESH_ID_BIKE_OFF_3 5000 \"NONE\" \"NONE\"\r\n";

    const std::string unlockTsc =
        "DisableConsole On\r\n"
        "UnlockNeed VEHICLE MESH_ID_MUSCLE_ROAD_6 HUB \"YellowStone\"\r\n"
        "UnlockNeed VEHICLE MESH_ID_BIKE_OFF_3 ALWAYS\r\n";

    VehicleSpecDatabase db;
    CHECK(ParseVehiclesParamFromTscText(paramTsc, &db));
    CHECK(ParseVehiclesDefFromTscText(defTsc, &db));
    CHECK(ParseVehiclesUnlockFromTscText(unlockTsc, &db));

    CHECK(db.paramBlockCount == 2u);
    CHECK(db.defEntryCount == 2u);
    CHECK(db.totalColorCount == 3u);
    CHECK(db.unlockRuleCount == 2u);
    CHECK(db.entries.size() == 2u);

    const int32_t mIdx = db.FindEntryByMeshId("mesh_id_muscle_road_6"); // case-insensitive
    CHECK(mIdx >= 0);
    const VehicleSpecEntry* m = db.GetEntry(mIdx);
    CHECK(m != nullptr);
    CHECK(m->hasPhysics && m->hasDef && m->hasUnlockRule);
    CHECK(NearF(m->physics.massKg, 1500.0f));
    CHECK(NearF(m->physics.frontWheelRadius, 0.39f));
    CHECK(NearF(m->physics.rearWheelRadius, 0.41f));
    CHECK(NearF(m->physics.enginePowerWatts, 185000.0f));
    CHECK(m->physics.gearCount == 6u);
    CHECK(NearF(m->physics.gearRatios[5], 0.78f));
    // The simulation reads the raw values by number.
    CHECK(m->retailParams.size() == static_cast<size_t>(kRetailVehicleParamCount));
    CHECK(NearF(m->retailParams[32], 195.0f));
    CHECK(NearF(m->retailParams[95], 0.0f));
    CHECK(NearF(m->retailParams[379], 62000.0f));
    CHECK(NearF(m->retailParams[642], 7400.0f));
    CHECK(m->shortNameCrc == DpcNameId("MUSCLE_ROAD_6"));
    CHECK(m->dynNameCrc == DpcNameId("MUSCLE_ROAD_6_DYN"));
    CHECK(m->skelNameCrc == DpcNameId("MUSCLE_ROAD_6_SKEL"));
    CHECK(NearF(m->interfaceParams[4], 1.0f));
    CHECK(NearF(m->interfaceParams[5], 0.0f));
    CHECK(m->unlockHubName == "YellowStone");
    CHECK(m->unlockHubCrc == DpcNameId("YellowStone"));

    CHECK(m->liveries.size() == 3u);
    CHECK(m->liveries[0].r == 0 && m->liveries[0].g == 0 && m->liveries[0].b == 40);

    // Values are taken as written, however odd
    const VehicleSpecEntry* b = db.GetEntry(db.FindEntryByMeshId("MESH_ID_BIKE_OFF_3"));
    CHECK(b != nullptr);
    CHECK(NearF(b->physics.massKg, 50.0f));
    CHECK(NearF(b->physics.redlineRpm, 20000.0f));
    CHECK(NearF(b->physics.idleRpm, 200.0f));
    CHECK(NearF(b->physics.enginePowerWatts, 999999.0f));
    CHECK(b->physics.gearCount == 4u);

    // Unlock rules
    CHECK(IsVehicleUnlocked(*b, 0u, 0u));           // unlockAlways & tier 1
    CHECK(!IsVehicleUnlocked(*m, 0u, 0u));          // tier 3, fuel 1215
    CHECK(IsVehicleUnlocked(*m, 0u, 1215u));        // meets fuel cost
    CHECK(IsVehicleUnlocked(*m, 4u, 0u));           // meets (tier - 1) * 2 = 4 stars
    CHECK(!IsVehicleUnlocked(*m, 3u, 1214u));
}

void TestSyntheticMatcherAndPhysics()
{
    const std::string defTsc =
        "AddVehicleInfo MESH_ID_BIKE_OFF_1 BIKE OFF 1 K 0 1 BIKE\n"
        "AddVehicleParams MESH_ID_BIKE_OFF_1 B_DYN B_SKEL P N N N\n"
        "AddVehicleInfo MESH_ID_QUAD_OFF_1 QUAD OFF 1 K 0 1 QUAD\n"
        "AddVehicleInfo MESH_ID_MUSCLE_ROAD_1 MUSCLE ROAD 1 K 0 1 MUSCLE\n"
        "AddVehicleInfo MESH_ID_TRUCK_OFF_1 TRUCK OFF 1 K 0 1 TRUCK\n";
    VehicleSpecDatabase db;
    CHECK(ParseVehiclesDefFromTscText(defTsc, &db));
    db.entries[0].physics.frontWheelRadius = 0.35f;
    db.entries[1].physics.frontWheelRadius = 0.32f;
    db.entries[2].physics.frontWheelRadius = 0.38f;
    db.entries[3].physics.frontWheelRadius = 0.85f;

    DpcScene scene;
    DpcSkel sk;
    sk.nameCrc = DpcNameId("B_SKEL");
    scene.skels.push_back(sk);

    VehicleCatalog cat;
    // 0: exact skelNameCrc match -> bike
    VehicleModel mBike;
    mBike.skelIndex = 0;
    mBike.isTwoWheeler = true;
    mBike.dimensions = {0.8f, 1.3f, 2.1f};
    mBike.wheelRadius = 0.35f;
    cat.vehicles.push_back(mBike);
    // 1: stripped name quad
    VehicleModel mQuad;
    mQuad.dimensions = {1.5f, 1.2f, 2.3f};
    mQuad.wheelRadius = 0.32f;
    cat.vehicles.push_back(mQuad);
    // 2: stripped name muscle
    VehicleModel mMuscle;
    mMuscle.dimensions = {1.9f, 1.35f, 4.4f};
    mMuscle.wheelRadius = 0.38f;
    cat.vehicles.push_back(mMuscle);
    // 3: stripped name truck
    VehicleModel mTruck;
    mTruck.dimensions = {2.4f, 2.6f, 5.8f};
    mTruck.wheelRadius = 0.85f;
    cat.vehicles.push_back(mTruck);

    std::vector<int32_t> indices;
    const uint32_t matched = MatchVehicleCatalogToSpecs(scene, cat, db, &indices);
    CHECK(matched == 4u);
    CHECK(indices[0] == 0);
    CHECK(indices[1] == 1);
    CHECK(indices[2] == 2);
    CHECK(indices[3] == 3);

    // Without retail data a vehicle cannot be driven
    FlatTerrainCtx terrain;
    VehicleState parked;
    InitVehicleState(&parked, &mMuscle, {0.0f, 0.0f, 0.0f}, 0.0f, FlatTerrainFn, &terrain);
    VehicleInput accel;
    accel.throttle = 1.0f;
    for (int i = 0; i < 60; ++i)
        StepVehiclePhysicsWithSpec(&parked, &mMuscle, nullptr, accel, 1.0f / 60.0f, FlatTerrainFn, &terrain);
    CHECK(parked.position.z == 0.0f && parked.speedKmh == 0.0f);

    // Spec-driven bike lean on cornering & basis orthonormality
    const VehicleSpecEntry bikeSpec = retail_test::BikeSpec();

    VehicleState sb;
    InitVehicleState(&sb, &mBike, {0.0f, 0.0f, 0.0f}, 0.0f, FlatTerrainFn, &terrain);
    VehicleInput turn;
    turn.throttle = 1.0f;
    turn.steer = 0.7f;
    for (int i = 0; i < 120; ++i)
        StepVehiclePhysicsWithSpec(&sb, &mBike, &bikeSpec, turn, 1.0f / 60.0f, FlatTerrainFn, &terrain);
    CHECK(std::fabs(sb.bikeLeanRad) > 0.05f);
    VerifyOrthonormalBasis(sb);

    // The drawn pose follows each step (vehicle_drawn.h) and is what the chassis matrix shows
    CHECK(sb.drawn.ready);
    const Mat4 chassis = BuildVehicleChassisWorldMatrix(mBike, sb);
    CHECK(NearF(chassis.m[4], sb.drawn.up[0]) && NearF(chassis.m[5], sb.drawn.up[1]) && NearF(chassis.m[6], sb.drawn.up[2]));
    PlaceVehicleChassis(&sb, mBike, sb.position, sb.forward, sb.up, sb.suspTravel, 0.0f);
    CHECK(!sb.drawn.ready);

    // Shown dirt (0x005C9090): all ten parts at 0.1 each, and only once it moved by more than 0.025
    {
        VehicleState parked;
        InitVehicleState(&parked, &mBike, {0.0f, 0.0f, 0.0f}, 0.0f, FlatTerrainFn, &terrain);
        const auto shown = [&](float each, float whole)
        {
            for (float& part : parked.retail.dirt)
                part = each;
            parked.retail.dirt[kRetailDamageParts - 1] = whole;
            StepVehiclePhysicsWithSpec(&parked, &mBike, &bikeSpec, VehicleInput(), 1.0f / 60.0f, FlatTerrainFn, &terrain);
            return parked.dirtiness;
        };
        shown(0.0f, 0.0f);
        CHECK(NearF(shown(0.0f, 1.0f), 0.1f)); // The tenth part counts
        CHECK(NearF(shown(0.5f, 0.5f), 0.5f));
        CHECK(NearF(shown(0.52f, 0.52f), 0.5f)); // Too small a change
        CHECK(NearF(shown(0.53f, 0.53f), 0.53f));
    }

    // Surfaces: the same car accelerates harder on tarmac than on loose sand.
    RetailSurfaceBlend blendTarmac;
    blendTarmac.weights[SP_TARMAC] = 1.0f;
    const RetailSurfaceSource blendTarmacSource = UniformRetailSurface(&blendTarmac);
    RetailSurfaceBlend blendSand;
    blendSand.weights[SP_FLATSAND] = 1.0f;
    const RetailSurfaceSource blendSandSource = UniformRetailSurface(&blendSand);

    VehicleSpecEntry muscleSpec = retail_test::CarSpec();
    muscleSpec.retailParams[246 + SP_FLATSAND] = 0.5f;
    VehicleInput accelerate;
    accelerate.throttle = 1.0f;
    VehicleState onTarmac, onSand;
    InitVehicleState(&onTarmac, &mMuscle, {0.0f, 0.0f, 0.0f}, 0.0f, FlatTerrainFn, &terrain);
    InitVehicleState(&onSand, &mMuscle, {0.0f, 0.0f, 0.0f}, 0.0f, FlatTerrainFn, &terrain);
    for (int i = 0; i < 180; ++i)
    {
        StepVehiclePhysicsWithSpec(&onTarmac, &mMuscle, &muscleSpec, accelerate, 1.0f / 60.0f,
                                   FlatTerrainFn, &terrain, &blendTarmacSource);
        StepVehiclePhysicsWithSpec(&onSand, &mMuscle, &muscleSpec, accelerate, 1.0f / 60.0f,
                                   FlatTerrainFn, &terrain, &blendSandSource);
    }
    CHECK(onTarmac.speedKmh > onSand.speedKmh + 5.0f);

    // Port steer > 0 turns left: yaw increases.
    VehicleInput left;
    left.throttle = 0.5f;
    left.steer = 1.0f;
    const float yawBefore = onTarmac.headingRad;
    for (int i = 0; i < 30; ++i)
        StepVehiclePhysicsWithSpec(&onTarmac, &mMuscle, &muscleSpec, left, 1.0f / 60.0f,
                                   FlatTerrainFn, &terrain, &blendTarmacSource);
    CHECK(onTarmac.headingRad > yawBefore + 0.1f && onTarmac.steerAngleRad > 0.0f);
    VerifyOrthonormalBasis(onTarmac);

    // Wading slows the car down
    muscleSpec.retailParams[580] = 0.2f; // Wading drag starts at this depth
    muscleSpec.retailParams[581] = 1.0f; // Deeper than this it drowns
    RetailSurfaceBlend shallowWater = blendSand;
    shallowWater.waterDepthMeters = 0.45f;
    const RetailSurfaceSource shallowWaterSource = UniformRetailSurface(&shallowWater);
    const float speedBeforeWater = onTarmac.speedKmh;
    for (int i = 0; i < 30; ++i)
        StepVehiclePhysicsWithSpec(&onTarmac, &mMuscle, &muscleSpec, VehicleInput(), 1.0f / 60.0f,
                                   FlatTerrainFn, &terrain, &shallowWaterSource);
    CHECK(!onTarmac.inDeepWater && !onTarmac.isWrecked);
    CHECK(onTarmac.speedKmh < speedBeforeWater - 4.0f);
}

// A place next to something that falls over is no place to come back to; 5 m to a side may be (0x00528780).
void TestTrailBesideProps()
{
    const VehicleSpecEntry spec = retail_test::CarSpec();
    VehicleModel model;
    model.dimensions = {1.9f, 1.35f, 4.4f};
    model.wheelRadius = 0.38f;
    static float blockedX; // Props stand right of this
    for (const float edge : {100.0f, -1.0f, -100.0f})
    {
        blockedX = edge;
        RetailSurfaceBlend road;
        road.weights[SP_TARMAC] = 1.0f;
        RetailSurfaceSource source = UniformRetailSurface(&road);
        source.propNear = [](void*, const VehicleState*, const Vec3f& centre, float radius)
        { return radius > 2.0f && centre.x > blockedX - 0.5f; };
        FlatTerrainCtx terrain;
        VehicleState s;
        InitVehicleState(&s, &model, {0.0f, 0.0f, 0.0f}, 0.0f, FlatTerrainFn, &terrain);
        VehicleInput drive;
        drive.throttle = 1.0f;
        for (int i = 0; i < 300; ++i)
            StepVehiclePhysicsWithSpec(&s, &model, &spec, drive, 1.0f / 30.0f, FlatTerrainFn, &terrain, &source);
        if (edge < -50.0f)
        {
            CHECK(s.trail.count == 1u);
            continue;
        }
        CHECK(s.trail.count >= 4u);
        for (uint32_t i = 1u; i < s.trail.count; ++i)
            CHECK(NearF(s.trail.points[i].position.x, edge > 0.0f ? 0.0f : -5.0f, 0.3f));
    }
}

// Wreck, trail and the way back (0x00529410, 0x00528E40, 0x005283B0)
void TestWreckAndReset()
{
    FlatTerrainCtx terrain;
    VehicleModel model;
    model.dimensions = {1.9f, 1.35f, 4.4f};
    model.wheelRadius = 0.38f;
    VehicleSpecEntry spec = retail_test::CarSpec();
    spec.retailParams[581] = 1.0f;
    RetailSurfaceBlend tarmac;
    tarmac.weights[SP_TARMAC] = 1.0f;
    const RetailSurfaceSource dry = UniformRetailSurface(&tarmac);
    RetailSurfaceBlend lake = tarmac;
    lake.waterDepthMeters = 1.3f;
    const RetailSurfaceSource deep = UniformRetailSurface(&lake);
    const float dt = 1.0f / 60.0f;
    const auto step = [&](VehicleState& s, const VehicleInput& in, const RetailSurfaceSource& ground)
    { StepVehiclePhysicsWithSpec(&s, &model, &spec, in, dt, FlatTerrainFn, &terrain, &ground); };
    VehicleInput gas, none, button;
    gas.throttle = 1.0f;
    button.resetToTrack = true;

    VehicleState start;
    InitVehicleState(&start, &model, {5.0f, 0.0f, 10.0f}, 0.0f, FlatTerrainFn, &terrain);
    step(start, button, dry);
    CHECK(start.trail.count == 1u && !start.recovery.active); // Nowhere to go back to
    for (int i = 0; i < 600; ++i)
        step(start, gas, dry);
    CHECK(start.trail.count >= 5u);
    for (uint32_t i = 1u; i < start.trail.count; ++i)
        CHECK(start.trail.points[i].position.z - start.trail.points[i - 1u].position.z >= 10.0f);

    // After the finish the vehicle brakes by itself, whatever is held, and stays there
    {
        VehicleInput ending = gas;
        ending.raceEnding = ending.resetToTrack = true;
        VehicleState s = start;
        const float speed = s.speedMps;
        int stoppedAt = -1;
        for (int i = 0; i < 900; ++i)
        {
            step(s, ending, dry);
            if (stoppedAt < 0 && std::fabs(s.speedMps) < 0.1f)
                stoppedAt = i;
        }
        CHECK(speed > 15.0f && stoppedAt > 0 && stoppedAt < 600);
        CHECK(std::fabs(s.speedMps) < 0.1f && s.retail.gear != -1 && !s.recovery.active && s.recovery.count == 0u);
        const float z = s.position.z;
        for (int i = 0; i < 120; ++i) // The race is left: it drives again
            step(s, gas, dry);
        CHECK(s.position.z > z + 5.0f);
        // Drowned in the end of a race: put back only when the race is left
        s = start;
        for (int i = 0; i < 240; ++i)
            step(s, ending, deep);
        CHECK(s.retail.wrecked && !s.recovery.active && s.recovery.count == 0u);
        step(s, none, deep);
        CHECK(s.recovery.active && s.recovery.count == 1u);
    }

    // Drowned after half a second with every wheel too deep; moved when the transition covers the picture
    VehicleState s = start;
    int wreckedAt = -1, movedAt = -1;
    for (int i = 0; i < 240 && movedAt < 0; ++i)
    {
        const Vec3f before = s.position;
        step(s, gas, deep);
        if (wreckedAt < 0 && s.retail.wrecked)
            wreckedAt = i;
        if (std::hypot(s.position.x - before.x, s.position.z - before.z) > 5.0f)
            movedAt = i;
    }
    CHECK(wreckedAt >= 29 && wreckedAt <= 32);
    CHECK(movedAt - wreckedAt >= 57 && movedAt - wreckedAt <= 60);
    CHECK(s.recovery.count == 1u && !s.retail.wrecked && s.damageNormalized == 0.0f && NearF(s.speedMps, 0.0f, 1.0e-3f));
    CHECK(NearF(s.position.z, s.trail.points[s.trail.count - 1u].position.z, 1.0e-3f));
    CHECK(NearF(s.spawnPos.x, 5.0f, 1.0e-3f));

    // The hovercraft (parameter 631) crosses the same lake on its surface, all others sink in it (0x0052DEF0)
    for (const float onWater : {1.0f, 0.0f})
    {
        RetailSurfaceSource lakeOf3m = dry;
        lakeOf3m.sample = [](void*, const Vec3f& at, RetailSurfaceBlend* out)
        {
            *out = {};
            out->weights[SP_TARMAC] = 1.0f;
            out->waterDepthMeters = at.z > 30.0f ? std::max(0.0f, 3.2f - at.y) : 0.0f;
        };
        spec.retailParams[631] = onWater;
        s = start;
        s.retail.position[2] = 60.0f;
        s.retail.position[1] += 3.2f;
        float lowest = 1.0e9f, highest = -1.0e9f;
        bool wrecked = false;
        for (int i = 0; i < 240; ++i)
        {
            step(s, gas, lakeOf3m);
            wrecked = wrecked || s.retail.wrecked;
            if (i >= 60)
            {
                lowest = std::min(lowest, s.retail.wheels[0].centre[1] - s.retail.wheels[0].radius);
                highest = std::max(highest, s.retail.wheels[0].centre[1] - s.retail.wheels[0].radius);
            }
        }
        CHECK(wrecked == (onWater < 0.5f));
        if (onWater > 0.5f)
        {
            CHECK(lowest > 3.0f - s.retail.wheels[0].radius && highest < 3.05f); // 0.2 m below the level, on the spring
            CHECK(s.position.z > 90.0f && s.recovery.count == 0u);
        }
        spec.retailParams[631] = 0.0f;
    }

    // The button: a transition while held, moved after release to a point more than 100 m back, repaired
    s = start;
    s.retail.damage[0] = 0.5f;
    for (int i = 0; i < 70; ++i)
        step(s, button, dry);
    CHECK(s.recovery.active && s.recovery.count == 1u && s.position.z > start.position.z);
    const Vec3f held = s.position;
    step(s, none, dry);
    CHECK(held.z - s.position.z > 99.0f /* the step of the release still drove */ || NearF(s.position.z, s.trail.points[0].position.z, 1.0e-3f));
    CHECK(s.damageNormalized == 0.0f || s.retail.damage[0] == 0.0f);

    // Held for longer than the film lasts: it starts again, and the vehicle is moved in the second one (0x00528C10)
    s = start;
    for (int i = 0; i < 95; ++i)
        step(s, button, dry);
    CHECK(s.recovery.active && s.recovery.count == 2u && s.position.z > start.position.z);
    const float heldZ = s.position.z;
    step(s, none, dry);
    CHECK(s.position.z >= heldZ);
    for (int i = 0; i < 60; ++i)
        step(s, none, dry);
    CHECK(s.position.z < heldZ && s.recovery.count == 2u);

    // Below the ground: back at once
    s = start;
    s.retail.position[1] -= 60.0f;
    step(s, none, dry);
    CHECK(s.position.y > -1.0f && s.recovery.count == 0u);

    // The edge of the world: orange from 65,500 m, moved back during the transition that begins at 66,000 m
    CHECK(WorldEdgeTint({65500.0f, 0.0f, -300.0f}) == 0.0f && WorldEdgeTint({0.0f, 0.0f, -65750.0f}) == 0.5f);
    CHECK(WorldEdgeTint({66000.0f, 0.0f, 0.0f}) == 1.0f && WorldEdgeTint({70000.0f, 0.0f, 0.0f}) == 1.0f);
    s = start;
    s.position.x = 66010.0f;
    s.retail.position[0] += 66005.0f;
    for (int i = 0; i < 70; ++i)
    {
        step(s, none, dry);
        CHECK(i > 50 || (s.recovery.active && s.position.x > 66000.0f));
    }
    CHECK(s.recovery.count == 1u && NearF(s.position.x, 5.0f, 1.0f) && s.trail.count == start.trail.count);

    // Off the road the way back prefers an older point on it
    s = start;
    s.trail.count = 3u;
    for (uint32_t i = 0u; i < 3u; ++i)
    {
        s.trail.points[i].position = {s.position.x, 0.0f, s.position.z - 9.0f + static_cast<float>(i) * 3.0f};
        s.trail.points[i].onRoad = i == 0u;
    }
    PutVehicleBackOnTrail(&s, &model, 10.0f, false, FlatTerrainFn, &terrain);
    CHECK(s.trail.count == 1u && NearF(s.position.z, start.position.z - 9.0f, 1.0e-3f));

    // From a bridge back onto the bridge, not onto the ground under it (Career Race 3)
    s = start;
    s.trail.count = 1u;
    s.trail.points[0].position = {s.position.x, 11.0f, s.position.z - 20.0f};
    PutVehicleBackOnTrail(&s, &model, 10.0f, true, FlatTerrainFn, &terrain);
    CHECK(NearF(s.position.y, 11.0f, 1.0e-3f) && NearF(s.groundY, 11.0f, 1.0e-3f) && NearF(s.up.y, 1.0f, 1.0e-3f));
}

// Boxes, trunks and vehicles inside the vehicle step (0x0051F6C0, 0x00720B10)
struct Obstacles
{
    std::vector<RetailObstacle> fixed;
    std::vector<VehicleState*> vehicles;
    const VehicleModel* model = nullptr;
    const VehicleSpecEntry* spec = nullptr;
};

int FindTestObstacles(void* user, const VehicleState* self, const Vec3f&, float, RetailObstacle* out, int maxObstacles)
{
    const Obstacles& o = *static_cast<const Obstacles*>(user);
    int count = 0;
    for (const RetailObstacle& box : o.fixed)
        if (count < maxObstacles)
            out[count++] = box;
    for (VehicleState* other : o.vehicles)
        if (other != self && count < maxObstacles)
        {
            out[count] = RetailObstacle();
            if (VehicleObstacle(*other, o.spec, o.model, &out[count]))
                out[count++].id = 1;
        }
    return count;
}

RetailObstacle Box(float x, float y, float z, float hx, float hy, float hz)
{
    RetailObstacle box;
    box.id = 1000;
    box.centre[0] = x, box.centre[1] = y, box.centre[2] = z;
    box.half[0] = hx, box.half[1] = hy, box.half[2] = hz;
    return box;
}

void TestObstacles()
{
    FlatTerrainCtx terrain;
    VehicleModel model;
    model.dimensions = {1.9f, 1.35f, 4.4f};
    model.wheelRadius = 0.38f;
    const VehicleSpecEntry spec = retail_test::CarSpec();
    RetailSurfaceBlend tarmac;
    tarmac.weights[SP_TARMAC] = 1.0f;
    Obstacles obstacles;
    obstacles.model = &model;
    obstacles.spec = &spec;
    RetailSurfaceSource open = UniformRetailSurface(&tarmac);
    // `user` belongs to the blend, so the obstacles come with a source of their own
    struct Source
    {
        const RetailSurfaceBlend* blend;
        Obstacles* obstacles;
    } both = {&tarmac, &obstacles};
    RetailSurfaceSource source;
    source.user = &both;
    source.sample = [](void* user, const Vec3f&, RetailSurfaceBlend* out) { *out = *static_cast<Source*>(user)->blend; };
    source.obstacles = [](void* user, const VehicleState* self, const Vec3f& c, float r, RetailObstacle* out, int n)
    { return FindTestObstacles(static_cast<Source*>(user)->obstacles, self, c, r, out, n); };
    const auto step = [&](VehicleState& s, const VehicleInput& in, const RetailSurfaceSource& ground)
    { StepVehiclePhysicsWithSpec(&s, &model, &spec, in, 1.0f / 60.0f, FlatTerrainFn, &terrain, &ground); };
    VehicleInput gas, none;
    gas.throttle = 1.0f;
    const auto place = [&](VehicleState& s, float z, float heading, float speed)
    {
        InitVehicleState(&s, &model, {0.0f, 0.0f, z}, heading, FlatTerrainFn, &terrain);
        for (int i = 0; i < 60; ++i) // Settles
            step(s, none, open);
        for (int i = 0; i < 1200 && s.speedMps < speed; ++i)
            step(s, gas, open);
        s.retail.position[0] -= s.position.x;
        s.retail.position[2] += z - s.position.z;
    };

    // A wall ahead stops the car without throwing it up, damages it once and is reported
    VehicleState s;
    place(s, 0.0f, 0.0f, 15.0f);
    obstacles.fixed = {Box(0.0f, 2.0f, 20.0f, 20.0f, 4.0f, 1.0f)};
    float approach = 0.0f, highest = 0.0f, furthest = 0.0f;
    const float restHeight = s.position.y;
    for (int i = 0; i < 180; ++i)
    {
        step(s, none, source);
        for (int k = 0; k < s.retail.touchCount; ++k)
        {
            CHECK(s.retail.touches[k].id == 1000 && s.retail.touches[k].normal[2] < -0.5f);
            approach = std::max(approach, s.retail.touches[k].approach);
        }
        highest = std::max(highest, s.position.y - restHeight);
        furthest = std::max(furthest, s.position.z);
    }
    CHECK(approach > 10.0f && approach < 16.0f);
    CHECK(furthest > 14.0f && furthest < 18.0f);
    CHECK(highest < 0.6f);
    CHECK(s.damageNormalized > 0.0f);
    // Pieces fly off where it hit, one for every 2 m/s; the crawl against the wall afterwards adds none
    CHECK(s.retail.debrisCount >= 5 && s.retail.debrisCount <= 8);
    CHECK(s.retail.debrisPoint[2] > 17.0f && s.retail.debrisPoint[2] < 21.0f && s.retail.debrisWait < 0.0f);

    // Along a wall it keeps going
    place(s, 0.0f, 0.15f, 20.0f);
    obstacles.fixed = {Box(4.0f, 2.0f, 50.0f, 1.0f, 4.0f, 80.0f)};
    for (int i = 0; i < 90; ++i)
        step(s, none, source);
    CHECK(s.position.x < 3.0f && s.position.z > 15.0f && s.velocity.z > 8.0f);
    // The slide along it is kept for the sound until it is read, and the wheels show what they stand on
    CHECK(s.retail.hitSlide > 8.0f && s.retail.hitVector[2] > 0.0f);
    // At 10 m/s and more it throws sparks
    CHECK(s.retail.sparkSerial > 0u && s.retail.sparkMotion[2] >= 10.0f && s.retail.sparkPoint[0] > 2.0f);
    ClearRetailHit(&s.retail);
    CHECK(s.retail.hitSlide == 0.0f && s.retail.hitVector[2] == 0.0f);
    CHECK(s.retail.wheels[0].weights[SP_TARMAC] == 1.0f && s.retail.wheels[0].shownCompression > 0.0f);

    // A driver hit from ahead brakes, one hit from behind does not
    RetailVehicleDynamics hit;
    const float ahead[3] = {0.0f, 0.0f, 2.0f}, behind[3] = {0.0f, 0.0f, -2.0f};
    ShuntRetailVehicle(&hit, behind, false);
    CHECK(hit.shuntTime == 2.0f && hit.shuntBrakeTime == 0.0f);
    ShuntRetailVehicle(&hit, ahead, false);
    CHECK(hit.shuntTime == 2.0f && hit.shuntBrakeTime == 1.0f);
    ShuntRetailVehicle(&hit, ahead, true);
    CHECK(hit.shuntTime == 6.0f && hit.shuntBrakeTime == 5.0f);

    // Trunk: solid from the side, nothing to land on
    place(s, 0.0f, 0.0f, 15.0f);
    obstacles.fixed = {Box(0.0f, 0.0f, 15.0f, 0.3f, 0.0f, 0.0f)};
    obstacles.fixed[0].shape = RetailShape::kTree;
    for (int i = 0; i < 60; ++i)
        step(s, none, source);
    CHECK(s.position.z < 13.5f);
    // No pieces while the wait lasts
    place(s, 0.0f, 0.0f, 15.0f);
    s.retail.debrisCount = 0;
    s.retail.debrisWait = 10.0f;
    for (int i = 0; i < 60; ++i)
        step(s, none, source);
    CHECK(s.position.z < 13.5f && s.retail.debrisCount == 0);

    // A flat box carries the wheels
    place(s, 0.0f, 0.0f, 0.0f);
    s.retail.position[1] += 1.6f;
    obstacles.fixed = {Box(0.0f, 0.5f, 0.0f, 6.0f, 0.5f, 6.0f)};
    for (int i = 0; i < 240; ++i)
        step(s, none, source);
    CHECK(NearF(s.position.y, restHeight + 1.0f, 0.05f) && s.retail.up[1] > 0.99f);

    // The faces of a mesh stop it from the side they are wound for only, also when they are stored for both
    static const RetailTriangle kWall[3] = {{{-20.0f, -2.0f, 19.0f}, {20.0f, -2.0f, 19.0f}, {0.0f, 20.0f, 19.0f}},
                                            {{-20.0f, -2.0f, 19.0f}, {0.0f, 20.0f, 19.0f}, {20.0f, -2.0f, 19.0f}},
                                            {{0.0f, 20.0f, 19.0f}, {20.0f, -2.0f, 19.0f}, {-20.0f, -2.0f, 19.0f}}};
    const struct { const RetailTriangle* faces; int count; bool solid; } walls[] = {{kWall, 1, false}, {kWall + 1, 1, true}, {kWall, 3, true}};
    for (const auto& wall : walls)
    {
        place(s, 0.0f, 0.0f, 15.0f);
        obstacles.fixed = {RetailObstacle()};
        obstacles.fixed[0].id = 1000;
        obstacles.fixed[0].shape = RetailShape::kFaces;
        obstacles.fixed[0].faces = wall.faces;
        obstacles.fixed[0].faceCount = wall.count;
        furthest = 0.0f;
        for (int i = 0; i < 180; ++i)
        {
            step(s, none, source);
            furthest = std::max(furthest, s.position.z);
        }
        CHECK((furthest > 14.0f && furthest < 18.0f && s.damageNormalized > 0.0f) == wall.solid);
        CHECK(wall.solid || furthest > 22.0f);
    }

    // Into a standing car: momentum moves over, both are reported and damaged alike
    obstacles.fixed.clear();
    VehicleState other;
    place(s, 0.0f, 0.0f, 15.0f);
    place(other, 7.0f, 0.0f, 0.0f);
    VehicleStepBatch batch;
    bool touched = false;
    for (int i = 0; i < 18; ++i)
    {
        const float before = s.retail.velocity[2] + other.retail.velocity[2];
        batch.AddDriven(0, &s, &model, &spec, none, FlatTerrainFn, &terrain, &source);
        batch.AddDriven(1, &other, &model, &spec, none, FlatTerrainFn, &terrain, &source);
        batch.Run(1.0f / 60.0f);
        CHECK(std::fabs(s.retail.velocity[2] + other.retail.velocity[2] - before) < 0.6f); // Only the ground takes some
        if (s.retail.touchCount > 0 && other.retail.touchCount > 0)
            touched = s.retail.touches[0].id == 1 && other.retail.touches[0].id == 0;
    }
    CHECK(touched && other.velocity.z > 5.0f && s.velocity.z < 10.0f && s.velocity.z < other.velocity.z + 0.5f);
    CHECK(other.position.z - s.position.z > 3.0f);
    CHECK(s.damageNormalized > 0.0f && NearF(s.damageNormalized, other.damageNormalized, 1.0e-3f));

    // One that only moves along stops it like a wall
    place(s, 0.0f, 0.0f, 15.0f);
    place(other, 9.0f, 0.0f, 0.0f);
    obstacles.vehicles = {&other};
    for (int i = 0; i < 90; ++i)
        step(s, none, source);
    CHECK(s.position.z < 6.5f && s.damageNormalized > 0.0f);

    // Its own vehicle never stands in the way
    obstacles.vehicles = {&s};
    place(s, 0.0f, 0.0f, 0.0f);
    for (int i = 0; i < 120; ++i)
        step(s, gas, source);
    CHECK(s.speedMps > 5.0f && s.retail.touchCount == 0);
}

// 0x005CAF40: the drawn height of the front wheels takes value 64, that of the rear wheels value 63
void TestDrawnWheelHeight()
{
    FlatTerrainCtx terrain;
    VehicleModel model;
    VehicleSpecEntry spec = retail_test::CarSpec();
    VehicleState plain, moved;
    for (VehicleState* s : {&plain, &moved})
    {
        spec.retailParams[63] = s == &moved ? -0.3f : 0.0f;
        spec.retailParams[64] = s == &moved ? -0.5f : 0.0f;
        InitVehicleState(s, &model, {0.0f, 0.0f, 0.0f}, 0.0f, FlatTerrainFn, &terrain);
        for (int i = 0; i < 60; ++i)
            StepVehiclePhysicsWithSpec(s, &model, &spec, VehicleInput(), 1.0f / 60.0f, FlatTerrainFn, &terrain);
    }
    CHECK(NearF(plain.retail.position[1], moved.retail.position[1], 1.0e-4f)); // Only the picture depends on them
    for (int c = 0; c < 4; ++c)
        CHECK(NearF(moved.suspTravel[c] - plain.suspTravel[c], c < 2 ? -0.5f : -0.3f, 1.0e-3f));
}

// 0x0077F510: a cell of the collision ground whose edges are bent gets a corner in the middle of each edge
void TestBentGroundCells()
{
    struct Ridges // Between the corners of the 4 m cells
    {
        static float Height(float x) { return 0.3f * (1.0f - std::fabs(x - 4.0f * std::floor(x / 4.0f) - 2.0f) * 0.5f); }
        static void Sample(float x, float, float* y, Vec3f* normal, bool* onRoad, void*)
        {
            if (y)
                *y = Height(x);
            if (normal)
                *normal = {0.0f, 1.0f, 0.0f};
            if (onRoad)
                *onRoad = true;
        }
    };
    VehicleModel model;
    const VehicleSpecEntry spec = retail_test::CarSpec();
    VehicleInput parked;
    parked.handbrake = true;
    for (float x : {2.0f, 4.0f})
    {
        VehicleState s;
        InitVehicleState(&s, &model, {x, 0.0f, 1.0f}, 0.0f, &Ridges::Sample, nullptr);
        for (int i = 0; i < 30; ++i)
            StepVehiclePhysicsWithSpec(&s, &model, &spec, parked, 1.0f / 60.0f, &Ridges::Sample, nullptr);
        CHECK(NearF(s.retail.groundHeight, Ridges::Height(s.retail.position[0]), 0.01f));
    }
}

// Collision cells kept from step to step change nothing but the number of questions, and another ground gets its own
void TestKeptGroundCells()
{
    struct Hills
    {
        float lift = 0.0f;
        int asked = 0;
        static void Sample(float x, float z, float* y, Vec3f* normal, bool* onRoad, void* user)
        {
            Hills& hills = *static_cast<Hills*>(user);
            ++hills.asked;
            if (y)
                *y = hills.lift + 0.4f * std::sin(0.5f * x) * std::sin(0.3f * z);
            if (normal)
                *normal = {0.0f, 1.0f, 0.0f};
            if (onRoad)
                *onRoad = true;
        }
    };
    VehicleModel model;
    const VehicleSpecEntry spec = retail_test::CarSpec();
    VehicleInput gas;
    gas.throttle = 1.0f;
    gas.steer = 0.3f;
    RetailSurfaceBlend blend;
    blend.weights[SP_TARMAC] = 1.0f;
    Hills hills;
    const auto drive = [&](uint32_t groundId)
    {
        VehicleState s;
        RetailSurfaceSource source = UniformRetailSurface(&blend);
        source.groundId = groundId;
        hills.asked = 0;
        InitVehicleState(&s, &model, {1.0f, hills.lift, 1.0f}, 0.0f, &Hills::Sample, &hills);
        for (int i = 0; i < 180; ++i)
            StepVehiclePhysicsWithSpec(&s, &model, &spec, gas, 1.0f / 60.0f, &Hills::Sample, &hills, &source);
        return s;
    };
    const auto same = [](const VehicleState& a, const VehicleState& b)
    {
        return std::memcmp(a.retail.position, b.retail.position, sizeof(a.retail.position)) == 0 &&
               std::memcmp(a.retail.velocity, b.retail.velocity, sizeof(a.retail.velocity)) == 0 &&
               std::memcmp(a.retail.orientation, b.retail.orientation, sizeof(a.retail.orientation)) == 0;
    };
    const VehicleState plain = drive(0u);
    const int asked = hills.asked;
    CHECK(plain.retail.position[2] > 5.0f);
    CHECK(same(plain, drive(1000001u)) && hills.asked < asked);
    hills.lift = 20.0f;
    const VehicleState lifted = drive(0u);
    CHECK(!same(plain, lifted) && same(lifted, drive(1000002u)));
}

void TestRetailAssetsIfPresent()
{
    const std::string rootText = RetailRoot();
    const char* root = rootText.c_str();
    platform::Vfs vfs(root);
    if (!vfs.FileExists("Param/VehiclesParam.tsc"))
    {
        std::printf("[SKIP] Retail fuel-game assets not present at %s\n", root);
        return;
    }

    VehicleSpecDatabase db;
    CHECK(LoadVehicleSpecDatabaseFromDir(root, &db));
    std::printf("[INFO] Retail DB: params=%u defs=%u entries=%zu colors=%u unlocks=%u\n",
                db.paramBlockCount, db.defEntryCount, db.entries.size(),
                db.totalColorCount, db.unlockRuleCount);

    CHECK(db.paramBlockCount == 83u);
    CHECK(db.defEntryCount == 83u);
    CHECK(db.entries.size() == 83u);
    CHECK(db.totalColorCount == 800u);
    CHECK(db.unlockRuleCount == 62u);

    const VehicleSpecEntry* buggy  = db.GetEntry(db.FindEntryByMeshId("MESH_ID_BUGGY_OFF_3"));
    const VehicleSpecEntry* muscle = db.GetEntry(db.FindEntryByMeshId("MESH_ID_MUSCLE_ROAD_6"));
    const VehicleSpecEntry* truck  = db.GetEntry(db.FindEntryByMeshId("MESH_ID_TRUCK_OFF_2"));
    CHECK(buggy  != nullptr && buggy->hasPhysics  && buggy->hasDef);
    CHECK(muscle != nullptr && muscle->hasPhysics && muscle->hasDef && muscle->hasUnlockRule);
    CHECK(truck  != nullptr && truck->hasPhysics  && truck->hasDef  && truck->hasUnlockRule);
    CHECK(NearF(buggy->physics.massKg, 950.0f));
    CHECK(NearF(buggy->physics.frontWheelRadius, 0.365f));
    CHECK(NearF(buggy->physics.topSpeedKmh, buggy->retailParams[619]) && buggy->physics.topSpeedKmh > 100.0f);
    CHECK(NearF(buggy->physics.redlineRpm, 7000.0f));
    CHECK(NearF(buggy->physics.idleRpm, 2000.0f));
    CHECK(buggy->physics.gearCount == 4u);
    CHECK(NearF(buggy->retailParams[71], 0.38f));
    CHECK(NearF(buggy->retailParams[246 + SP_FLATSAND], 0.65f));
    CHECK(NearF(muscle->retailParams[246 + SP_FLATSAND], 0.35f));
    CHECK(NearF(truck->retailParams[246 + SP_FLATSAND], 0.75f));
    CHECK(muscle->liveries.size() >= 8u);
    CHECK(muscle->terrainType == "ROAD");
    CHECK(truck->terrainType == "OFF");
    CHECK(truck->physics.massKg > muscle->physics.massKg);

    // Match DATAS/VEH.DPC (5 vehicles) and DATAS/P_MOTO.DPC (1 bike)
    std::string vehDpcPath;
    if (vfs.ResolvePath("DATAS/VEH.DPC", &vehDpcPath))
    {
        DpcScene vehScene;
        VehicleCatalog vehCat;
        CHECK(LoadDpcSceneFromFile(vehDpcPath.c_str(), &vehScene));
        CHECK(BuildVehicleCatalog(vehScene, &vehCat));
        std::printf("[INFO] VEH.DPC catalog count = %zu\n", vehCat.vehicles.size());
        CHECK(vehCat.vehicles.size() == 5u);

        std::vector<int32_t> idxs;
        const uint32_t matched = MatchVehicleCatalogToSpecs(vehScene, vehCat, db, &idxs);
        CHECK(matched == vehCat.vehicles.size());
        std::set<int32_t> unique;
        for (size_t i = 0; i < idxs.size(); ++i)
        {
            CHECK(idxs[i] >= 0 && static_cast<size_t>(idxs[i]) < db.entries.size());
            unique.insert(idxs[i]);
            std::printf("  VEH[%zu] -> %s (%s/%s, r=%.2f)\n",
                        i, db.entries[static_cast<size_t>(idxs[i])].meshId.c_str(),
                        db.entries[static_cast<size_t>(idxs[i])].vehClass.c_str(),
                        db.entries[static_cast<size_t>(idxs[i])].terrainType.c_str(),
                        vehCat.vehicles[i].wheelRadius);
        }
        CHECK(unique.size() == idxs.size());
    }

    std::string motoDpcPath;
    if (vfs.ResolvePath("DATAS/P_MOTO.DPC", &motoDpcPath))
    {
        DpcScene motoScene;
        VehicleCatalog motoCat;
        CHECK(LoadDpcSceneFromFile(motoDpcPath.c_str(), &motoScene));
        CHECK(BuildVehicleCatalog(motoScene, &motoCat));
        std::printf("[INFO] P_MOTO.DPC catalog count = %zu\n", motoCat.vehicles.size());
        CHECK(motoCat.vehicles.size() == 1u);

        std::vector<int32_t> idxs;
        const uint32_t matched = MatchVehicleCatalogToSpecs(motoScene, motoCat, db, &idxs);
        CHECK(matched == 1u);
        CHECK(idxs[0] >= 0);
        const VehicleSpecEntry* matchedMoto = db.GetEntry(idxs[0]);
        CHECK(matchedMoto != nullptr && matchedMoto->vehClass == "BIKE");
        std::printf("  MOTO[0] -> %s (%s/%s)\n",
                    matchedMoto->meshId.c_str(), matchedMoto->vehClass.c_str(), matchedMoto->terrainType.c_str());
    }
}

} // namespace

int main()
{
    TestSyntheticParsers();
    TestSyntheticMatcherAndPhysics();
    TestTrailBesideProps();
    TestWreckAndReset();
    TestDrawnWheelHeight();
    TestBentGroundCells();
    TestKeptGroundCells();
    TestObstacles();
    TestRetailAssetsIfPresent();

    if (g_failures > 0)
    {
        std::fprintf(stderr, "FAILED: %d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("ALL vehicle_specs_test checks passed!\n");
    return 0;
}
