// tests/ingame_vehicle_test.cpp
//
// Host unit tests for Stage E4a (fuelgx/ingame_vehicle.h):
//   1. Synthetic portable tests for PadState->VehicleInput mapping, synthetic Skel_Z + SkinPc_Z
//      hierarchical bone-palette skinning & slot-19 packing, MVehicle_G off-road driving physics
//      (0 -> >60 km/h acceleration, automatic 5-speed gearbox, speed-sensitive Ackermann steering,
//      braking + reverse engagement, sloped/bumpy terrain pitch/roll/suspension stability, and
//      pure-pursuit road autopilot), and the player camera's views, matrices and Camera_Z / ViewportRecord integration
//      (its motion: retail_camera_test.cpp).
//   2. Live read-only runtime verification against retail DATAS/VEH.DPC and DATAS/P_MOTO.DPC
//      (skipping cleanly with exit 0 when retail archives are absent).
//
// Strictly ZERO retail game bytes, strings, or asset literals are embedded in this file.

#include "fuelgx/ingame_vehicle.h"
#include "retail_test_vehicle.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>

#include <string>
#include <vector>
#include "retail_path.h"

namespace
{

const fuelgx::VehicleSpecEntry kCar = retail_test::CarSpec();
const fuelgx::VehicleSpecEntry kBike = retail_test::BikeSpec();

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

std::string ResolveRetailDataRoot()
{
    if (const char* env = std::getenv("FUEL_GAME_DIR"))
    {
        if (env[0] != '\0')
            return std::string(env) + "/DATAS";
    }
    if (const char* home = std::getenv("HOME"))
    {
        const std::string candidate = std::string(home) + "/Projects/fuel-game/DATAS";
        struct stat st;
        if (stat(candidate.c_str(), &st) == 0 && S_ISDIR(st.st_mode))
            return candidate;
    }
    return RetailPath("DATAS");
}

bool IsFiniteVec3(const Vec3f& v)
{
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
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

float Len3(const Vec3f& v)
{
    return std::sqrt(Dot3(v, v));
}

Mat4 Multiply4(const Mat4& a, const Mat4& b)
{
    Mat4 c = {};
    for (int r = 0; r < 4; ++r)
    {
        for (int col = 0; col < 4; ++col)
        {
            c.m[r * 4 + col] = a.m[r * 4 + 0] * b.m[0 * 4 + col] +
                               a.m[r * 4 + 1] * b.m[1 * 4 + col] +
                               a.m[r * 4 + 2] * b.m[2 * 4 + col] +
                               a.m[r * 4 + 3] * b.m[3 * 4 + col];
        }
    }
    return c;
}

Vec3f TransformPointMat4(const Vec3f& p, const Mat4& m)
{
    return {
        p.x * m.m[0] + p.y * m.m[4] + p.z * m.m[8]  + m.m[12],
        p.x * m.m[1] + p.y * m.m[5] + p.z * m.m[9]  + m.m[13],
        p.x * m.m[2] + p.y * m.m[6] + p.z * m.m[10] + m.m[14],
    };
}

// ---- Terrain callbacks for synthetic physics & camera tests ---------------------------------------------------------

void FlatRoadTerrain(float, float, float* outY, Vec3f* outNormal, bool* outOnRoad, void*)
{
    if (outY) *outY = 0.0f;
    if (outNormal) *outNormal = {0.0f, 1.0f, 0.0f};
    if (outOnRoad) *outOnRoad = true;
}

struct SlopeTerrainParams
{
    float slopeZ = 0.14f;
    float slopeX = 0.08f;
    float baseH  = 12.0f;
    float rippleAmp = 0.03f;
    bool onRoad  = false;
};

void SlopedDirtTerrain(float x, float z, float* outY, Vec3f* outNormal, bool* outOnRoad, void* user)
{
    const SlopeTerrainParams* p = static_cast<const SlopeTerrainParams*>(user);
    const float sz = p ? p->slopeZ : 0.14f;
    const float sx = p ? p->slopeX : 0.08f;
    const float bh = p ? p->baseH  : 0.0f;
    const float ra = p ? p->rippleAmp : 0.03f;
    const float ripple = ra * std::sin(z * 1.1f) * std::cos(x * 1.3f);
    if (outY)
        *outY = bh + sz * z + sx * x + ripple;
    if (outNormal)
    {
        const Vec3f rawN = {-sx, 1.0f, -sz};
        const float inv = 1.0f / Len3(rawN);
        *outNormal = {rawN.x * inv, rawN.y * inv, rawN.z * inv};
    }
    if (outOnRoad)
        *outOnRoad = p ? p->onRoad : false;
}

// ---- Test 1: PadState -> VehicleInput mapping -----------------------------------------------------------------------

void TestPadInputMapping()
{
    platform::PadState pad;
    pad.connected = true;

    // The left stick is linear like in the original; its Y axis is pitchInput.
    pad.lx = 0.5f;
    pad.ly = 0.65f; // pull back -> positive pitchInput (wheelie / nose-up)
    pad.held = platform::kPadR1;
    VehicleInput in = BuildVehicleInputFromPad(pad);
    CHECK(in.throttle == 1.0f && in.brake == 0.0f, "R1 should map to full throttle");
    CHECK(std::fabs(in.steer + 0.5f) < 1.0e-6f, "Half stick right (lx=0.5) should steer half (got %.3f)", in.steer);
    CHECK(std::fabs(in.pitchInput - 0.65f) < 1.0e-4f, "Left stick Y should map to pitchInput (got %.3f)", in.pitchInput);

    // The PlayStation 3 assignment: Square handbrake, Triangle back to the track, Circle 3D GPS.
    pad.held = platform::kPadConfirm | platform::kPadLeft | platform::kPadSquare;
    in = BuildVehicleInputFromPad(pad);
    CHECK(in.throttle == 1.0f && in.handbrake && in.brake == 0.0f && !in.resetToTrack, "Square is the handbrake only");

    pad.held = platform::kPadTriangle;
    in = BuildVehicleInputFromPad(pad);
    CHECK(in.resetToTrack && !in.handbrake, "Triangle puts the vehicle back");

    pad.held = platform::kPadTriangle | platform::kPadL1;
    in = BuildVehicleInputFromPad(pad);
    CHECK(in.resetToTrack && in.brake == 1.0f, "Triangle also works while braking or reversing");

    pad.held = platform::kPadL1 | platform::kPadSquare;
    in = BuildVehicleInputFromPad(pad);
    CHECK(in.handbrake && in.brake == 1.0f, "brake and handbrake together");

    pad.held = platform::kPadBack;
    pad.pressed = platform::kPadBack;
    in = BuildVehicleInputFromPad(pad);
    CHECK(!in.handbrake && !in.resetToTrack && in.brake == 0.0f, "Circle does not drive");
    CHECK(GpsTogglePressed(pad), "Circle turns the 3D GPS");
    pad.held |= platform::kPadL1;
    CHECK(GpsTogglePressed(pad), "also while braking");
    pad.pressed = 0;
    CHECK(!GpsTogglePressed(pad), "a held Circle does not turn it again");

    pad.held = platform::kPadSelect;
    in = BuildVehicleInputFromPad(pad);
    CHECK(!in.resetToTrack, "Select opens the map, it does not put the vehicle back");

    // A button that left a menu counts only after it was let go.
    DrivePad drive;
    platform::PadState menu;
    menu.held = menu.pressed = platform::kPadBack | platform::kPadTriangle | platform::kPadConfirm;
    drive.Away(menu);
    menu.pressed = 0u;
    platform::PadState ride = drive.Ride(menu);
    CHECK(ride.held == platform::kPadConfirm && !BuildVehicleInputFromPad(ride).resetToTrack,
          "held Circle and Triangle are ignored, Cross drives");
    menu.held = platform::kPadConfirm;
    drive.Ride(menu);
    menu.held = menu.pressed = platform::kPadBack | platform::kPadTriangle;
    ride = drive.Ride(menu);
    CHECK(GpsTogglePressed(ride) && BuildVehicleInputFromPad(ride).resetToTrack, "after a release they act");

    // START + SELECT together do nothing in a player's game, and neither acts alone until it was let go.
    {
        const auto press = [](uint32_t buttons, uint32_t before) {
            platform::PadState pad;
            pad.held = buttons;
            pad.pressed = buttons & ~before;
            return pad;
        };
        const uint32_t start = platform::kPadStart, cross = platform::kPadConfirm;
        const auto seen = [](const platform::PadState& pad) { return (pad.held | pad.pressed) != 0u; };
        FirstStart early; // at the title, held into the menu
        CHECK(!seen(early.Without(press(start, 0u), false)) && !seen(early.Without(press(start, start), true)), "START at the title does nothing");
        early.Without(press(0u, start), true);
        CHECK(early.Without(press(start, 0u), true).WasPressed(platform::kPadStart), "the second START counts");
        FirstStart late; // Cross at the title is not the menu's
        late.Without(press(cross, 0u), false);
        CHECK(!seen(late.Without(press(start, 0u), true)), "START in the menu nobody has used");
        FirstStart used;
        CHECK(used.Without(press(cross, 0u), true).WasPressed(platform::kPadConfirm), "Cross counts at once");
        CHECK(seen(used.Without(press(start, 0u), true)), "START in the menu that was used");
        FirstStart ride;
        ride.End();
        CHECK(seen(ride.Without(press(start, 0u), true)), "START after the camp was left");
    }
    QuitPair pair;
    platform::PadState both;
    both.held = both.pressed = platform::kPadStart;
    CHECK(pair.Without(both).pressed == platform::kPadStart, "START alone is START");
    both.held = platform::kPadStart | platform::kPadSelect | platform::kPadR1;
    both.pressed = platform::kPadSelect | platform::kPadR1;
    CHECK(QuitPair::Held(both), "the pair is seen on the real pad");
    platform::PadState own = pair.Without(both);
    CHECK(own.held == platform::kPadR1 && own.pressed == platform::kPadR1, "the pair is dropped, R stays");
    both.held = platform::kPadSelect;
    both.pressed = 0u;
    CHECK(pair.Without(both).held == 0u, "the one still held stays dropped");
    both.held = both.pressed = platform::kPadStart | platform::kPadSelect;
    pair.Without(both);
    both.held = both.pressed = 0u;
    pair.Without(both);
    both.held = both.pressed = platform::kPadSelect;
    CHECK(pair.Without(both).pressed == platform::kPadSelect, "after a release SELECT acts again");
}

// ---- Test 2: Synthetic Skel_Z + SkinPc_Z vehicle catalog & slot-19 skinning ----------------------------------------

void AppendSkinnedVertex4(std::vector<uint8_t>* bytes, const Vec3f& pos, int palSlot)
{
    uint8_t raw[60];
    std::memset(raw, 0, sizeof(raw));
    std::memcpy(raw + 0, &pos, 12);
    const float matids[4] = {static_cast<float>(palSlot * 6), 0.0f, 0.0f, 0.0f};
    const float weights[4] = {1.0f, 0.0f, 0.0f, 0.0f};
    std::memcpy(raw + 28, matids, 16);
    std::memcpy(raw + 44, weights, 16);
    bytes->insert(bytes->end(), raw, raw + sizeof(raw));
}

void TestSyntheticCatalogAndSkinning()
{
    // Build a synthetic 4-wheel skinned buggy scene (SOL + HIPS + 4 corner wheel bones).
    DpcScene scene;
    DpcSkel skel;
    skel.linkId = 100u;
    skel.bodyLoaded = true;
    skel.bones.resize(6);

    const Vec3f hubs[6] = {
        { 0.00f, 0.00f,  0.00f}, // 0: SOL
        { 0.00f, 0.00f,  0.00f}, // 1: HIPS
        { 0.85f, 0.38f,  1.35f}, // 2: FL wheel
        {-0.85f, 0.38f,  1.35f}, // 3: FR wheel
        { 0.85f, 0.38f, -1.35f}, // 4: RL wheel
        {-0.85f, 0.38f, -1.35f}, // 5: RR wheel
    };
    const uint32_t crcs[6] = {
        kBoneCrcSol, kBoneCrcHips, kBoneCrcLeftHand, kBoneCrcRightHand, kBoneCrcLeftFoot, kBoneCrcRightFoot,
    };

    for (int b = 0; b < 6; ++b)
    {
        DpcSkelBone& bone = skel.bones[static_cast<size_t>(b)];
        bone.nameCrc = crcs[b];
        bone.parentIndex = (b == 0) ? -1 : ((b == 1) ? 0 : 1);
        float loc[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, hubs[b].x, hubs[b].y, hubs[b].z, 1};
        float inv[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, -hubs[b].x, -hubs[b].y, -hubs[b].z, 1};
        std::memcpy(bone.localMatrix, loc, sizeof(loc));
        std::memcpy(bone.inverseBindMatrix, inv, sizeof(inv));
    }
    scene.skels.push_back(skel);

    DpcMesh mesh;
    mesh.linkId = 200u;
    mesh.bodyLoaded = true;
    mesh.vbs.resize(1);
    mesh.ibs.resize(1);
    DpcVertexStream& vb = mesh.vbs[0];
    vb.stride = 60u;

    // 8 chassis box corners (palSlot 0 -> HIPS) + 4 wheel quad rings (palSlots 1..4 -> FL, FR, RL, RR).
    const Vec3f chassisPts[8] = {
        {-0.75f, 0.25f, -1.90f}, { 0.75f, 0.25f, -1.90f}, {-0.75f, 1.35f, -1.90f}, { 0.75f, 1.35f, -1.90f},
        {-0.75f, 0.25f,  1.95f}, { 0.75f, 0.25f,  1.95f}, {-0.75f, 1.35f,  1.95f}, { 0.75f, 1.35f,  1.95f},
    };
    for (int i = 0; i < 8; ++i)
        AppendSkinnedVertex4(&vb.bytes, chassisPts[i], 0);

    const float wheelR = 0.38f;
    for (int w = 0; w < 4; ++w)
    {
        const Vec3f h = hubs[2 + w];
        AppendSkinnedVertex4(&vb.bytes, {h.x, h.y + wheelR, h.z}, 1 + w); // top
        AppendSkinnedVertex4(&vb.bytes, {h.x, h.y - wheelR, h.z}, 1 + w); // bottom (y = 0.0f)
        AppendSkinnedVertex4(&vb.bytes, {h.x, h.y, h.z + wheelR}, 1 + w); // front
        AppendSkinnedVertex4(&vb.bytes, {h.x, h.y, h.z - wheelR}, 1 + w); // rear
    }
    vb.vertexCount = static_cast<uint32_t>(vb.bytes.size() / vb.stride);

    DpcIndexStream& ib = mesh.ibs[0];
    for (uint16_t v = 0; v + 2 < static_cast<uint16_t>(vb.vertexCount); ++v)
    {
        ib.indices.push_back(v);
        ib.indices.push_back(static_cast<uint16_t>(v + 1u));
        ib.indices.push_back(static_cast<uint16_t>(v + 2u));
    }
    ib.indexCount = static_cast<uint32_t>(ib.indices.size());

    DpcDrawGroup dg;
    dg.vbIndex = 0;
    dg.ibIndex = 0;
    dg.primType = PrimitiveTriangleList;
    dg.shaderId = 4u;
    dg.numVertices = vb.vertexCount;
    dg.startIndex = 0;
    dg.primCount = ib.indexCount / 3u;
    dg.stride = 60u;
    mesh.groups.push_back(dg);
    mesh.bboxMin = {-0.85f, 0.00f, -1.90f};
    mesh.bboxMax = { 0.85f, 1.35f,  1.95f};
    mesh.hasBounds = true;
    scene.meshes.push_back(mesh);

    DpcSkin skin;
    skin.linkId = 300u;
    skin.header.datasLinkId = skel.linkId;
    skin.bodyLoaded = true;
    skin.meshLinkIds.push_back(mesh.linkId);
    DpcSkinMeshBinding bind;
    bind.meshLinkId = mesh.linkId;
    DpcSkinSection sec;
    for (int k = 0; k < 21; ++k)
        sec.bonePalette[k] = -1;
    sec.bonePalette[0] = static_cast<int32_t>(kBoneCrcHips);
    sec.bonePalette[1] = static_cast<int32_t>(kBoneCrcLeftHand);  // FL
    sec.bonePalette[2] = static_cast<int32_t>(kBoneCrcRightHand); // FR
    sec.bonePalette[3] = static_cast<int32_t>(kBoneCrcLeftFoot);  // RL
    sec.bonePalette[4] = static_cast<int32_t>(kBoneCrcRightFoot); // RR
    sec.bonePalette[5] = -2;
    bind.sections.push_back(sec);
    skin.bindings.push_back(bind);
    scene.skins.push_back(skin);

    DpcLod lod;
    lod.linkId = 400u;
    lod.bodyLoaded = true;
    lod.partLinkIds.push_back(skin.linkId);
    scene.lods.push_back(lod);

    VehicleCatalog cat;
    CHECK(BuildVehicleCatalog(scene, &cat) && cat.vehicles.size() == 1u, "Synthetic catalog should have 1 vehicle");
    const VehicleModel& vm = cat.vehicles[0];
    CHECK(!vm.isTwoWheeler && vm.usesSkinning, "Synthetic buggy should be a 4-wheel skinned vehicle");
    CHECK(std::fabs(vm.wheelbase - 2.70f) < 1.0e-3f, "Wheelbase expected 2.70 m (got %.3f)", vm.wheelbase);
    CHECK(std::fabs(vm.trackWidth - 1.70f) < 1.0e-3f, "Track width expected 1.70 m (got %.3f)", vm.trackWidth);
    CHECK(std::fabs(vm.wheelRadius - 0.38f) < 1.0e-3f, "Wheel radius expected 0.38 m (got %.3f)", vm.wheelRadius);
    CHECK(vm.wheelSpinBones[0] == 2 && vm.wheelSpinBones[1] == 3 &&
          vm.wheelSpinBones[2] == 4 && vm.wheelSpinBones[3] == 5,
          "All 4 corner wheel-spin bones must classify cleanly");
    CHECK(vm.steerBones[0] == 2 && vm.steerBones[1] == 3 && vm.steerBones[2] == -1 && vm.steerBones[3] == -1,
          "Only front wheels should be classified as steering bones");

    // Verify rest-pose skinning equals Identity.
    Mat4 skinMats[6] = {};
    const float zero4[kVehicleMaxWheels] = {0, 0, 0, 0};
    CHECK(EvalVehicleBonePalette(vm, &scene.skels[0], 0.0f, zero4, zero4, skinMats), "Eval rest pose");
    Mat4 pal21[kMaxVehicleBonePalette];
    ResolveSectionBonePalette21(vm, 0u, 0u, skinMats, 6u, pal21);
    alignas(16) uint8_t slot19[0x10 + 126 * 16] = {};
    PackBonePaletteToSlot19(pal21, slot19);

    for (uint32_t vi = 0; vi < vb.vertexCount; ++vi)
    {
        const uint8_t* raw = vb.bytes.data() + vi * vb.stride;
        Vec3f bp = {};
        std::memcpy(&bp, raw, 12);
        const Vec3f sp = TransformVertexBySlot19(slot19, bp, 4u, raw);
        CHECK(Len3({sp.x - bp.x, sp.y - bp.y, sp.z - bp.z}) < 1.0e-5f,
              "Rest-pose slot-19 transform must preserve bind vertex %u", vi);
    }

    // Verify 90-deg forward wheel spin + left steering + +0.10 m FL suspension compression:
    // FL top vertex (hub + (0, +R, 0)) rotated +90 deg around X -> (0, 0, +R), steered +90 deg around Y -> (+R, 0, 0),
    // lifted +0.10 m -> hub + (+R, +0.10, 0)!
    const float spin90[kVehicleMaxWheels] = {1.57079633f, 0.0f, 0.0f, 0.0f};
    const float susp10[kVehicleMaxWheels] = {0.10f, 0.0f, 0.0f, 0.0f};
    CHECK(EvalVehicleBonePalette(vm, &scene.skels[0], 1.57079633f, spin90, susp10, skinMats), "Eval articulated pose");
    ResolveSectionBonePalette21(vm, 0u, 0u, skinMats, 6u, pal21);
    PackBonePaletteToSlot19(pal21, slot19);

    const uint8_t* flTopRaw = vb.bytes.data() + 8u * vb.stride;
    Vec3f flTopBind = {};
    std::memcpy(&flTopBind, flTopRaw, 12);
    const Vec3f flTopSkinned = TransformVertexBySlot19(slot19, flTopBind, 4u, flTopRaw);
    const Vec3f expectedFlTop = {hubs[2].x + wheelR, hubs[2].y + 0.10f, hubs[2].z};
    CHECK(Len3({flTopSkinned.x - expectedFlTop.x,
                flTopSkinned.y - expectedFlTop.y,
                flTopSkinned.z - expectedFlTop.z}) < 1.0e-4f,
          "FL top tire vertex should spin forward, steer left (+X), and compress +0.10 m (got %.3f,%.3f,%.3f vs %.3f,%.3f,%.3f)",
          flTopSkinned.x, flTopSkinned.y, flTopSkinned.z,
          expectedFlTop.x, expectedFlTop.y, expectedFlTop.z);

    // Verify groundClearanceOffsetY places tire bottoms exactly on flat terrainY = 7.5 m.
    VehicleState st;
    SlopeTerrainParams flatAt7{0.0f, 0.0f, 7.5f, 0.0f, true};
    InitVehicleState(&st, &vm, {10.0f, 0.0f, 20.0f}, 0.0f, &SlopedDirtTerrain, &flatAt7);
    const Mat4 worldM = BuildVehicleChassisWorldMatrix(vm, st);
    const Vec3f worldTireBottom = TransformPointMat4({-0.85f, vm.bboxMin.y, 1.35f}, worldM);
    CHECK(std::fabs(worldTireBottom.y - 7.5f) < 1.0e-3f,
          "Tire bottom must rest cleanly on terrainY=7.5 (got %.4f)", worldTireBottom.y);
}

// ---- Test 3: Off-road driving physics (accel, gears, steering, braking/reverse, slope, autopilot) -------------------

void TestDrivingPhysicsAndAutopilot()
{
    VehicleModel carModel;
    carModel.wheelbase = 2.65f;
    carModel.trackWidth = 1.72f;
    carModel.wheelRadius = 0.39f;
    carModel.isTwoWheeler = false;
    carModel.groundClearanceOffsetY = 0.35f;

    // 1. Straight-line acceleration 0 -> > 60 km/h (and > 100 km/h) through automatic 5-speed gearbox.
    VehicleState st;
    InitVehicleState(&st, &carModel, {0.0f, 0.0f, 0.0f}, 0.0f, &FlatRoadTerrain, nullptr);
    VehicleInput fullThrottle;
    fullThrottle.throttle = 1.0f;

    int maxGearSeen = st.gear;
    bool rpmAlwaysValid = true;
    for (int f = 0; f < 240; ++f) // 4.0 seconds at 60 Hz
    {
        StepVehiclePhysicsWithSpec(&st, &carModel, &kCar, fullThrottle, 1.0f / 60.0f, &FlatRoadTerrain, nullptr);
        if (st.gear > maxGearSeen)
            maxGearSeen = st.gear;
        if (!(st.rpm >= 1000.0f && st.rpm <= 7800.0f) || !std::isfinite(st.rpm))
            rpmAlwaysValid = false;
    }
    CHECK(st.speedKmh > 60.0f, "Vehicle must accelerate past 60 km/h in 4s (reached %.1f km/h)", st.speedKmh);
    CHECK(maxGearSeen >= 3, "Automatic gearbox must upshift past gear 3 (max gear=%d)", maxGearSeen);
    CHECK(rpmAlwaysValid, "Engine RPM must stay within [1000..7800]");
    CHECK(st.wheelSpinRad[0] > 40.0f && st.wheelSpinRad[2] > 40.0f,
          "Front and rear wheels must accumulate positive forward axle spin");
    CHECK(st.position.z > 40.0f && std::fabs(st.position.x) < 0.05f,
          "Zero-steer acceleration should track straight along +Z");

    // 2. Braking to rest and engaging Reverse cleanly, then returning to Forward gear 1.
    VehicleInput fullBrake;
    fullBrake.brake = 1.0f;
    for (int f = 0; f < 240; ++f)
        StepVehiclePhysicsWithSpec(&st, &carModel, &kCar, fullBrake, 1.0f / 60.0f, &FlatRoadTerrain, nullptr);
    CHECK(st.reversing && st.gear == -1 && st.speedKmh < -15.0f,
          "Holding brake should stop vehicle and engage Reverse gear -1 (gear=%d, speed=%.1f km/h)",
          st.gear, st.speedKmh);

    for (int f = 0; f < 120; ++f)
        StepVehiclePhysicsWithSpec(&st, &carModel, &kCar, fullThrottle, 1.0f / 60.0f, &FlatRoadTerrain, nullptr);
    CHECK(!st.reversing && st.gear >= 1 && st.speedKmh > 15.0f,
          "Pressing throttle from reverse should transition cleanly back to forward gear (gear=%d, speed=%.1f km/h)",
          st.gear, st.speedKmh);

    // 4. Left steering turn arc + motorcycle lean vs 4-wheel roll.
    VehicleModel bikeModel = carModel;
    bikeModel.isTwoWheeler = true;
    bikeModel.trackWidth = 0.22f;
    bikeModel.wheelbase = 1.48f;

    VehicleState turnCar, turnBike;
    InitVehicleState(&turnCar, &carModel, {0.0f, 0.0f, 0.0f}, 0.0f, &FlatRoadTerrain, nullptr);
    InitVehicleState(&turnBike, &bikeModel, {0.0f, 0.0f, 0.0f}, 0.0f, &FlatRoadTerrain, nullptr);
    VehicleInput turnLeft;
    turnLeft.throttle = 0.75f;
    turnLeft.steer = 0.80f;
    for (int f = 0; f < 120; ++f)
    {
        StepVehiclePhysicsWithSpec(&turnCar, &carModel, &kCar, turnLeft, 1.0f / 60.0f, &FlatRoadTerrain, nullptr);
        StepVehiclePhysicsWithSpec(&turnBike, &bikeModel, &kBike, turnLeft, 1.0f / 60.0f, &FlatRoadTerrain, nullptr);
    }
    CHECK(turnCar.headingRad > 0.45f && turnCar.position.x > 3.0f,
          "Left steer must curve the vehicle (heading south) into +X = east with increasing yaw (x=%.2f, yaw=%.2f)",
          turnCar.position.x, turnCar.headingRad);
    CHECK(turnBike.bikeLeanRad > 0.05f && turnCar.bikeLeanRad == 0.0f,
          "2-wheeler must lean into left turn (towards +X) (bikeLean=%.3f rad)", turnBike.bikeLeanRad);

    // 5. Sloped & bumpy dirt terrain pitch/roll alignment and suspension stability.
    SlopeTerrainParams slope{0.15f, 0.09f, 5.0f, 0.03f, false};
    VehicleState hillSt;
    InitVehicleState(&hillSt, &carModel, {0.0f, 0.0f, 0.0f}, 0.0f, &SlopedDirtTerrain, &slope);
    hillSt.position.y += 1.2f; // Drop onto sloped dirt to test airborne -> suspension landing absorption
    VehicleInput climbIn;
    climbIn.throttle = 0.85f;
    for (int f = 0; f < 180; ++f)
        StepVehiclePhysicsWithSpec(&hillSt, &carModel, &kCar, climbIn, 1.0f / 60.0f, &SlopedDirtTerrain, &slope);

    CHECK(IsFiniteVec3(hillSt.position) && IsFiniteVec3(hillSt.up),
          "Sloped dirt driving must stay finite");
    CHECK(hillSt.pitchRad > 0.10f && hillSt.pitchRad < 0.30f,
          "Climbing +15%% grade must pitch chassis nose up (pitch=%.3f rad)", hillSt.pitchRad);
    CHECK(std::fabs(hillSt.rollRad) > 0.03f && std::fabs(hillSt.rollRad) < 0.25f,
          "Cross-slope must tilt chassis roll boundedly (roll=%.3f rad)", hillSt.rollRad);
    CHECK(std::fabs(Len3(hillSt.left) - 1.0f) < 1.0e-4f &&
          std::fabs(Len3(hillSt.up) - 1.0f) < 1.0e-4f &&
          std::fabs(Len3(hillSt.forward) - 1.0f) < 1.0e-4f &&
          std::fabs(Dot3(hillSt.left, hillSt.up)) < 1.0e-4f &&
          std::fabs(Dot3(hillSt.up, hillSt.forward)) < 1.0e-4f,
          "Chassis orientation basis must remain orthonormal on 3D slopes");

    // 6. Pure-pursuit road autopilot navigating an S-curve waypoint chain.
    const Vec3f waypoints[6] = {
        {  0.0f, 0.0f,  35.0f},
        { 14.0f, 0.0f,  70.0f},
        { 26.0f, 0.0f, 105.0f},
        { 14.0f, 0.0f, 145.0f},
        { -6.0f, 0.0f, 185.0f},
        {  0.0f, 0.0f, 230.0f},
    };
    VehicleState autoSt;
    InitVehicleState(&autoSt, &carModel, {0.0f, 0.0f, 0.0f}, 0.0f, &FlatRoadTerrain, nullptr);
    size_t wpIdx = 0;
    for (int f = 0; f < 1200 && wpIdx < 5u; ++f)
    {
        const Vec3f& tgt  = waypoints[wpIdx];
        const Vec3f& look = waypoints[std::min<size_t>(wpIdx + 1u, 5u)];
        const VehicleInput ai = ComputeAutopilotInput(autoSt, tgt, look, 58.0f);
        StepVehiclePhysicsWithSpec(&autoSt, &carModel, &kCar, ai, 1.0f / 60.0f, &FlatRoadTerrain, nullptr);
        const float dx = tgt.x - autoSt.position.x;
        const float dz = tgt.z - autoSt.position.z;
        if (std::sqrt(dx * dx + dz * dz) < 7.0f)
            ++wpIdx;
    }
    CHECK(wpIdx >= 5u, "Autopilot pure-pursuit must reach S-curve waypoints cleanly (reached %zu/5)", wpIdx);
    CHECK(autoSt.speedKmh > 20.0f && autoSt.speedKmh < 70.0f,
          "Autopilot must keep moving below its target of 58 km/h (got %.1f km/h)", autoSt.speedKmh);
}

// ---- Test 4: Player camera basis, matrices & ViewportRecord (its motion: retail_camera_test.cpp) --------------------

void VerifyCameraOrthonormalAndMatrices(const ChaseCameraState& cam, const char* label)
{
    CHECK(IsFiniteVec3(cam.eye) && IsFiniteVec3(cam.right) && IsFiniteVec3(cam.up) && IsFiniteVec3(cam.forward),
          "%s: camera vectors must be finite", label);
    CHECK(std::fabs(Len3(cam.right) - 1.0f) < 1.0e-5f &&
          std::fabs(Len3(cam.up) - 1.0f) < 1.0e-5f &&
          std::fabs(Len3(cam.forward) - 1.0f) < 1.0e-5f,
          "%s: camera basis vectors must be unit-length", label);
    CHECK(std::fabs(Dot3(cam.right, cam.up)) < 1.0e-5f &&
          std::fabs(Dot3(cam.right, cam.forward)) < 1.0e-5f &&
          std::fabs(Dot3(cam.up, cam.forward)) < 1.0e-5f,
          "%s: camera basis vectors must be mutually orthogonal", label);

    const Vec3f cFwdUp = Cross3(cam.forward, cam.up);
    CHECK(Len3({cFwdUp.x - cam.right.x, cFwdUp.y - cam.right.y, cFwdUp.z - cam.right.z}) < 1.0e-5f,
          "%s: Cross(forward, up) must equal right (world_axes.h)", label);

    const Mat4 prod = Multiply4(cam.viewMatrix, cam.cameraWorldMatrix);
    for (int r = 0; r < 4; ++r)
    {
        for (int c = 0; c < 4; ++c)
        {
            const float expected = (r == c) ? 1.0f : 0.0f;
            CHECK(std::fabs(prod.m[r * 4 + c] - expected) < 1.0e-4f,
                  "%s: viewMatrix * cameraWorldMatrix mismatch at (%d,%d): %.5f",
                  label, r, c, prod.m[r * 4 + c]);
        }
    }
}

float FlatCameraGround(void*, const float*, bool* onObject)
{
    *onObject = false;
    return 0.0f;
}

void TestChaseCameraAndViewport()
{
    VehicleState veh;
    InitVehicleState(&veh, nullptr, {0.0f, 0.0f, 0.0f}, 0.0f, &FlatRoadTerrain, nullptr);

    ChaseCameraState cam;
    InitChaseCamera(&cam, veh, RetailCameraView::Far);
    VerifyCameraOrthonormalAndMatrices(cam, "Init");
    CHECK(cam.eye.z < -2.0f && cam.forward.z > 0.8f && cam.retail.view == RetailCameraView::Far,
          "The camera must start behind the vehicle (eye z=%.3f)", cam.eye.z);

    // Without a simulated vehicle the camera waits
    RetailCameraWorld world;
    world.groundHeight = &FlatCameraGround;
    std::vector<float> params(1000, 0.0f);
    StepChaseCamera(&cam, veh, params.data(), world, 0.0f, 0.0f, 1.0f / 60.0f);
    CHECK(cam.retail.snap, "The first step after the vehicle is ready must cut");

    params[404] = 0.5f;
    params[405] = 12.0f;
    params[406] = 0.2f;
    for (int view = 0; view < 5; ++view)
    {
        float* v = &params[static_cast<size_t>(407 + 33 * view)];
        v[0] = 3.0f;                            // Distance
        v[6] = 80.0f, v[7] = v[8] = 100.0f;     // Field of view
        v[9] = 1.0f;                            // Near plane
        v[11] = v[12] = 0.5f;                   // Pull behind the vehicle
    }
    veh.retail.ready = true;
    veh.retail.wheelCount = 4;
    veh.retail.position[1] = 0.5f;
    veh.retailSeen.position = veh.position;
    const RetailCameraView views[3] = {RetailCameraView::Near, RetailCameraView::Hood, RetailCameraView::Far};
    const char* viewNames[3] = {"Near", "Hood", "Far"};
    for (int m = 0; m < 3; ++m)
    {
        cam.retail.view = views[m];
        for (int f = 0; f < 30; ++f)
            StepChaseCamera(&cam, veh, params.data(), world, 0.0f, 0.0f, 1.0f / 60.0f);
        VerifyCameraOrthonormalAndMatrices(cam, viewNames[m]);
        CHECK(std::fabs(cam.fovDeg - RetailVerticalFovDeg(80.0f)) < 1.0e-3f, "%s: vertical FOV %.3f", viewNames[m], cam.fovDeg);
        CHECK(views[m] == RetailCameraView::Hood ? cam.eye.z > -0.5f : cam.eye.z < -2.0f, "%s: eye z=%.3f", viewNames[m],
              cam.eye.z);
    }

    // Placed elsewhere: a cut, no flight
    veh.position.x += 300.0f;
    StepChaseCamera(&cam, veh, params.data(), world, 0.0f, 0.0f, 1.0f / 60.0f);
    CHECK(std::fabs(cam.eye.x - 300.0f) < 0.1f, "The camera must follow a teleport at once (eye x=%.3f)", cam.eye.x);

    // 4. PopulateViewportForRenderer & Camera_Z memory record layout verification for SetupViewport(0, dt).
    ViewportZState vpZ;
    ViewportRecord vpRec;
    PopulateViewportForRenderer(cam, 960, 544, &vpZ, &vpRec);

    CHECK(vpRec.hasEngineViewport, "ViewportRecord::hasEngineViewport must be true");
    CHECK(vpRec.w == 960 && vpRec.h == 544, "ViewportRecord dimensions must match 960x544");
    CHECK(vpRec.targetHandle == kChaseCameraEngineHandle, "ViewportRecord::targetHandle must bind chase camera");
    CHECK((vpRec.flags & kViewportRenderToTarget) == 0u, "Camera viewport must not set kViewportRenderToTarget");
    CHECK(std::fabs((1.0f / vpRec.projX) - cam.projMatrix.m[0]) < 1.0e-4f &&
          std::fabs((1.0f / vpRec.projY) - cam.projMatrix.m[5]) < 1.0e-4f,
          "ViewportRecord projX/projY must match ChaseCameraState::projMatrix");

    const uint8_t* camObj = static_cast<const uint8_t*>(ResolveChaseCameraHandle(kChaseCameraEngineHandle));
    CHECK(camObj != nullptr, "ResolveChaseCameraHandle must resolve kChaseCameraEngineHandle");
    if (camObj)
    {
        const uint8_t* camData = nullptr;
        std::memcpy(&camData, camObj + 0x98u, sizeof(camData));
        CHECK(camData != nullptr, "Camera_Z +0x98 must point to camData");
        if (camData)
        {
            float recNear = 0.0f, recFar = 0.0f;
            Vec3f recEye = {};
            Mat4 recWorld = {}, recView = {};
            std::memcpy(&recNear, camData + 0x728u, 4);
            std::memcpy(&recFar,  camData + 0x730u, 4);
            std::memcpy(recWorld.m, camData + 0x758u, 64);
            std::memcpy(recView.m,  camData + 0x798u, 64);
            std::memcpy(&recEye,  camData + 0x82Cu, 12);
            CHECK(std::fabs(recNear - cam.nearZ) < 1.0e-5f && std::fabs(recFar - cam.farZ) < 1.0e-3f,
                  "Camera_Z nearZ/farZ offsets (+0x728/+0x730) must match");
            CHECK(Len3({recEye.x - cam.eye.x, recEye.y - cam.eye.y, recEye.z - cam.eye.z}) < 1.0e-5f,
                  "Camera_Z eye offset (+0x82C) must match cam.eye");
            CHECK(std::fabs(recWorld.m[12] - cam.eye.x) < 1.0e-5f &&
                  std::fabs(recView.m[2] - cam.forward.x) < 1.0e-5f &&
                  std::fabs(recView.m[6] - cam.forward.y) < 1.0e-5f &&
                  std::fabs(recView.m[10] - cam.forward.z) < 1.0e-5f,
                  "Camera_Z +0x758 (cameraWorld) & +0x798 (viewMatrix column 2 = forward) must match SetupViewport");
        }
    }
}

// ---- Test 5: Live runtime verification on retail DATAS/VEH.DPC and DATAS/P_MOTO.DPC --------------------------------

void VerifyRetailArchiveSkinningAndCatalog(const std::string& path, const char* tag,
                                           bool expectTwoWheeler, uint32_t minExpectedVehicles)
{
    DpcScene scene;
    CHECK(LoadDpcSceneFromFile(path.c_str(), &scene), "%s: LoadDpcSceneFromFile failed", tag);

    VehicleCatalog cat;
    CHECK(BuildVehicleCatalog(scene, &cat), "%s: BuildVehicleCatalog returned false", tag);
    CHECK(cat.vehicles.size() >= minExpectedVehicles,
          "%s: expected >= %u playable vehicles, got %zu",
          tag, minExpectedVehicles, cat.vehicles.size());

    std::printf("  [%s] cataloged %zu playable vehicle(s) (scene lods=%zu skins=%zu skels=%zu meshes=%zu)\n",
                tag, cat.vehicles.size(), scene.lods.size(), scene.skins.size(),
                scene.skels.size(), scene.meshes.size());

    uint32_t skinnedVehiclesVerified = 0u;

    for (size_t vi = 0; vi < cat.vehicles.size(); ++vi)
    {
        const VehicleModel& vm = cat.vehicles[vi];
        const DpcSkel* skel = (vm.skelIndex >= 0 && static_cast<size_t>(vm.skelIndex) < scene.skels.size())
            ? &scene.skels[static_cast<size_t>(vm.skelIndex)]
            : scene.FindSkel(vm.skelLinkId);

        std::printf("    veh[%zu]: meshes=%zu verts=%u tris=%u dim=(%.2f x %.2f x %.2f m) "
                    "wb=%.2f tw=%.2f r=%.3f clearY=%+.3f bike=%d skinned=%d bones=%zu\n",
                    vi, vm.meshIndices.size(), vm.totalVertices, vm.totalTriangles,
                    vm.dimensions.x, vm.dimensions.y, vm.dimensions.z,
                    vm.wheelbase, vm.trackWidth, vm.wheelRadius, vm.groundClearanceOffsetY,
                    vm.isTwoWheeler ? 1 : 0, vm.usesSkinning ? 1 : 0, vm.classifiedBones.size());

        CHECK(vm.dimensions.x >= 0.45f && vm.dimensions.x <= 5.20f &&
              vm.dimensions.y >= 0.65f && vm.dimensions.y <= 5.00f &&
              vm.dimensions.z >= 1.40f && vm.dimensions.z <= 6.80f,
              "%s veh[%zu]: unexpected dimensions (%.2f, %.2f, %.2f)",
              tag, vi, vm.dimensions.x, vm.dimensions.y, vm.dimensions.z);
        CHECK(std::fabs(vm.groundClearanceOffsetY + vm.bboxMin.y) < 1.0e-5f,
              "%s veh[%zu]: groundClearanceOffsetY must cancel bboxMin.y", tag, vi);

        if (expectTwoWheeler)
            CHECK(vm.isTwoWheeler, "%s veh[%zu]: expected 2-wheeler motorcycle classification", tag, vi);
        else
            CHECK(!vm.isTwoWheeler, "%s veh[%zu]: expected 4-wheel vehicle classification", tag, vi);

        if (!vm.usesSkinning)
            continue;

        ++skinnedVehiclesVerified;
        if (vm.isTwoWheeler)
        {
            CHECK(vm.wheelSpinBones[kWheelFrontLeft] >= 0 && vm.wheelSpinBones[kWheelRearLeft] >= 0 &&
                  vm.steerBones[kWheelFrontLeft] >= 0,
                  "%s veh[%zu]: motorcycle must classify front & rear wheel spin + front steering bones", tag, vi);
        }
        else
        {
            CHECK(vm.wheelSpinBones[0] >= 0 && vm.wheelSpinBones[1] >= 0 &&
                  vm.wheelSpinBones[2] >= 0 && vm.wheelSpinBones[3] >= 0 &&
                  vm.steerBones[0] >= 0 && vm.steerBones[1] >= 0 &&
                  vm.suspBones[0] >= 0 && vm.suspBones[1] >= 0 &&
                  vm.suspBones[2] >= 0 && vm.suspBones[3] >= 0,
                  "%s veh[%zu]: 4-wheel skinned vehicle must classify all 4 wheel/susp bones and 2 front steer bones",
                  tag, vi);
        }

        // Evaluate BOTH rest pose and articulated pose across EVERY skinned vertex of EVERY draw group!
        const uint32_t matCount = GetVehicleSkinMatrixCount(vm, skel);
        std::vector<Mat4> restMats(matCount);
        std::vector<Mat4> artMats(matCount);
        const float zero4[kVehicleMaxWheels] = {0.0f, 0.0f, 0.0f, 0.0f};
        const float artSpin[kVehicleMaxWheels] = {1.15f, 1.15f, 1.15f, 1.15f};
        const float artSusp[kVehicleMaxWheels] = {0.06f, -0.04f, 0.04f, -0.03f};
        CHECK(EvalVehicleBonePalette(vm, skel, 0.0f, zero4, zero4, restMats.data()),
              "%s veh[%zu]: rest EvalVehicleBonePalette failed", tag, vi);
        CHECK(EvalVehicleBonePalette(vm, skel, 0.35f, artSpin, artSusp, artMats.data()),
              "%s veh[%zu]: articulated EvalVehicleBonePalette failed", tag, vi);

        Vec3f restMin = { 1.0e9f,  1.0e9f,  1.0e9f};
        Vec3f restMax = {-1.0e9f, -1.0e9f, -1.0e9f};
        Vec3f artMin  = { 1.0e9f,  1.0e9f,  1.0e9f};
        Vec3f artMax  = {-1.0e9f, -1.0e9f, -1.0e9f};
        float maxRestErr = 0.0f;
        float maxArtDisp = 0.0f;
        uint32_t skinnedVertsChecked = 0u;
        bool allFinite = true;

        alignas(16) uint8_t restSlot19[0x10 + 126 * 16] = {};
        alignas(16) uint8_t artSlot19[0x10 + 126 * 16]  = {};

        for (size_t lmi = 0; lmi < vm.meshIndices.size(); ++lmi)
        {
            const DpcMesh& mesh = scene.meshes[vm.meshIndices[lmi]];
            for (size_t gi = 0; gi < mesh.groups.size(); ++gi)
            {
                const DpcDrawGroup& dg = mesh.groups[gi];
                if (dg.shaderId != 2u && dg.shaderId != 3u && dg.shaderId != 4u && dg.shaderId != 5u)
                    continue;
                if (dg.vbIndex >= mesh.vbs.size() || dg.ibIndex >= mesh.ibs.size())
                    continue;

                Mat4 restPal[kMaxVehicleBonePalette];
                Mat4 artPal[kMaxVehicleBonePalette];
                ResolveSectionBonePalette21(vm, static_cast<uint32_t>(lmi), static_cast<uint32_t>(gi),
                                            restMats.data(), matCount, restPal);
                ResolveSectionBonePalette21(vm, static_cast<uint32_t>(lmi), static_cast<uint32_t>(gi),
                                            artMats.data(), matCount, artPal);
                PackBonePaletteToSlot19(restPal, restSlot19);
                PackBonePaletteToSlot19(artPal, artSlot19);

                const DpcVertexStream& vb = mesh.vbs[dg.vbIndex];
                const DpcIndexStream& ib  = mesh.ibs[dg.ibIndex];
                std::vector<uint8_t> seen(vb.vertexCount, 0u);
                const uint32_t idxLimit = (dg.primType == PrimitiveTriangleStrip)
                    ? (dg.primCount + 2u)
                    : (dg.primCount * 3u);

                for (uint32_t ii = 0; ii < idxLimit && (dg.startIndex + ii) < ib.indices.size(); ++ii)
                {
                    const int32_t vIdx = dg.baseVertexIndex + static_cast<int32_t>(ib.indices[dg.startIndex + ii]);
                    if (vIdx < 0 || static_cast<uint32_t>(vIdx) >= vb.vertexCount || seen[static_cast<size_t>(vIdx)])
                        continue;
                    seen[static_cast<size_t>(vIdx)] = 1u;

                    const uint8_t* raw = vb.bytes.data() + static_cast<size_t>(vIdx) * vb.stride;
                    Vec3f bindPos = {};
                    std::memcpy(&bindPos, raw, 12);

                    const Vec3f rp = TransformVertexBySlot19(restSlot19, bindPos, dg.shaderId, raw);
                    const Vec3f ap = TransformVertexBySlot19(artSlot19,  bindPos, dg.shaderId, raw);
                    if (!IsFiniteVec3(rp) || !IsFiniteVec3(ap))
                    {
                        allFinite = false;
                        continue;
                    }
                    ++skinnedVertsChecked;

                    const float restErr = Len3({rp.x - bindPos.x, rp.y - bindPos.y, rp.z - bindPos.z});
                    if (restErr > maxRestErr)
                        maxRestErr = restErr;

                    const float artDisp = Len3({ap.x - rp.x, ap.y - rp.y, ap.z - rp.z});
                    if (artDisp > maxArtDisp)
                        maxArtDisp = artDisp;

                    if (rp.x < restMin.x) restMin.x = rp.x;
                    if (rp.y < restMin.y) restMin.y = rp.y;
                    if (rp.z < restMin.z) restMin.z = rp.z;
                    if (rp.x > restMax.x) restMax.x = rp.x;
                    if (rp.y > restMax.y) restMax.y = rp.y;
                    if (rp.z > restMax.z) restMax.z = rp.z;

                    if (ap.x < artMin.x) artMin.x = ap.x;
                    if (ap.y < artMin.y) artMin.y = ap.y;
                    if (ap.z < artMin.z) artMin.z = ap.z;
                    if (ap.x > artMax.x) artMax.x = ap.x;
                    if (ap.y > artMax.y) artMax.y = ap.y;
                    if (ap.z > artMax.z) artMax.z = ap.z;
                }
            }
        }

        const Vec3f restSpan = {restMax.x - restMin.x, restMax.y - restMin.y, restMax.z - restMin.z};
        const Vec3f artSpan  = {artMax.x - artMin.x,   artMax.y - artMin.y,   artMax.z - artMin.z};

        CHECK(allFinite && skinnedVertsChecked > 500u,
              "%s veh[%zu]: skinned vertices must be finite and non-empty (checked=%u)", tag, vi, skinnedVertsChecked);
        CHECK(maxRestErr < 1.0e-4f,
              "%s veh[%zu]: rest-pose bone palette must preserve object-space bind pose (maxRestErr=%.6f)",
              tag, vi, maxRestErr);
        CHECK(restSpan.x >= 0.65f && restSpan.x <= 4.80f &&
              restSpan.y >= 0.85f && restSpan.y <= 4.50f &&
              restSpan.z >= 1.50f && restSpan.z <= 6.50f,
              "%s veh[%zu]: rest skinned bbox must have tight vehicle dimensions (%.2f x %.2f x %.2f m)",
              tag, vi, restSpan.x, restSpan.y, restSpan.z);
        CHECK(maxArtDisp > 0.12f && maxArtDisp < 1.25f,
              "%s veh[%zu]: articulated wheel spin/steer/susp must displace wheel tires boundedly (maxDisp=%.3f m)",
              tag, vi, maxArtDisp);
        CHECK(std::fabs(artSpan.x - restSpan.x) < 0.45f &&
              std::fabs(artSpan.y - restSpan.y) < 0.35f &&
              std::fabs(artSpan.z - restSpan.z) < 0.35f,
              "%s veh[%zu]: articulated pose must not distort or explode bbox (art=%.2fx%.2fx%.2f vs rest=%.2fx%.2fx%.2f)",
              tag, vi, artSpan.x, artSpan.y, artSpan.z, restSpan.x, restSpan.y, restSpan.z);
    }

    CHECK(skinnedVehiclesVerified >= 1u, "%s: expected at least 1 skinned vehicle verified", tag);
}

void TestStageR1aWreckMechanics()
{
    // Verify bike wheelie / airborne pitchInput, upside-down 1.8 s wreck timer, shallow water spray, & safe respawn.
    VehicleModel bikeModel;
    bikeModel.isTwoWheeler = true;
    bikeModel.wheelbase = 1.48f;
    bikeModel.trackWidth = 0.22f;
    bikeModel.wheelRadius = 0.42f;
    bikeModel.dimensions = {0.82f, 1.24f, 2.12f};

    VehicleState bikeAir;
    InitVehicleState(&bikeAir, &bikeModel, {0.0f, 8.0f, 0.0f}, 0.0f, nullptr, nullptr);
    bikeAir.groundY = 0.0f;
    VehicleInput pullBack;
    pullBack.pitchInput = 1.0f;
    for (int f = 0; f < 20; ++f)
        StepVehiclePhysicsWithSpec(&bikeAir, &bikeModel, &kBike, pullBack, 1.0f / 60.0f, &FlatRoadTerrain, nullptr);
    CHECK(bikeAir.pitchRad > 0.03f, "Airborne pull-back pitchInput=+1 must pitch nose up (got %.3f rad)",
          bikeAir.pitchRad);

    VehicleState bikeGroundedA, bikeGroundedB;
    InitVehicleState(&bikeGroundedA, &bikeModel, {0.0f, 0.0f, 0.0f}, 0.0f, &FlatRoadTerrain, nullptr);
    InitVehicleState(&bikeGroundedB, &bikeModel, {0.0f, 0.0f, 0.0f}, 0.0f, &FlatRoadTerrain, nullptr);
    VehicleInput throttlePlain;
    throttlePlain.throttle = 1.0f;
    VehicleInput throttleWheelie = throttlePlain;
    throttleWheelie.pitchInput = 1.0f;
    for (int f = 0; f < 45; ++f)
    {
        StepVehiclePhysicsWithSpec(&bikeGroundedA, &bikeModel, &kBike, throttlePlain,   1.0f / 60.0f, &FlatRoadTerrain, nullptr);
        StepVehiclePhysicsWithSpec(&bikeGroundedB, &bikeModel, &kBike, throttleWheelie, 1.0f / 60.0f, &FlatRoadTerrain, nullptr);
    }
    CHECK(bikeGroundedB.pitchRad > bikeGroundedA.pitchRad + 0.05f,
          "Bike pull-back under throttle must lift into a wheelie (%.3f vs %.3f rad)",
          bikeGroundedB.pitchRad, bikeGroundedA.pitchRad);

    // On its roof (0x00528E40): a wreck, and the way back puts it on its wheels.
    VehicleState flipped;
    InitVehicleState(&flipped, nullptr, {12.0f, 0.0f, 34.0f}, 0.5f, &FlatRoadTerrain, nullptr);
    StepVehiclePhysicsWithSpec(&flipped, nullptr, &kCar, VehicleInput(), 1.0f / 60.0f, &FlatRoadTerrain, nullptr);
    const float halfTurn[4] = {0.0f, 0.0f, 1.0f, 0.0f};
    std::copy(halfTurn, halfTurn + 4, flipped.retail.orientation);
    flipped.retail.position[1] += 1.0f;
    int wreckedAt = -1;
    for (int f = 0; f < 240 && wreckedAt < 0; ++f)
    {
        StepVehiclePhysicsWithSpec(&flipped, nullptr, &kCar, VehicleInput(), 1.0f / 60.0f, &FlatRoadTerrain, nullptr);
        if (flipped.recovery.active)
            wreckedAt = f;
    }
    CHECK(wreckedAt >= 0 && wreckedAt <= 2 && flipped.isWrecked, "A vehicle on its roof must be a wreck (frame %d)", wreckedAt);
    for (int f = 0; f < 60; ++f)
        StepVehiclePhysicsWithSpec(&flipped, nullptr, &kCar, VehicleInput(), 1.0f / 60.0f, &FlatRoadTerrain, nullptr);
    CHECK(std::fabs(flipped.rollRad) < 0.05f && flipped.up.y > 0.99f &&
          std::fabs(flipped.position.x - 12.0f) < 0.5f && std::fabs(flipped.position.z - 34.0f) < 0.5f,
          "The way back must set it on its wheels (roll %.3f at %.2f %.2f)", flipped.rollRad, flipped.position.x,
          flipped.position.z);
}

// Brake and reversing lamps (0x005CC780)
void TestLamps()
{
    CHECK(IsLampLit(kMaterialLightStop, 0.2f, 3, false) && !IsLampLit(kMaterialLightStop, 0.1f, 3, true), "brake lamp");
    CHECK(IsLampLit(kMaterialLightBack, 0.0f, -1, false) && !IsLampLit(kMaterialLightBack, 1.0f, 1, true), "reversing lamp");
    CHECK(!IsLampLit(kMaterialLightHead, 1.0f, -1, false) && !IsLampLit(kMaterialLightPosition, 1.0f, -1, false),
          "headlights off by day");
    CHECK(IsLampLit(kMaterialLightHead, 0.0f, 1, true) && IsLampLit(kMaterialLightPosition, 0.0f, 1, true),
          "headlights");
    // 0x005B98D0 is 1 from 23400 s to 63000 s.
    CHECK(!IsHeadlightHour(23401.0f / 3600.0f) && !IsHeadlightHour(12.0f) && !IsHeadlightHour(62999.0f / 3600.0f) &&
              IsHeadlightHour(23399.0f / 3600.0f) && IsHeadlightHour(63001.0f / 3600.0f) && IsHeadlightHour(1.0f) &&
              IsHeadlightHour(22.0f),
          "headlight hours");
}

void TestDirtiness()
{
    // 1. Dirtiness accumulation off-road & shallow-water rinsing.
    VehicleState st;
    SlopeTerrainParams dirtTerrain;
    dirtTerrain.slopeZ = 0.0f;
    dirtTerrain.slopeX = 0.0f;
    dirtTerrain.baseH  = 0.0f;
    dirtTerrain.rippleAmp = 0.0f;
    dirtTerrain.onRoad = false;

    InitVehicleState(&st, nullptr, {0.0f, 0.0f, 0.0f}, 0.0f, &SlopedDirtTerrain, &dirtTerrain);
    CHECK(st.dirtiness == 0.0f, "Fresh vehicle must start with 0.0 dirtiness");

    VehicleInput drive;
    drive.throttle = 1.0f;
    for (int f = 0; f < 300; ++f)
        StepVehiclePhysicsWithSpec(&st, nullptr, &kCar, drive, 1.0f / 60.0f, &SlopedDirtTerrain, &dirtTerrain);

    const float dirtyLevel = st.dirtiness;
    CHECK(dirtyLevel > 0.01f && dirtyLevel < 1.0f, "Off-road driving must make the body dirty (got %.3f after %.1f m)",
          dirtyLevel, st.position.z);

    // Shallow water washes it off again.
    std::fill(std::begin(st.retail.dirt), std::end(st.retail.dirt), 0.4f);
    RetailSurfaceSource ford;
    ford.sample = [](void*, const Vec3f&, RetailSurfaceBlend* out) {
        out->weights[SP_FLATSAND] = 1.0f;
        out->waterDepthMeters = 0.42f;
    };
    for (int f = 0; f < 90; ++f)
        StepVehiclePhysicsWithSpec(&st, nullptr, &kCar, drive, 1.0f / 60.0f, &SlopedDirtTerrain, &dirtTerrain, &ford);
    CHECK(st.dirtiness < 0.3f,
          "Shallow water driving must rinse dirtiness down from 0.4 (got %.3f)", st.dirtiness);

    // Respawn resets dirtiness back to 0.
    PutVehicleBackOnTrail(&st, nullptr, 10.0f, true, &FlatRoadTerrain, nullptr);
    CHECK(st.dirtiness == 0.0f, "The repair must take off the dirt");
}

void TestRetailVehicleArchives()
{
    const std::string dataDir = ResolveRetailDataRoot();
    const std::string vehPath   = dataDir + "/VEH.DPC";
    const std::string pMotoPath = dataDir + "/P_MOTO.DPC";

    if (!FileExists(vehPath) && !FileExists(pMotoPath))
    {
        std::printf("  [retail] SKIPPED (retail archives not present at %s)\n", dataDir.c_str());
        return;
    }

    if (FileExists(vehPath))
        VerifyRetailArchiveSkinningAndCatalog(vehPath, "VEH.DPC", false, 3u);
    if (FileExists(pMotoPath))
        VerifyRetailArchiveSkinningAndCatalog(pMotoPath, "P_MOTO.DPC", true, 1u);
}

} // namespace

int main()
{
    std::printf("=== Stage E4a ingame_vehicle_test ===\n");

    TestPadInputMapping();
    TestSyntheticCatalogAndSkinning();
    TestDrivingPhysicsAndAutopilot();
    TestChaseCameraAndViewport();
    TestStageR1aWreckMechanics();
    TestDirtiness();
    TestLamps();
    TestRetailVehicleArchives();

    if (g_failures != 0)
    {
        std::fprintf(stderr, "ingame_vehicle_test FAILED (%d/%d checks failed)\n", g_failures, g_checksRun);
        return 1;
    }
    std::printf("ingame_vehicle_test PASSED (%d checks)\n", g_checksRun);
    return 0;
}
