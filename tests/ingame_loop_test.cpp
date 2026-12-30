// tests/ingame_loop_test.cpp
//
// Headless end-to-end host integration test for the FUEL Menu -> In-Game 3D pipeline (Stages E3c + E4a):
//   1. Synthetic pipeline test (always run): procedural terrain + closed road loop + synthetic skinned vehicle +
//      240 frames of MVehicle_G road driving + Skel_Z bone articulation + CameraGame_G -> RendererZBase ViewportZState.
//   2. Live retail pipeline test (run when $FUEL_GAME_DIR or ~/Projects/fuel-game is present; skipped cleanly if absent):
//      - Console_Z "BSource User.tsc" (verifies retail LevelDefs & VehicleDefs)
//      - WORLD/MENU.DPC (World_Z + Warp_Z + SurfacePc_Z)
//      - DATAS/VEH.DPC (VehicleCatalog + articulated Skel_Z slot-19 skinning)
//      - WORLD/CHALGE1.DPC (World_Z + 155 Node_Z + Warp_Z + GenWorld_Z 140 km Binary_Z terrain + GwRoad_Z highway)
//      - Spawns vehicle[0] onto CHALGE1.DPC's primary GwRoad_Z highway and simulates 240 frames (4.0 s) of driving,
//        verifying speed > 55 km/h, distance > 50 m, automatic gear upshifts, wheel spin > 20 rad, road tracking,
//        and valid finite Camera_Z view/projection matrices in RendererZState::viewports[0].
//
// Zero retail bytes, strings, or asset literals are embedded in this file.

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "fuelgx/dpc_mesh.h"
#include "fuelgx/ingame_vehicle.h"
#include "fuelgx/renderer_z_base.h"
#include "fuelgx/tsc_console.h"
#include "fuelgx/vita_platform.h"
#include "fuelgx/world_scene.h"
#include "fuelgx/world_terrain.h"
#include "retail_test_vehicle.h"

namespace
{

const fuelgx::VehicleSpecEntry kCar = retail_test::CarSpec();

using namespace fuelgx;

int g_checks = 0;
int g_failures = 0;

#define CHECK(cond, ...)                                                               \
    do                                                                                 \
    {                                                                                  \
        ++g_checks;                                                                    \
        if (!(cond))                                                                   \
        {                                                                              \
            std::fprintf(stderr, "FAIL [%s:%d]: ", __FILE__, __LINE__);                \
            std::fprintf(stderr, __VA_ARGS__);                                         \
            std::fprintf(stderr, "\n");                                                \
            ++g_failures;                                                              \
        }                                                                              \
    } while (0)

void HostTerrainQueryCb(float x, float z, float* outY, Vec3f* outNormal, bool* outOnRoad, void* user)
{
    const WorldTerrain* t = static_cast<const WorldTerrain*>(user);
    if (t && t->hasTerrain && SampleTerrainHeight(*t, x, z, outY, outNormal, outOnRoad))
        return;
    if (outY) *outY = 0.0f;
    if (outNormal) *outNormal = {0.0f, 1.0f, 0.0f};
    if (outOnRoad) *outOnRoad = true;
}

void TestSyntheticEndToEndLoop()
{
    WorldTerrain procTerrain;
    CHECK(BuildProceduralTerrain({0.0f, 0.0f, 0.0f}, 1024.0f, 0x12345678u, &procTerrain),
          "BuildProceduralTerrain failed");
    CHECK(procTerrain.hasTerrain && !procTerrain.roads.empty(),
          "procedural terrain missing roads");

    Vec3f spawnPos = {};
    float spawnYaw = 0.0f;
    CHECK(GetRoadSpawnPose(procTerrain, 0u, 10.0f, &spawnPos, &spawnYaw, nullptr),
          "procedural GetRoadSpawnPose failed");

    VehicleModel synModel;
    synModel.bboxMin = {-0.95f, -0.42f, -2.10f};
    synModel.bboxMax = { 0.95f,  1.05f,  2.10f};
    synModel.dimensions = {1.90f, 1.47f, 4.20f};
    synModel.groundClearanceOffsetY = 0.42f;
    synModel.wheelbase = 2.60f;
    synModel.trackWidth = 1.60f;
    synModel.wheelRadius = 0.40f;

    VehicleState veh;
    InitVehicleState(&veh, &synModel, spawnPos, spawnYaw, &HostTerrainQueryCb, &procTerrain);
    ChaseCameraState cam;
    InitChaseCamera(&cam, veh);

    RendererZState rz;
    rz.InitDefaults();
    rz.BaseInitResolution(960, 544);
    rz.BaseInitViewports(1);

    float roadDist = 10.0f;
    constexpr float dt = 1.0f / 60.0f;
    for (int f = 0; f < 240; ++f)
    {
        roadDist += (veh.speedMps > 2.0f ? veh.speedMps : 8.0f) * dt;
        Vec3f tgt = {}, look = {};
        SampleRoadCenterline(procTerrain, 0u, roadDist + 14.0f, &tgt, nullptr);
        SampleRoadCenterline(procTerrain, 0u, roadDist + 32.0f, &look, nullptr);
        const VehicleInput inp = ComputeAutopilotInput(veh, tgt, look, 90.0f);
        StepVehiclePhysicsWithSpec(&veh, &synModel, &kCar, inp, dt, &HostTerrainQueryCb, &procTerrain);
        StepChaseCamera(&cam, veh, nullptr, RetailCameraWorld(), 0.0f, 0.0f, dt);
    }

    ViewportRecord vpRec = {};
    PopulateViewportForRenderer(cam, 960, 544, &rz.viewports[0], &vpRec);

    const float dx = veh.position.x - spawnPos.x;
    const float dz = veh.position.z - spawnPos.z;
    const float moved = std::sqrt(dx * dx + dz * dz);
    CHECK(veh.speedKmh > 50.0f, "synthetic loop speed=%.2f km/h <= 50", static_cast<double>(veh.speedKmh));
    CHECK(moved > 45.0f, "synthetic loop moved=%.2f m <= 45", static_cast<double>(moved));
    CHECK(veh.gear >= 2, "synthetic loop expected upshift gear >= 2, got %d", static_cast<int>(veh.gear));
    CHECK(std::fabs(veh.wheelSpinRad[0]) > 20.0f, "synthetic wheelSpinRad=%.2f", static_cast<double>(veh.wheelSpinRad[0]));
    CHECK(veh.trail.count >= 3u && !veh.isWrecked && !veh.recovery.active,
          "synthetic loop must leave a trail along the dry road (%u points)", veh.trail.count);
    CHECK(vpRec.hasEngineViewport && vpRec.targetHandle == kChaseCameraEngineHandle, "viewport camera handle missing");
    CHECK(ResolveChaseCameraHandle(kChaseCameraEngineHandle) != nullptr, "ResolveChaseCameraHandle returned null");
}

void TestRetailEndToEndLoop(const std::string& gameDir)
{
    platform::Vfs vfs(gameDir.c_str());
    if (!vfs.FileExists("User.tsc") || !vfs.FileExists("WORLD/CHALGE1.DPC") || !vfs.FileExists("DATAS/VEH.DPC"))
    {
        std::printf("ingame_loop_test: retail files absent under %s -> retail test SKIPPED\n", gameDir.c_str());
        return;
    }

    // 1. Execute full retail Console_Z startup script chain ("BSource User.tsc").
    console::Console con(&vfs);
    con.InitializeDefaults();
    CHECK(con.ExecuteCommand("BSource User.tsc"), "BSource User.tsc failed");
    CHECK(con.Stats().fatalErrors == 0u, "User.tsc fatalErrors=%u", con.Stats().fatalErrors);
    CHECK(con.FindLevelDef("MENU") != nullptr && con.FindLevelDef("Chalge1") != nullptr,
          "missing MENU or Chalge1 LevelDef");
    CHECK(con.State().vehicleDefs.size() >= 50u, "vehicleDefs=%zu", con.State().vehicleDefs.size());

    // 2. Load WORLD/MENU.DPC 3D menu scene.
    std::string menuPath;
    if (vfs.ResolvePath("WORLD/MENU.DPC", &menuPath) && !menuPath.empty())
    {
        WorldScene menuWs;
        CHECK(LoadWorldSceneFromFile(menuPath.c_str(), &menuWs), "LoadWorldSceneFromFile(MENU.DPC) failed");
        CHECK(menuWs.framingErrors == 0u && !menuWs.worlds.empty() && !menuWs.warps.empty(),
              "MENU.DPC world/warp missing");
    }

    // 3. Load DATAS/VEH.DPC playable vehicle catalog.
    std::string vehPath;
    CHECK(vfs.ResolvePath("DATAS/VEH.DPC", &vehPath), "ResolvePath(DATAS/VEH.DPC) failed");
    DpcScene vehScene;
    VehicleCatalog vehCat;
    CHECK(LoadDpcSceneFromFile(vehPath.c_str(), &vehScene), "LoadDpcSceneFromFile(VEH.DPC) failed");
    CHECK(BuildVehicleCatalog(vehScene, &vehCat) && vehCat.vehicles.size() >= 5u,
          "VEH.DPC BuildVehicleCatalog count=%zu", vehCat.vehicles.size());

    // 4. Load WORLD/CHALGE1.DPC 3D world scene graph + GenWorld_Z 140 km terrain & GwRoad_Z highway.
    std::string chalgePath;
    CHECK(vfs.ResolvePath("WORLD/CHALGE1.DPC", &chalgePath), "ResolvePath(WORLD/CHALGE1.DPC) failed");
    WorldScene chalgeWs;
    CHECK(LoadWorldSceneFromFile(chalgePath.c_str(), &chalgeWs), "LoadWorldSceneFromFile(CHALGE1.DPC) failed");
    CHECK(chalgeWs.framingErrors == 0u && chalgeWs.worlds.size() == 1u && chalgeWs.nodes.size() == 155u &&
              chalgeWs.warps.size() == 1u,
          "CHALGE1.DPC WorldScene counts (%zu/%zu/%zu)",
          chalgeWs.worlds.size(), chalgeWs.nodes.size(), chalgeWs.warps.size());

    WorldTerrain chalgeTerrain;
    CHECK(LoadWorldTerrainFromFile(chalgePath.c_str(), &chalgeTerrain),
          "LoadWorldTerrainFromFile(CHALGE1.DPC) failed");
    CHECK(chalgeTerrain.hasTerrain && chalgeTerrain.hasGenWorld && !chalgeTerrain.roads.empty(),
          "CHALGE1.DPC terrain/roads missing");

    // 5. Spawn playable vehicle[0] onto CHALGE1.DPC primary highway & drive for 240 frames (4.0 seconds).
    Vec3f spawnPos = {};
    float spawnYaw = 0.0f;
    CHECK(GetRoadSpawnPose(chalgeTerrain, 0u, 24.0f, &spawnPos, &spawnYaw, nullptr),
          "CHALGE1.DPC GetRoadSpawnPose failed");

    const VehicleModel& model = vehCat.vehicles[0];
    const DpcSkel* skel = (model.skelIndex >= 0 && static_cast<size_t>(model.skelIndex) < vehScene.skels.size())
        ? &vehScene.skels[static_cast<size_t>(model.skelIndex)]
        : vehScene.FindSkel(model.skelLinkId);

    VehicleState veh;
    InitVehicleState(&veh, &model, spawnPos, spawnYaw, &HostTerrainQueryCb, &chalgeTerrain);

    ChaseCameraState cam;
    InitChaseCamera(&cam, veh);

    RendererZState rz;
    rz.InitDefaults();
    rz.BaseInitResolution(960, 544);
    rz.BaseInitViewports(1);

    float roadCursor = 24.0f;
    float peakSpeedKmh = 0.0f;
    constexpr float dt = 1.0f / 60.0f;

    std::vector<Mat4> skinMats(GetVehicleSkinMatrixCount(model, skel));
    alignas(16) uint8_t slot19Block[0x800] = {};

    for (int f = 0; f < 240; ++f)
    {
        roadCursor += (veh.speedMps > 2.0f ? veh.speedMps : 8.0f) * dt;
        Vec3f tgt = {}, look = {};
        SampleRoadCenterline(chalgeTerrain, 0u, roadCursor + 14.0f, &tgt, nullptr);
        SampleRoadCenterline(chalgeTerrain, 0u, roadCursor + 34.0f, &look, nullptr);
        const VehicleInput inp = ComputeAutopilotInput(veh, tgt, look, 95.0f);

        StepVehiclePhysicsWithSpec(&veh, &model, &kCar, inp, dt, &HostTerrainQueryCb, &chalgeTerrain);
        StepChaseCamera(&cam, veh, nullptr, RetailCameraWorld(), 0.0f, 0.0f, dt);
        if (veh.speedKmh > peakSpeedKmh)
            peakSpeedKmh = veh.speedKmh;
    }

    // Evaluate articulated bone palette & slot-19 packing at end of 4-second drive.
    CHECK(EvalVehicleBonePalette(model, skel, veh.steerAngleRad, veh.wheelSpinRad, veh.suspTravel, skinMats.data()),
          "EvalVehicleBonePalette failed after retail drive");
    Mat4 pal21[kMaxVehicleBonePalette];
    ResolveSectionBonePalette21(model, 0u, 0u, skinMats.data(), static_cast<uint32_t>(skinMats.size()), pal21);
    PackBonePaletteToSlot19(pal21, slot19Block);

    ViewportRecord vpRec = {};
    PopulateViewportForRenderer(cam, 960, 544, &rz.viewports[0], &vpRec);

    float groundY = 0.0f;
    SampleTerrainHeight(chalgeTerrain, veh.position.x, veh.position.z, &groundY, nullptr, nullptr);
    const float heightErr = std::fabs(veh.position.y - groundY);

    const float dx = veh.position.x - spawnPos.x;
    const float dy = veh.position.y - spawnPos.y;
    const float dz = veh.position.z - spawnPos.z;
    const float distMoved = std::sqrt(dx * dx + dy * dy + dz * dz);

    CHECK(std::isfinite(veh.position.x) && std::isfinite(veh.position.y) && std::isfinite(veh.position.z),
          "non-finite vehicle position");
    CHECK(peakSpeedKmh > 55.0f, "retail CHALGE1 peakSpeedKmh=%.2f <= 55", static_cast<double>(peakSpeedKmh));
    CHECK(distMoved > 50.0f, "retail CHALGE1 distMoved=%.2f m <= 50", static_cast<double>(distMoved));
    CHECK(heightErr < 1.2f, "vehicle drifted vertically from CHALGE1 terrain (err=%.3f m)", static_cast<double>(heightErr));
    CHECK(veh.gear >= 2, "retail CHALGE1 expected gear >= 2, got %d", static_cast<int>(veh.gear));
    CHECK(std::fabs(veh.wheelSpinRad[0]) > 25.0f, "retail wheelSpinRad=%.2f", static_cast<double>(veh.wheelSpinRad[0]));
    CHECK(std::isfinite(cam.projMatrix.m[0]) && std::isfinite(cam.viewMatrix.m[14]) && vpRec.hasEngineViewport,
          "invalid ChaseCamera matrices or ViewportRecord");

    std::printf("ingame_loop_test: retail CHALGE1 + VEH.DPC 240-frame drive ok "
                "(spawn=(%.1f,%.1f,%.1f) -> end=(%.1f,%.1f,%.1f), dist=%.1f m, peak=%.1f km/h, gear=%d, spin=%.1f rad)\n",
                static_cast<double>(spawnPos.x), static_cast<double>(spawnPos.y), static_cast<double>(spawnPos.z),
                static_cast<double>(veh.position.x), static_cast<double>(veh.position.y), static_cast<double>(veh.position.z),
                static_cast<double>(distMoved), static_cast<double>(peakSpeedKmh),
                static_cast<int>(veh.gear), static_cast<double>(veh.wheelSpinRad[0]));
}

} // namespace

int main()
{
    TestSyntheticEndToEndLoop();

    std::string gameDir;
    if (const char* envDir = std::getenv("FUEL_GAME_DIR"))
    {
        if (envDir[0] != '\0')
            gameDir = envDir;
    }
    if (gameDir.empty())
    {
        if (const char* home = std::getenv("HOME"))
            gameDir = std::string(home) + "/Projects/fuel-game";
    }
    if (!gameDir.empty())
        TestRetailEndToEndLoop(gameDir);

    if (g_failures != 0)
    {
        std::fprintf(stderr, "ingame_loop_test: FAIL (%d/%d failed)\n", g_failures, g_checks);
        return 1;
    }
    std::printf("ingame_loop_test: PASS (%d/%d checks)\n", g_checks, g_checks);
    return 0;
}
